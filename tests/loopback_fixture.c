#include "loopback_fixture.h"
#include <string.h>

static const pal_addr local = { .family = P2P_IP4, .ip = {127, 0, 0, 1} };

static int is_local(const pal_addr *a)
{
    return a->family == local.family && a->port && !memcmp(a->ip, local.ip, 4);
}

static void release(loop_node *n, p2p_packet_lease_v1 *lease)
{
    LOOP_CHECK(p2p_packet_pool_release(&n->pool, lease) == P2P_PACKET_POOL_OK);
}

static const uint8_t *payload(const p2p_packet_lease_v1 *lease)
{
    p2p_packet_view_v1 view;
    const uint8_t *data;
    uint16_t bytes;
    LOOP_CHECK(p2p_packet_ref_view(lease->owner, &lease->ref, &view));
    LOOP_CHECK(p2p_packet_view_data(&view, &data, &bytes));
    LOOP_CHECK(bytes == lease->ref.length);
    return data;
}

p2p_rc loop_send(loop_node *n, p2p_packet_pool_class_v1 kind,
                 const void *data, uint16_t bytes)
{
    p2p_packet_lease_v1 tx;
    p2p_packet_pool_result result;
    uint8_t *space;
    pal_rc rc;
    if (n->ctx->state != P2P_RUNNING || !is_local(&n->peer->addr)) return P2P_STATE;
    if (!data && bytes) return P2P_INVALID;
    if (bytes > LOOP_MTU) return P2P_TOO_LARGE;
    result = p2p_packet_pool_acquire(&n->pool, kind, &tx);
    if (result == P2P_PACKET_POOL_EXHAUSTED) return P2P_AGAIN;
    LOOP_CHECK(result == P2P_PACKET_POOL_OK);
    LOOP_CHECK(p2p_packet_ref_put(&n->pool, &tx.ref, P2P_PACKET_READ_WRITE, bytes, &space));
    if (bytes) memcpy(space, data, bytes);
    rc = pal_udp_send(NULL, n->socket, &n->peer->addr, payload(&tx), tx.ref.length);
    release(n, &tx);
    return rc;
}

/* A full event FIFO retains exactly one lease. Retry once per poll even if
 * there is no more socket activity. Never read past the blocked datagram. */
static p2p_rc publish(loop_node *n)
{
    p2p_event_v1 event = {0};
    p2p_rc rc;
    event.type = P2P_EV_DATA;
    event.payload_bytes = n->pending.ref.length;
    rc = p2p_engine_publish(n->ctx, &event, payload(&n->pending));
    if (rc == P2P_AGAIN) {
        LOOP_CHECK(reactor_timer_add(&n->ctx->timers, 0, n->pending.ref.token,
                                     &n->retry) == P2P_OK);
    } else {
        release(n, &n->pending);
    }
    return rc;
}

static p2p_rc expired(p2p_t *ctx, const reactor_timer_event *due)
{
    loop_node *n = ctx->adapter;
    LOOP_CHECK(due->id == n->retry && due->token == n->pending.ref.token);
    n->retry = 0;
    ++n->retries;
    return publish(n);
}

static p2p_rc ready(p2p_t *ctx, const pal_event *io)
{
    loop_node *n = ctx->adapter;
    p2p_packet_pool_result result;
    pal_addr src;
    uint8_t *space;
    uint32_t bytes;
    pal_rc rc;
    LOOP_CHECK(io->token == n->addr.port && io->events == PAL_READ);
    if (n->retry) return P2P_AGAIN;
    result = p2p_packet_pool_acquire(&n->pool, P2P_PACKET_POOL_DATA, &n->pending);
    if (result == P2P_PACKET_POOL_EXHAUSTED) return P2P_AGAIN;
    LOOP_CHECK(result == P2P_PACKET_POOL_OK);
    LOOP_CHECK(p2p_packet_ref_put(&n->pool, &n->pending.ref, P2P_PACKET_READ_WRITE,
                                  LOOP_MTU, &space));
    rc = pal_udp_recv(NULL, n->socket, &src, space, LOOP_MTU, &bytes);
    if (rc == P2P_OK && is_local(&src) && src.port == n->peer->addr.port) {
        LOOP_CHECK(bytes <= LOOP_MTU);
        LOOP_CHECK(p2p_packet_ref_trim(&n->pool, &n->pending.ref,
                                       P2P_PACKET_READ_WRITE, LOOP_MTU - bytes));
        return publish(n);
    }
    release(n, &n->pending);
    if (rc == PAL_TRUNCATED) {
        LOOP_CHECK(!bytes);
        ++n->truncated;
        return P2P_OK;
    }
    if (rc == P2P_OK) ++n->rejected;
    return rc;
}

void loop_expect(loop_node *n, uint32_t type, const void *data, uint16_t bytes)
{
    uint8_t copy[ENGINE_PAYLOAD];
    p2p_event_v1 event;
    uint32_t size = sizeof(copy);
    LOOP_CHECK(p2p_next_event_v1(n->ctx, &event, copy, &size) == P2P_OK);
    LOOP_CHECK(event.type == type && event.status == P2P_OK);
    LOOP_CHECK(size == bytes && event.payload_bytes == bytes);
    LOOP_CHECK(!bytes || !memcmp(copy, data, bytes));
}

void loop_check_free(const loop_node *n)
{
    unsigned i;
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_DATA].count == LOOP_DATA);
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_CONTROL].count == PACKET_CONTROL_SLOTS);
    for (i = 0; i < LOOP_SLOTS; ++i) LOOP_CHECK(!n->used[i]);
}

void loop_start(loop_node *n, const loop_node *peer)
{
    const p2p_packet_pool_config_v1 config = {LOOP_STRIDE, LOOP_DATA, PACKET_CONTROL_SLOTS, 16, 16};
    *n = (loop_node){0};
    n->peer = peer;
    LOOP_CHECK(p2p_packet_pool_init_indexed(&n->pool, n->slab, &config,
               n->generation, n->used, n->slots, LOOP_SLOTS));
    LOOP_CHECK(p2p_create(P2P_ABI_V1, &n->ctx) == P2P_OK);
    LOOP_CHECK(p2p_start(n->ctx) == P2P_OK && p2p_poll(n->ctx, 0) == P2P_OK);
    loop_expect(n, P2P_EV_STARTED, NULL, 0);
    LOOP_CHECK(pal_open(NULL, P2P_IP4, P2P_UDP, &n->socket) == P2P_OK);
    LOOP_CHECK(pal_bind(NULL, n->socket, &local) == P2P_OK);
    LOOP_CHECK(pal_local(NULL, n->socket, &n->addr) == P2P_OK && is_local(&n->addr));
    n->ctx->adapter = n;
    n->ctx->ready = ready;
    n->ctx->expired = expired;
    LOOP_CHECK(pal_watch_add(n->ctx->waitset, n->socket, PAL_READ, n->addr.port) == P2P_OK);
}

void loop_stop(loop_node *n)
{
    LOOP_CHECK(p2p_stop(n->ctx) == P2P_OK && p2p_poll(n->ctx, 0) == P2P_OK);
    LOOP_CHECK(!n->ctx->waitset && !n->ctx->timers.count && !n->ctx->timers.slots);
    LOOP_CHECK(pal_close(NULL, n->socket) == P2P_OK);
    n->socket = PAL_INVALID_SOCKET;
    if (n->pending.ref.token) release(n, &n->pending);
    n->retry = 0;
    loop_check_free(n);
}
