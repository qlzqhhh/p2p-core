#include "process_checks.h"

static void connect_pair(process_node *a, process_node *b, uint64_t epoch, uint32_t type)
{
    LOOP_CHECK(process_node_route(a, association, epoch, b->addr.port) == P2P_OK);
    LOOP_CHECK(process_node_route(b, association, epoch, a->addr.port) == P2P_OK);
    control(a, type);
    control(b, type);
}

static void idle(process_node *n)
{
    unsigned received = n->peers[0].received, rejected = n->rejected;
    LOOP_CHECK(p2p_poll(n->ctx, 0) == P2P_OK && !n->ctx->count);
    LOOP_CHECK(n->peers[0].received == received && n->rejected == rejected);
}

static void finish(process_node *n)
{
    unsigned i;
    process_node_stop(n);
    control(n, P2P_EV_STOPPED);
    LOOP_CHECK(!n->ctx->count && !n->ctx->waitset && !n->session.engine);
    process_node_finish(n);
    LOOP_CHECK(!n->ctx && !n->count && n->socket == PAL_INVALID_SOCKET);
    for (i = 0; i < PROCESS_SLOTS; ++i) LOOP_CHECK(!n->used[i]);
}

static void route_back(process_node *a, process_node *b)
{
    process_node other = {0};
    active_data_plan old = b->peers[0].plan;
    unsigned received = b->peers[0].received, rejected = b->rejected;
    const uint8_t data[] = {1, 2, 3};
    /* Keep a real datagram queued until its local path ID is active again. */
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 40, data, 1) == P2P_OK);
    connect_pair(a, b, 79, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(old.path.id != b->peers[0].plan.path.id);
    connect_pair(a, b, 80, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(old.path.id == b->peers[0].plan.path.id &&
               old.path.generation < b->peers[0].plan.path.generation);
    LOOP_CHECK(model_plan_take(&b->session.model, &old, 1) == P2P_STATE);
    LOOP_CHECK(model_plan_refill(&b->session.model, &old) == P2P_STATE);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && !b->ctx->count);
    LOOP_CHECK(b->rejected == rejected + 1 && b->peers[0].received == received);

    /* Correct association and epoch, but a different bound loopback port. */
    LOOP_CHECK(process_node_start(&other) == P2P_OK);
    LOOP_CHECK(process_node_route(&other, association, 80, b->addr.port) == P2P_OK);
    control(&other, P2P_EV_CONNECTED);
    LOOP_CHECK(process_node_send(&other, association, PROCESS_REQUEST, 40, data, 2) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && !b->ctx->count);
    LOOP_CHECK(b->rejected == rejected + 2 && b->peers[0].received == received);
    LOOP_CHECK(process_node_route(b, association, 80, other.addr.port) == P2P_STATE);
    LOOP_CHECK(b->peers[0].allowed.port == a->addr.port && b->count == 1);
    finish(&other);
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 40, data, 3) == P2P_OK);
    receive(b, PROCESS_REQUEST, 40, data, 3);
    receive(a, PROCESS_RESPONSE, 40, data, 3);
    LOOP_CHECK(b->peers[0].received == received + 1);
    idle(b);
}

static void fifo_pressure(process_node *a, process_node *b)
{
    unsigned i, received = b->peers[0].received, rejected = b->rejected;
    uint8_t byte;
    p2p_event_v1 e;
    process_meta meta;
    uint32_t bytes = 0;
    for (i = 0; i < ENGINE_EVENTS; ++i) {
        byte = (uint8_t)i;
        LOOP_CHECK(process_node_send(a, association, PROCESS_RESPONSE, 50 + i, &byte, 1) == P2P_OK);
        if (i < ENGINE_EVENTS - 1) LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK);
    }
    /* The last slot belongs to STOPPED. Neither a failed route change nor a
     * short read may consume the pending datagram or move the FIFO head. */
    LOOP_CHECK(process_node_route(b, association, 81, a->addr.port) == P2P_AGAIN);
    LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_AGAIN);
    LOOP_CHECK(process_node_next(b, &e, &meta, NULL, &bytes) == P2P_SHORT_BUFFER && bytes == 1);
    LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_AGAIN && b->ctx->count == ENGINE_EVENTS - 1);
    LOOP_CHECK(b->peers[0].received == received + ENGINE_EVENTS - 1);
    for (i = 0; i < ENGINE_EVENTS; ++i) {
        LOOP_CHECK(process_node_next(b, &e, &meta, &byte, &bytes) == P2P_OK);
        LOOP_CHECK(e.type == P2P_EV_DATA && e.session == b->peers[0].plan.sid &&
                   e.path == b->peers[0].plan.path.id && bytes == 1 && byte == i);
        LOOP_CHECK(meta.kind == PROCESS_RESPONSE && meta.sequence == 50 + i &&
                   meta.association == association && meta.generation == 80);
        if (!i) LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_OK && b->ctx->count == ENGINE_EVENTS - 1);
    }
    LOOP_CHECK(b->peers[0].received == received + ENGINE_EVENTS && b->rejected == rejected);
    idle(b);
    connect_pair(a, b, 81, P2P_EV_PATH_CHANGED);
}

static void pool_pressure(process_node *a, process_node *b)
{
    p2p_packet_lease_v1 held[PROCESS_DATA];
    unsigned i, received = b->peers[0].received, sent = b->peers[0].sent, rejected = b->rejected;
    const uint8_t data[] = {4, 5};
    for (i = 0; i < PROCESS_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&b->pool, P2P_PACKET_POOL_DATA, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(process_node_send(b, association, PROCESS_RESPONSE, 90, data, 2) == P2P_AGAIN);
    LOOP_CHECK(b->peers[0].sent == sent);
    idle(a);
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 90, data, 2) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_AGAIN && p2p_poll(b->ctx, 0) == P2P_AGAIN);
    LOOP_CHECK(!b->ctx->count && b->peers[0].received == received && b->rejected == rejected);
    LOOP_CHECK(b->pool.fifo[P2P_PACKET_POOL_CONTROL].count == 1);
    /* One free lease suffices for both receive and the subsequent reply. */
    LOOP_CHECK(p2p_packet_pool_release(&b->pool, &held[--i]) == P2P_PACKET_POOL_OK);
    receive(b, PROCESS_REQUEST, 90, data, 2);
    receive(a, PROCESS_RESPONSE, 90, data, 2);
    LOOP_CHECK(b->peers[0].received == received + 1 && b->peers[0].sent == sent + 1);
    LOOP_CHECK(b->pool.fifo[P2P_PACKET_POOL_DATA].count == 1 && b->rejected == rejected);
    while (i) LOOP_CHECK(p2p_packet_pool_release(&b->pool, &held[--i]) == P2P_PACKET_POOL_OK);
    idle(a);
    idle(b);
}

int main(void)
{
    process_node a = {0}, b = {0};
    uint8_t data[PROCESS_PAYLOAD];
    active_data_plan old;
    unsigned i;
    for (i = 0; i < sizeof data; ++i) data[i] = (uint8_t)i;
    LOOP_CHECK(process_node_start(&a) == P2P_OK && process_node_start(&b) == P2P_OK);
    LOOP_CHECK(process_node_route(&a, association, 1, 0) == P2P_INVALID);
    /* Real restart, so B's local IDs differ without fabricating handles. */
    LOOP_CHECK(process_node_route(&b, association, 1, a.addr.port) == P2P_OK);
    process_node_finish(&b);
    LOOP_CHECK(process_node_start(&b) == P2P_OK);
    connect_pair(&a, &b, 77, P2P_EV_CONNECTED);
    old = a.peers[0].plan;
    LOOP_CHECK(old.sid != b.peers[0].plan.sid && old.path.id != b.peers[0].plan.path.id);
    LOOP_CHECK(old.path.generation != b.peers[0].plan.path.generation);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 0, data,
                                 sizeof data + 1) == P2P_TOO_LARGE);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 0, NULL, 0) == P2P_OK);
    LOOP_CHECK(process_node_send(&b, association, PROCESS_REQUEST, 0, data, sizeof data) == P2P_OK);
    receive(&a, PROCESS_REQUEST, 0, data, sizeof data);
    receive(&b, PROCESS_REQUEST, 0, data, 0);
    receive(&a, PROCESS_RESPONSE, 0, data, 0);
    receive(&b, PROCESS_RESPONSE, 0, data, sizeof data);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 1, data, 1) == P2P_OK);
    connect_pair(&a, &b, 78, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(process_node_route(&a, association, 77, b.addr.port) == P2P_STATE);
    LOOP_CHECK(model_plan_take(&a.session.model, &old, 1) == P2P_STATE);
    LOOP_CHECK(p2p_poll(b.ctx, 1000) == P2P_OK && !b.ctx->count && b.rejected == 1);
    for (i = 1; i <= ENGINE_EVENTS; ++i) {
        LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, i, data, i) == P2P_OK);
        receive(&b, PROCESS_REQUEST, i, data, i);
        receive(&a, PROCESS_RESPONSE, i, data, i);
    }
    LOOP_CHECK(a.peers[0].sent == ENGINE_EVENTS + 3 && b.peers[0].received == ENGINE_EVENTS + 2);
    LOOP_CHECK(b.peers[0].sent == ENGINE_EVENTS + 2 && a.peers[0].received == ENGINE_EVENTS + 2);
    route_back(&a, &b);
    fifo_pressure(&a, &b);
    pool_pressure(&a, &b);
    finish(&a);
    finish(&b);
    puts("PASS Process node: independent loopback, symmetric DATA, stale route, FIFO wrap, source, switchback, backpressure, cleanup");
    return 0;
}
