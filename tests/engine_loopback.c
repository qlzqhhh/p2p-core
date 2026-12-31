#include "loopback_fixture.h"
#include <string.h>

static void empty(loop_node *n)
{
    uint32_t bytes = 0;
    p2p_event_v1 event;
    LOOP_CHECK(p2p_next_event_v1(n->ctx, &event, NULL, &bytes) == P2P_AGAIN);
}

static void boundaries(loop_node *a, loop_node *b)
{
    uint8_t buf[LOOP_MTU + 1];
    uint32_t bytes = 0;
    p2p_event_v1 event;
    memset(buf, 0xab, sizeof(buf));
    buf[7] = 0;
    LOOP_CHECK(loop_send(a, P2P_PACKET_POOL_DATA, buf, sizeof(buf)) == P2P_TOO_LARGE);
    /* Inject a larger wire packet directly; the normal sender enforces MTU. */
    LOOP_CHECK(pal_udp_send(NULL, a->socket, &b->addr, buf, sizeof(buf)) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && b->truncated == 1);
    empty(b);
    loop_check_free(b);
    LOOP_CHECK(pal_udp_send(NULL, b->socket, &b->addr, buf, 1) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && b->rejected == 1);
    empty(b);
    LOOP_CHECK(loop_send(a, P2P_PACKET_POOL_DATA, buf, LOOP_MTU) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK);
    loop_check_free(a);
    loop_check_free(b);
    memset(b->slab, 0, sizeof(b->slab)); /* FIFO must own a copy. */
    LOOP_CHECK(p2p_next_event_v1(b->ctx, &event, NULL, &bytes) == P2P_SHORT_BUFFER);
    LOOP_CHECK(event.type == P2P_EV_DATA && bytes == LOOP_MTU);
    loop_expect(b, P2P_EV_DATA, buf, LOOP_MTU);
    LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_DATA, NULL, 0) == P2P_OK);
    LOOP_CHECK(p2p_poll(a->ctx, 1000) == P2P_OK);
    loop_expect(a, P2P_EV_DATA, NULL, 0);
    empty(a);
    puts("PASS loopback: truncation, unexpected sender, MTU, FIFO copy, empty reply");
}

static void exhaustion(loop_node *a, loop_node *b)
{
    p2p_packet_lease_v1 held[LOOP_DATA], control[PACKET_CONTROL_SLOTS];
    unsigned i;
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&b->pool, P2P_PACKET_POOL_DATA,
                                           &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_DATA, "x", 1) == P2P_AGAIN);
    LOOP_CHECK(loop_send(a, P2P_PACKET_POOL_DATA, "wait", 4) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_AGAIN);
    empty(b);
    for (i = 0; i < PACKET_CONTROL_SLOTS; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&b->pool, P2P_PACKET_POOL_CONTROL,
                                           &control[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_CONTROL, "ctrl", 4) == P2P_AGAIN);
    for (i = 0; i < PACKET_CONTROL_SLOTS; ++i)
        LOOP_CHECK(p2p_packet_pool_release(&b->pool, &control[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_CONTROL, "ctrl", 4) == P2P_OK);
    LOOP_CHECK(p2p_poll(a->ctx, 1000) == P2P_OK);
    loop_expect(a, P2P_EV_DATA, "ctrl", 4);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_release(&b->pool, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK);
    loop_expect(b, P2P_EV_DATA, "wait", 4);
    loop_check_free(b);
    puts("PASS indexed pool: TX/RX exhaustion, control reserve and unread datagram recovery");
}

static void pressure(loop_node *a, loop_node *b, int stop)
{
    uint8_t i;
    unsigned retries = b->retries;
    for (i = 0; i < ENGINE_EVENTS; ++i) {
        LOOP_CHECK(loop_send(a, P2P_PACKET_POOL_DATA, &i, 1) == P2P_OK);
        LOOP_CHECK(p2p_poll(b->ctx, 1000) == (i == ENGINE_EVENTS - 1 ? P2P_AGAIN : P2P_OK));
    }
    LOOP_CHECK(b->retry && b->ctx->timers.count == 1 && b->pending.ref.token);
    LOOP_CHECK(b->pool.fifo[P2P_PACKET_POOL_DATA].count == LOOP_DATA - 1);
    LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_AGAIN && b->retries == retries + 1);
    if (stop) {
        loop_stop(b);
        LOOP_CHECK(b->retries == retries + 1 && b->ctx->count == ENGINE_EVENTS);
        LOOP_CHECK(loop_send(b, P2P_PACKET_POOL_DATA, NULL, 0) == P2P_STATE);
    }
    for (i = 0; i < ENGINE_EVENTS - 1; ++i) {
        loop_expect(b, P2P_EV_DATA, &i, 1);
        if (!i && !stop) {
            LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_OK && b->retries == retries + 2);
            LOOP_CHECK(!b->retry && !b->ctx->timers.count);
            loop_check_free(b);
        }
    }
    if (stop) loop_expect(b, P2P_EV_STOPPED, NULL, 0);
    else loop_expect(b, P2P_EV_DATA, &i, 1);
    empty(b);
    puts(stop ? "PASS stop: pending lease reclaimed, timer discarded, STOPPED last" :
                "PASS backpressure: bounded timer retry, FIFO order, exactly once");
}

int main(void)
{
    loop_node a, b = {0};
    loop_start(&a, &b);
    loop_start(&b, &a);
    boundaries(&a, &b);
    exhaustion(&a, &b);
    pressure(&a, &b, 0);
    pressure(&a, &b, 1);
    loop_stop(&a);
    loop_expect(&a, P2P_EV_STOPPED, NULL, 0);
    empty(&a);
    p2p_destroy(a.ctx);
    p2p_destroy(b.ctx);
    return 0;
}
