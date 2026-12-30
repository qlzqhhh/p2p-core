/* Test-only, one rendezvous attempt per table. No RDV socket, wire format or
 * authentication: the harness explicitly grants two live fixture objects access.
 * Only the application echo below travels over UDP. */
#include "loopback_fixture.h"
#include <string.h>

typedef struct {
    const loop_node *allowed;
    pal_addr candidate; /* port zero means unpublished; one slot per node */
} rdv_slot;

typedef struct {
    rdv_slot slot[2];
    uint64_t deadline;
    int expired;
} rdv_attempt;

static rdv_attempt begin(const loop_node *a, const loop_node *b, uint64_t deadline)
{
    rdv_attempt r = {0};
    LOOP_CHECK(a && b && a != b);
    r.slot[0].allowed = a;
    r.slot[1].allowed = b;
    r.deadline = deadline;
    return r;
}

/* The clock is supplied by the test, never by a sleep or socket timeout. */
static p2p_rc access_slot(rdv_attempt *r, const loop_node *n, uint64_t now,
                          unsigned *index)
{
    if (n == r->slot[0].allowed) *index = 0;
    else if (n == r->slot[1].allowed) *index = 1;
    else return P2P_DENIED;
    if (now >= r->deadline) r->expired = 1;
    return r->expired ? P2P_TIMEOUT : P2P_OK;
}

static p2p_rc publish(rdv_attempt *r, const loop_node *n, uint64_t now)
{
    pal_addr bound;
    unsigned i;
    p2p_rc rc = access_slot(r, n, now, &i);
    if (rc != P2P_OK) return rc;
    if (r->slot[i].candidate.port) return P2P_LIMIT;
    /* Never accept an address supplied by a caller. */
    rc = pal_local(NULL, n->socket, &bound);
    if (rc != P2P_OK) return rc;
    if (bound.family != P2P_IP4 || !bound.port ||
        memcmp(bound.ip, (const uint8_t[]){127, 0, 0, 1}, 4)) return P2P_DENIED;
    r->slot[i].candidate = bound;
    return P2P_OK;
}

static p2p_rc lookup(rdv_attempt *r, const loop_node *n, uint64_t now, pal_addr *out)
{
    unsigned i;
    p2p_rc rc = access_slot(r, n, now, &i);
    *out = (pal_addr){0};
    if (rc != P2P_OK) return rc;
    if (!r->slot[0].candidate.port || !r->slot[1].candidate.port) return P2P_AGAIN;
    *out = r->slot[1 - i].candidate;
    return P2P_OK;
}

static void blocked(loop_node *n)
{
    LOOP_CHECK(!n->peer->addr.port);
    LOOP_CHECK(loop_send(n, P2P_PACKET_POOL_DATA, "x", 1) == P2P_STATE);
    LOOP_CHECK(p2p_poll(n->ctx, 0) == P2P_OK && !n->ctx->count && !n->rejected);
    loop_check_free(n);
}

static void failures(loop_node *a, loop_node *b, loop_node *to_b, loop_node *to_a)
{
    rdv_attempt r = begin(a, b, 10);
    pal_addr denied = a->addr;
    /* An address-only holder has no grant and never opens a third socket. */
    LOOP_CHECK(publish(&r, to_a, 1) == P2P_DENIED);
    LOOP_CHECK(publish(&r, a, 2) == P2P_OK);
    LOOP_CHECK(publish(&r, a, 3) == P2P_LIMIT);
    LOOP_CHECK(lookup(&r, a, 9, &to_b->addr) == P2P_AGAIN);
    LOOP_CHECK(lookup(&r, b, 9, &to_a->addr) == P2P_AGAIN);
    LOOP_CHECK(lookup(&r, a, 10, &to_b->addr) == P2P_TIMEOUT);
    LOOP_CHECK(publish(&r, b, 11) == P2P_TIMEOUT);
    LOOP_CHECK(lookup(&r, b, 11, &to_a->addr) == P2P_TIMEOUT);
    blocked(a);
    blocked(b);
    r = begin(a, b, 20);
    LOOP_CHECK(publish(&r, b, 12) == P2P_OK);
    LOOP_CHECK(publish(&r, a, 13) == P2P_OK);
    LOOP_CHECK(lookup(&r, to_b, 14, &denied) == P2P_DENIED && !denied.port);
    LOOP_CHECK(lookup(&r, a, 20, &to_b->addr) == P2P_TIMEOUT);
    LOOP_CHECK(lookup(&r, b, 21, &to_a->addr) == P2P_TIMEOUT);
    blocked(a);
    blocked(b);
    puts("PASS memory RDV: denied, slot limit, missing peer, deadline and late rejection");
}

static void echo_data(loop_node *a, loop_node *b)
{
    const uint8_t data[] = {0x61, 0, 0xff, 0x62};
    uint8_t received[sizeof(data)];
    uint32_t bytes = sizeof(received);
    p2p_event_v1 ev;
    LOOP_CHECK(loop_send(a, P2P_PACKET_POOL_DATA, data, sizeof(data)) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK);
    LOOP_CHECK(p2p_next_event_v1(b->ctx, &ev, received, &bytes) == P2P_OK);
    LOOP_CHECK(ev.type == P2P_EV_DATA && ev.status == P2P_OK && ev.payload_bytes == bytes);
    LOOP_CHECK(bytes == sizeof(data) && !memcmp(received, data, bytes));
    LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_DATA, received, (uint16_t)bytes) == P2P_OK);
    LOOP_CHECK(p2p_poll(a->ctx, 1000) == P2P_OK);
    loop_expect(a, P2P_EV_DATA, data, sizeof(data));
}

static void finish(loop_node *n)
{
    LOOP_CHECK(p2p_poll(n->ctx, 0) == P2P_OK && !n->ctx->count && !n->rejected);
    loop_check_free(n);
    loop_stop(n);
    loop_expect(n, P2P_EV_STOPPED, NULL, 0);
    p2p_destroy(n->ctx);
}

int main(void)
{
    /* The fixture reads peer->addr for both sending and source filtering.
     * Start with empty address holders, not direct references to the peer. */
    loop_node a, b, to_b = {0}, to_a = {0};
    rdv_attempt r;
    loop_start(&a, &to_b);
    loop_start(&b, &to_a);
    failures(&a, &b, &to_b, &to_a);
    r = begin(&a, &b, 30);
    LOOP_CHECK(publish(&r, &a, 22) == P2P_OK);
    LOOP_CHECK(lookup(&r, &a, 23, &to_b.addr) == P2P_AGAIN);
    LOOP_CHECK(publish(&r, &b, 24) == P2P_OK);
    LOOP_CHECK(publish(&r, &b, 25) == P2P_LIMIT);
    LOOP_CHECK(lookup(&r, &a, 29, &to_b.addr) == P2P_OK && to_b.addr.port == b.addr.port);
    LOOP_CHECK(lookup(&r, &b, 29, &to_a.addr) == P2P_OK && to_a.addr.port == a.addr.port);
    echo_data(&a, &b);
    finish(&a);
    finish(&b);
    puts("PASS memory RDV: two authorized fixtures, exchanged loopback candidates and UDP echo");
    return 0;
}
