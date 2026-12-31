#include "process_checks.h"

static void connect_pair(process_node *a, process_node *b, uint64_t epoch, uint32_t type)
{
    LOOP_CHECK(process_node_route(a, association, epoch, b->active.addr.port) == P2P_OK);
    LOOP_CHECK(process_node_route(b, association, epoch, a->active.addr.port) == P2P_OK);
    control(a, type);
    control(b, type);
}

static void idle(process_node *n)
{
    unsigned received = n->table.peers[0].received, rejected = n->rejected;
    LOOP_CHECK(p2p_poll(n->ctx, 0) == P2P_OK && !n->ctx->count);
    LOOP_CHECK(n->table.peers[0].received == received && n->rejected == rejected);
}

static void finish(process_node *n)
{
    unsigned i;
    process_node_stop(n);
    control(n, P2P_EV_STOPPED);
    LOOP_CHECK(!n->ctx->count && !n->ctx->waitset && !n->table.session.engine);
    process_node_finish(n);
    LOOP_CHECK(!n->ctx && !n->table.count && n->active.socket == PAL_INVALID_SOCKET);
    for (i = 0; i < PROCESS_SLOTS; ++i) LOOP_CHECK(!n->used[i]);
}

static void route_back(process_node *a, process_node *b)
{
    process_node other = {0};
    active_data_plan old = b->table.peers[0].plan;
    unsigned received = b->table.peers[0].received, rejected = b->rejected;
    const uint8_t data[] = {1, 2, 3};
    /* Keep a real datagram queued until its local path ID is active again. */
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 40, data, 1) == P2P_OK);
    connect_pair(a, b, 79, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(old.path.id != b->table.peers[0].plan.path.id);
    connect_pair(a, b, 80, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(old.path.id == b->table.peers[0].plan.path.id &&
               old.path.generation < b->table.peers[0].plan.path.generation);
    LOOP_CHECK(model_plan_take(&b->table.session.model, &old, 1) == P2P_STATE);
    LOOP_CHECK(model_plan_refill(&b->table.session.model, &old) == P2P_STATE);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && !b->ctx->count);
    LOOP_CHECK(b->rejected == rejected + 1 && b->table.peers[0].received == received);

    /* Correct association and epoch, but a different bound loopback port. */
    LOOP_CHECK(process_node_start(&other) == P2P_OK);
    LOOP_CHECK(process_node_route(&other, association, 80, b->active.addr.port) == P2P_OK);
    control(&other, P2P_EV_CONNECTED);
    LOOP_CHECK(process_node_send(&other, association, PROCESS_REQUEST, 40, data, 2) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_OK && !b->ctx->count);
    LOOP_CHECK(b->rejected == rejected + 2 && b->table.peers[0].received == received);
    LOOP_CHECK(process_node_route(b, association, 80, other.active.addr.port) == P2P_STATE);
    LOOP_CHECK(b->table.peers[0].allowed.port == a->active.addr.port && b->table.count == 1);
    finish(&other);
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 40, data, 3) == P2P_OK);
    receive(b, PROCESS_REQUEST, 40, data, 3);
    receive(a, PROCESS_RESPONSE, 40, data, 3);
    LOOP_CHECK(b->table.peers[0].received == received + 1);
    idle(b);
}

static void fifo_pressure(process_node *a, process_node *b)
{
    unsigned i, received = b->table.peers[0].received, rejected = b->rejected;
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
    {
        const session_model *model = &b->table.session.model;
        uint64_t sid = model->last_sid, path = model->last_path, gen = model->last_generation;
        unsigned count = b->table.count;
        /* A full peer table rejects new routes before event publication. */
        LOOP_CHECK(process_node_route(b, association + MODEL_PEERS, 81, a->active.addr.port) ==
                   (count == MODEL_PEERS ? P2P_LIMIT : P2P_AGAIN));
        LOOP_CHECK(process_node_route(b, association, 81, a->active.addr.port) == P2P_AGAIN);
        LOOP_CHECK(process_node_remove(b, association) == P2P_AGAIN);
        LOOP_CHECK(model->last_sid == sid && model->last_path == path && model->last_generation == gen);
        LOOP_CHECK(b->table.count == count && b->table.peers[0].generation == 80);
    }
    LOOP_CHECK(process_node_peer(b, association) == &b->table.peers[0] && !b->table.retired_epoch);
    LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_AGAIN);
    LOOP_CHECK(process_node_next(b, &e, &meta, NULL, &bytes) == P2P_SHORT_BUFFER && bytes == 1);
    LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_AGAIN && b->ctx->count == ENGINE_EVENTS - 1);
    LOOP_CHECK(b->table.peers[0].received == received + ENGINE_EVENTS - 1);
    for (i = 0; i < ENGINE_EVENTS; ++i) {
        LOOP_CHECK(process_node_next(b, &e, &meta, &byte, &bytes) == P2P_OK);
        LOOP_CHECK(e.type == P2P_EV_DATA && e.session == b->table.peers[0].plan.sid &&
                   e.path == b->table.peers[0].plan.path.id && bytes == 1 && byte == i);
        LOOP_CHECK(meta.kind == PROCESS_RESPONSE && meta.sequence == 50 + i &&
                   meta.association == association && meta.generation == 80);
        if (!i) LOOP_CHECK(p2p_poll(b->ctx, 0) == P2P_OK && b->ctx->count == ENGINE_EVENTS - 1);
    }
    LOOP_CHECK(b->table.peers[0].received == received + ENGINE_EVENTS && b->rejected == rejected);
    idle(b);
    connect_pair(a, b, 81, P2P_EV_PATH_CHANGED);
}

static void pool_pressure(process_node *a, process_node *b)
{
    p2p_packet_lease_v1 held[PROCESS_DATA];
    unsigned i, received = b->table.peers[0].received, sent = b->table.peers[0].sent, rejected = b->rejected;
    const uint8_t data[] = {4, 5};
    for (i = 0; i < PROCESS_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&b->pool, P2P_PACKET_POOL_DATA, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(process_node_send(b, association, PROCESS_RESPONSE, 90, data, 2) == P2P_AGAIN);
    LOOP_CHECK(b->table.peers[0].sent == sent);
    idle(a);
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 90, data, 2) == P2P_OK);
    LOOP_CHECK(p2p_poll(b->ctx, 1000) == P2P_AGAIN && p2p_poll(b->ctx, 0) == P2P_AGAIN);
    LOOP_CHECK(!b->ctx->count && b->table.peers[0].received == received && b->rejected == rejected);
    LOOP_CHECK(b->pool.fifo[P2P_PACKET_POOL_CONTROL].count == PACKET_CONTROL_SLOTS);
    /* One free lease suffices for both receive and the subsequent reply. */
    LOOP_CHECK(p2p_packet_pool_release(&b->pool, &held[--i]) == P2P_PACKET_POOL_OK);
    receive(b, PROCESS_REQUEST, 90, data, 2);
    receive(a, PROCESS_RESPONSE, 90, data, 2);
    LOOP_CHECK(b->table.peers[0].received == received + 1 && b->table.peers[0].sent == sent + 1);
    LOOP_CHECK(b->pool.fifo[P2P_PACKET_POOL_DATA].count == 1 && b->rejected == rejected);
    while (i) LOOP_CHECK(p2p_packet_pool_release(&b->pool, &held[--i]) == P2P_PACKET_POOL_OK);
    idle(a);
    idle(b);
}

static void closed(process_node *n, const active_data_plan *old)
{
    p2p_event_v1 e;
    uint32_t bytes = 0;
    LOOP_CHECK(process_node_next(n, &e, NULL, NULL, &bytes) == P2P_OK);
    LOOP_CHECK(e.type == P2P_EV_CLOSED && e.status == P2P_OK && !bytes &&
               e.session == old->sid && e.path == old->path.id);
}

static void capacity(void)
{
    active_data_plan old;
    process_node hub = {0}, leaf = {0};
    const uint64_t extra = association + MODEL_PEERS;
    unsigned i;
    LOOP_CHECK(process_node_start(&hub) == P2P_OK && process_node_start(&leaf) == P2P_OK);
    for (i = 0; i < MODEL_PEERS; ++i) {
        LOOP_CHECK(process_node_route(&hub, association + i, 1, leaf.active.addr.port) == P2P_OK);
        control_peer(&hub, association + i, P2P_EV_CONNECTED);
    }
    LOOP_CHECK(process_node_route(&hub, extra, 2, leaf.active.addr.port) == P2P_LIMIT);
    LOOP_CHECK(hub.table.count == MODEL_PEERS && !process_node_peer(&hub, extra) && !hub.ctx->count);
    LOOP_CHECK(process_node_remove(&hub, extra) == P2P_NOT_FOUND);
    /* A full table still supports replacement and reuse of the last slot. */
    LOOP_CHECK(process_node_route(&hub, association, 2, leaf.active.addr.port) == P2P_OK);
    control(&hub, P2P_EV_PATH_CHANGED);
    old = process_node_peer(&hub, extra - 1)->plan;
    LOOP_CHECK(process_node_remove(&hub, extra - 1) == P2P_OK);
    LOOP_CHECK(process_node_route(&hub, extra, 2, leaf.active.addr.port) == P2P_OK);
    LOOP_CHECK(hub.table.count == MODEL_PEERS && !process_node_peer(&hub, extra - 1));
    for (i = 0; i < MODEL_PEERS - 1; ++i)
        LOOP_CHECK(process_node_peer(&hub, association + i));
    closed(&hub, &old);
    control_peer(&hub, extra, P2P_EV_CONNECTED);
    finish(&hub);
    finish(&leaf);
}

static void remove_reuse(process_node *hub, process_node *a, process_node *b, uint64_t second)
{
    active_data_plan old = process_node_peer(hub, association)->plan;
    process_peer *p = process_node_peer(hub, second);
    p2p_sid live = p->plan.sid;
    unsigned received = p->received, rejected = hub->rejected;
    const uint8_t byte = 7;
    /* Leave a genuine datagram queued until the same association and UDP
     * endpoint are bound to a new session in the recycled model slot. */
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 99, &byte, 1) == P2P_OK);
    LOOP_CHECK(process_node_remove(hub, association) == P2P_OK);
    closed(hub, &old);
    LOOP_CHECK(hub->table.count == 1 && !process_node_peer(hub, association));
    LOOP_CHECK(process_node_send(hub, association, PROCESS_REQUEST, 99, &byte, 1) == P2P_NOT_FOUND);
    LOOP_CHECK(process_node_route(hub, association, 81, a->active.addr.port) == P2P_STATE);
    LOOP_CHECK(process_node_peer(hub, second)->plan.sid == live);
    LOOP_CHECK(process_node_send(hub, second, PROCESS_REQUEST, 99, &byte, 1) == P2P_OK);
    receive_peer(b, second, PROCESS_REQUEST, 99, &byte, 1);
    LOOP_CHECK(process_node_route(hub, association, 82, a->active.addr.port) == P2P_OK);
    LOOP_CHECK(process_node_route(a, association, 82, hub->active.addr.port) == P2P_OK);
    control(hub, P2P_EV_CONNECTED);
    control(a, P2P_EV_PATH_CHANGED);
    p = process_node_peer(hub, association);
    LOOP_CHECK(p->plan.slot == old.slot && p->plan.sid != old.sid && !p->sent && !p->received);
    LOOP_CHECK(model_plan_take(&hub->table.session.model, &old, 1) == P2P_STATE);
    LOOP_CHECK(model_plan_refill(&hub->table.session.model, &old) == P2P_STATE);
    LOOP_CHECK(p2p_poll(hub->ctx, 1000) == P2P_OK && !hub->ctx->count && hub->rejected == rejected + 1);
    receive_peer(hub, second, PROCESS_RESPONSE, 99, &byte, 1);
    LOOP_CHECK(!p->received && process_node_peer(hub, second)->received == received + 1);
    LOOP_CHECK(process_node_send(a, association, PROCESS_REQUEST, 99, &byte, 1) == P2P_OK);
    receive(hub, PROCESS_REQUEST, 99, &byte, 1);
    receive(a, PROCESS_RESPONSE, 99, &byte, 1);
    idle(hub);
}

static void multiplex(void)
{
    process_node hub = {0}, a = {0}, b = {0};
    const uint64_t second = association + 1;
    const uint8_t out[] = {0xa0, 0xb0}, in[] = {0xa1, 0xb1};
    session_model *model = &hub.table.session.model;
    process_peer *pa, *pb;
    pal_socket socket;
    p2p_t *engine;
    unsigned i;

    LOOP_CHECK(process_node_start(&hub) == P2P_OK);
    LOOP_CHECK(process_node_start(&a) == P2P_OK && process_node_start(&b) == P2P_OK);
    socket = hub.active.socket;
    engine = hub.ctx;
    connect_pair(&hub, &a, 80, P2P_EV_CONNECTED);
    LOOP_CHECK(process_node_route(&hub, second, 20, b.active.addr.port) == P2P_OK);
    LOOP_CHECK(process_node_route(&b, second, 20, hub.active.addr.port) == P2P_OK);
    control_peer(&hub, second, P2P_EV_CONNECTED);
    control_peer(&b, second, P2P_EV_CONNECTED);
    pa = process_node_peer(&hub, association);
    pb = process_node_peer(&hub, second);
    LOOP_CHECK(hub.table.count == 2 && pa && pb && pa->allowed.port != pb->allowed.port);
    LOOP_CHECK(pa->plan.sid != pb->plan.sid && pa->plan.path.id != pb->plan.path.id);

    /* Same sequence in both directions on both routes; queue both requests
     * before servicing the hub's sole read watch. */
    LOOP_CHECK(process_node_send(&hub, association, PROCESS_REQUEST, 1, out, 1) == P2P_OK);
    LOOP_CHECK(process_node_send(&b, second, PROCESS_REQUEST, 1, in + 1, 1) == P2P_OK);
    LOOP_CHECK(process_node_send(&hub, second, PROCESS_REQUEST, 1, out + 1, 1) == P2P_OK);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 1, in, 1) == P2P_OK);
    receive_peer(&hub, second, PROCESS_REQUEST, 1, in + 1, 1);
    receive(&a, PROCESS_REQUEST, 1, out, 1);
    receive(&hub, PROCESS_REQUEST, 1, in, 1);
    receive_peer(&b, second, PROCESS_REQUEST, 1, out + 1, 1);
    receive(&hub, PROCESS_RESPONSE, 1, out, 1);
    receive_peer(&b, second, PROCESS_RESPONSE, 1, in + 1, 1);
    receive_peer(&hub, second, PROCESS_RESPONSE, 1, out + 1, 1);
    receive(&a, PROCESS_RESPONSE, 1, in, 1);

    /* Two sends used on each plan. Consume A's remaining credits locally
     * rather than flooding the socket, then exercise both real send paths. */
    for (i = 2; i < pa->plan.budget; ++i)
        LOOP_CHECK(model_plan_take(model, &pa->plan, 1) == P2P_OK);
    LOOP_CHECK(process_node_send(&hub, association, PROCESS_REQUEST, 2, out, 1) == P2P_AGAIN);
    LOOP_CHECK(process_node_send(&hub, second, PROCESS_REQUEST, 2, out + 1, 1) == P2P_OK);
    receive_peer(&b, second, PROCESS_REQUEST, 2, out + 1, 1);
    receive_peer(&hub, second, PROCESS_RESPONSE, 2, out + 1, 1);
    LOOP_CHECK(process_node_send(&hub, association, PROCESS_REQUEST, 2, out, 1) == P2P_AGAIN);
    idle(&a);
    LOOP_CHECK(model_plan_refill(model, &pa->plan) == P2P_OK);
    LOOP_CHECK(process_node_send(&hub, association, PROCESS_REQUEST, 2, out, 1) == P2P_OK);
    receive(&a, PROCESS_REQUEST, 2, out, 1);
    receive(&hub, PROCESS_RESPONSE, 2, out, 1);
    LOOP_CHECK(model->plans[pb->plan.slot].remaining == pb->plan.budget - 3);
    LOOP_CHECK(pa->sent == 3 && pa->received == 3 && pb->sent == 3 && pb->received == 3);
    LOOP_CHECK(hub.ctx == engine && hub.table.session.engine == engine && hub.active.socket == socket &&
               hub.parked.socket == PAL_INVALID_SOCKET && !hub.rejected && !a.rejected && !b.rejected);
    /* Both a live but foreign association with its correct epoch and an
     * unknown association from A's allowed socket must be rejected. */
    for (i = 0; i < 2; ++i) {
        uint64_t id = second + i;
        /* Reuse the spare peer slot for the second negative case. */
        if (i) {
            active_data_plan old = process_node_peer(&a, second)->plan;
            LOOP_CHECK(process_node_remove(&a, second) == P2P_OK);
            closed(&a, &old);
        }
        LOOP_CHECK(process_node_route(&a, id, i ? 80 : 20, hub.active.addr.port) == P2P_OK);
        control_peer(&a, id, P2P_EV_CONNECTED);
        LOOP_CHECK(process_node_send(&a, id, PROCESS_REQUEST, 3, in, 1) == P2P_OK);
        LOOP_CHECK(p2p_poll(hub.ctx, 1000) == P2P_OK && !hub.ctx->count && hub.rejected == i + 1);
    }
    LOOP_CHECK(pa->received == 3 && pb->received == 3 && hub.table.count == 2);
    fifo_pressure(&a, &hub);
    pool_pressure(&a, &hub);
    remove_reuse(&hub, &a, &b, second);
    LOOP_CHECK(hub.ctx == engine && hub.active.socket == socket && hub.table.count == 2);
    finish(&hub);
    finish(&a);
    finish(&b);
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
    LOOP_CHECK(process_node_route(&b, association, 1, a.active.addr.port) == P2P_OK);
    process_node_finish(&b);
    LOOP_CHECK(process_node_start(&b) == P2P_OK);
    connect_pair(&a, &b, 77, P2P_EV_CONNECTED);
    old = a.table.peers[0].plan;
    LOOP_CHECK(old.sid != b.table.peers[0].plan.sid && old.path.id != b.table.peers[0].plan.path.id);
    LOOP_CHECK(old.path.generation != b.table.peers[0].plan.path.generation);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 0, data,
                                 sizeof data + 1) == P2P_TOO_LARGE);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 0, NULL, 1) == P2P_INVALID);
    LOOP_CHECK(process_node_send(&a, association, 0, 0, data, 1) == P2P_INVALID);
    LOOP_CHECK(a.table.session.model.plans[old.slot].remaining == old.budget);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 0, NULL, 0) == P2P_OK);
    LOOP_CHECK(process_node_send(&b, association, PROCESS_REQUEST, 0, data, sizeof data) == P2P_OK);
    receive(&a, PROCESS_REQUEST, 0, data, sizeof data);
    receive(&b, PROCESS_REQUEST, 0, data, 0);
    receive(&a, PROCESS_RESPONSE, 0, data, 0);
    receive(&b, PROCESS_RESPONSE, 0, data, sizeof data);
    LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, 1, data, 1) == P2P_OK);
    connect_pair(&a, &b, 78, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(process_node_route(&a, association, 77, b.active.addr.port) == P2P_STATE);
    LOOP_CHECK(model_plan_take(&a.table.session.model, &old, 1) == P2P_STATE);
    LOOP_CHECK(p2p_poll(b.ctx, 1000) == P2P_OK && !b.ctx->count && b.rejected == 1);
    for (i = 1; i <= ENGINE_EVENTS; ++i) {
        LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST, i, data, i) == P2P_OK);
        receive(&b, PROCESS_REQUEST, i, data, i);
        receive(&a, PROCESS_RESPONSE, i, data, i);
    }
    LOOP_CHECK(a.table.peers[0].sent == ENGINE_EVENTS + 3 && b.table.peers[0].received == ENGINE_EVENTS + 2);
    LOOP_CHECK(b.table.peers[0].sent == ENGINE_EVENTS + 2 && a.table.peers[0].received == ENGINE_EVENTS + 2);
    route_back(&a, &b);
    fifo_pressure(&a, &b);
    pool_pressure(&a, &b);
    finish(&a);
    finish(&b);
    capacity();
    multiplex();
    puts("PASS Process node: capacity, cross-peer rejection, pressured removal, slot reuse and recovery");
    puts("PASS Process node: single-socket two-peer duplex and independent send budgets");
    puts("PASS Process node: independent loopback, symmetric DATA, stale route, FIFO wrap, source, switchback, backpressure, cleanup");
    return 0;
}
