#include "udp_endpoint.h"
#include "engine.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned calls;
static pal_rc fault;

pal_rc __real_pal_udp_send(pal_env *, pal_socket, const pal_addr *, const void *, uint32_t);
pal_rc __wrap_pal_udp_send(pal_env *env, pal_socket s, const pal_addr *dst,
                           const void *buf, uint32_t size)
{
    ++calls;
    if (fault) return fault;
    return __real_pal_udp_send(env, s, dst, buf, size);
}

static p2p_rc fill(uint8_t *buf, uint16_t size, const data_peer *peer, const void *arg)
{
    assert(peer->association <= 2 && size == 4);
    if (!arg) return P2P_INVALID;
    memcpy(buf, arg, size);
    return P2P_OK;
}

static bool decode(const uint8_t *buf, uint32_t bytes, udp_view *view, void *arg)
{
    assert(bytes == 3 && !memcmp(buf, "abc", bytes));
    if (!arg) return false;
    *view = *(const udp_view *)arg;
    return true;
}

static void receive_test(udp_endpoint *active, udp_endpoint *sender, peer_table *table,
                         p2p_packet_pool_v1 *pool)
{
    p2p_t *ctx = table->session.engine;
    data_peer *p = peer_find(table, 1);
    active_data_plan plan = p->plan;
    pal_event io = { .token = active->addr.port, .events = PAL_READ };
    udp_view valid = {1, 2, 1, 2};
    udp_view views[] = {{1, 2, UINT32_MAX, 1}, {1, 2, 1, UINT32_MAX},
                        {1, 2, 2, 2}, {1, 1, 0, 3}};
    unsigned i, before = ctx->count;
    const engine_event *event = &ctx->events[(ctx->head + before) % ENGINE_EVENTS];
    assert(udp_receive(active, table, pool, &io, 4, decode, NULL) == P2P_OK);
    assert(pal_udp_send(NULL, sender->socket, &active->addr, "abcde", 5) == P2P_OK);
    assert(udp_receive(active, table, pool, &io, 4, decode, NULL) == P2P_PROTOCOL);
    for (i = 0; i < sizeof views / sizeof views[0]; ++i) {
        assert(pal_udp_send(NULL, sender->socket, &active->addr, "abc", 3) == P2P_OK);
        assert(udp_receive(active, table, pool, &io, 4, decode, &views[i]) == P2P_PROTOCOL);
        assert(!p->received && ctx->count == before && pool->fifo[P2P_PACKET_POOL_DATA].count == 1);
    }
    p->plan.slot = MODEL_SESSIONS;
    assert(pal_udp_send(NULL, sender->socket, &active->addr, "abc", 3) == P2P_OK);
    assert(udp_receive(active, table, pool, &io, 4, decode, &valid) == P2P_PROTOCOL);
    p->plan = plan;
    assert(pal_udp_send(NULL, sender->socket, &active->addr, "abc", 3) == P2P_OK);
    assert(udp_receive(active, table, pool, &io, 4, decode, NULL) == P2P_PROTOCOL);
    assert(pal_udp_send(NULL, sender->socket, &active->addr, "abc", 3) == P2P_OK);
    ++io.token;
    assert(udp_receive(active, table, pool, &io, 4, decode, NULL) == P2P_IO);
    --io.token;
    assert(udp_receive(active, table, pool, &io, 4, decode, &valid) == P2P_OK);
    memset(pool->base, 0, pool->stride);
    assert(ctx->count == before + 1 && p->received == 1 && event->header.type == P2P_EV_DATA);
    assert(event->header.session == plan.sid && event->header.path == plan.path.id);
    assert(event->header.payload_bytes == 2 && !memcmp(event->payload, "bc", 2));
    assert(pool->fifo[P2P_PACKET_POOL_DATA].count == 1 && pool->fifo[P2P_PACKET_POOL_CONTROL].count == 1);
}

/* Two one-byte tags and an opaque binary payload, no process framing. */
static p2p_rc pack(uint8_t *buf, uint16_t size, const data_peer *p, const void *arg)
{
    assert(size == 4 && p->association < 256 && p->generation < 256);
    buf[0] = (uint8_t)p->association;
    buf[1] = (uint8_t)p->generation;
    memcpy(buf + 2, arg, 2);
    return P2P_OK;
}

static bool unpack(const uint8_t *buf, uint32_t size, udp_view *view, void *arg)
{
    (void)arg;
    if (size < 2) return false;
    *view = (udp_view){buf[0], buf[1], 2, size - 2};
    return true;
}

static void isolation_test(udp_endpoint *active, udp_endpoint *bound, udp_endpoint *parked,
                           peer_table *table, p2p_packet_pool_v1 *pool)
{
    const uint8_t payload[] = {0, 0xfe};
    udp_endpoint sender = { .socket = PAL_INVALID_SOCKET };
    peer_table other = {0};
    p2p_t *ctx, *dst = table->session.engine;
    pal_event io = { .token = active->addr.port, .events = PAL_READ };
    active_data_plan other_plan;
    model_path other_alt;
    data_peer *p;
    p2p_packet_lease_v1 held;
    uint32_t other_sid;
    unsigned before, initial_budget, received = peer_find(table, 1)->received;
    const engine_event *event;
    p2p_event_v1 e = { .type = P2P_EV_DATA };
    uint32_t bytes = 0;
    assert(p2p_create(P2P_ABI_V1, &ctx) == P2P_OK);
    assert(p2p_start(ctx) == P2P_OK && p2p_poll(ctx, 0) == P2P_OK);
    assert(session_engine_bind(&other.session, ctx) == P2P_OK);
    assert(udp_activate(ctx, &sender, bound) == P2P_OK);
    assert(udp_activate(ctx, active, parked) == P2P_STATE);
    assert(peer_route(&other, 1, 2, sender.addr.port, active->addr.port, 2, 3) == P2P_OK);
    assert(peer_route(&other, 2, 2, sender.addr.port, active->addr.port, 2, 2) == P2P_OK);
    p = peer_find(&other, 1);
    initial_budget = other.session.model.plans[p->plan.slot].remaining;
    assert(initial_budget == 3 && peer_find(&other, 2)->plan.budget == 2);
    other_plan = peer_find(&other, 1)->plan;
    other_alt = peer_find(&other, 1)->alternate;
    other_sid = other_plan.sid;
    /* Queue pressure must leave route, plan and both Peer slots intact. */
    while (ctx->count < ENGINE_EVENT_LIMIT) assert(p2p_engine_publish(ctx, &e, NULL) == P2P_OK);
    assert(peer_route(&other, 1, 3, sender.addr.port, active->addr.port, 2, 5) == P2P_AGAIN);
    assert(peer_find(&other, 1)->generation == 2 && peer_find(&other, 1)->plan.sid == other_sid);
    assert(peer_find(&other, 1)->plan.budget == 3 &&
           other.session.model.plans[other_plan.slot].remaining == initial_budget);
    assert(peer_find(&other, 1)->alternate.id == other_alt.id && other.count == 2);
    {
        uint16_t remaining = other.session.model.plans[peer_find(&other, 2)->plan.slot].remaining;
        assert(peer_remove(&other, 2) == P2P_AGAIN);
        assert(other.count == 2 && peer_find(&other, 2)->generation == 2 &&
               other.session.model.plans[peer_find(&other, 2)->plan.slot].remaining == remaining);
    }
    while (ctx->count) assert(p2p_next_event_v1(ctx, &e, NULL, &bytes) == P2P_OK);
    before = calls;
    assert(udp_send_planned(active, &other, pool, 1, 2, 2, pack, payload) == P2P_STATE);
    assert(other.session.model.plans[p->plan.slot].remaining == p->plan.budget);
    assert(udp_send_planned(active, &other, pool, 2, 2, 2, pack, payload) == P2P_STATE);
    assert(other.session.model.plans[peer_find(&other, 2)->plan.slot].remaining == 2);
    assert(p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, &held) == P2P_PACKET_POOL_OK);
    assert(udp_send_planned(&sender, &other, pool, 1, 2, 2, pack, payload) == P2P_AGAIN);
    assert(other.session.model.plans[p->plan.slot].remaining == 2);
    assert(calls == before && !p->sent && pool->fifo[P2P_PACKET_POOL_CONTROL].count == 1);
    assert(model_plan_refill(&other.session.model, &p->plan) == P2P_OK);
    assert(other.session.model.plans[p->plan.slot].remaining == 3);
    assert(p2p_packet_pool_release(pool, &held) == P2P_PACKET_POOL_OK);
    assert(udp_send_planned(&sender, &other, pool, 1, 2, 2, pack, payload) == P2P_OK);
    assert(other.session.model.plans[p->plan.slot].remaining == 2);
    assert(udp_send_planned(&sender, &other, pool, 1, 2, 2, pack, payload) == P2P_OK);
    assert(udp_send_planned(&sender, &other, pool, 1, 2, 2, pack, payload) == P2P_OK);
    assert(other.session.model.plans[p->plan.slot].remaining == 0);
    assert(udp_send_planned(&sender, &other, pool, 1, 2, 2, pack, payload) == P2P_AGAIN);
    assert(udp_send_planned(&sender, &other, pool, 2, 2, 2, pack, payload) == P2P_OK);
    assert(other.session.model.plans[peer_find(&other, 2)->plan.slot].remaining == 1);
    assert(p->sent == 3 && calls == before + 4);
    /* Every refusal below must leave this single datagram pending. */
    assert(udp_receive(active, &other, pool, &io, 4, unpack, NULL) == P2P_STATE);
    assert(udp_receive(active, table, pool, &io, 5, unpack, NULL) == P2P_TOO_LARGE);
    assert(p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, &held) == P2P_PACKET_POOL_OK);
    assert(udp_receive(active, table, pool, &io, 4, unpack, NULL) == P2P_AGAIN);
    assert(p2p_packet_pool_release(pool, &held) == P2P_PACKET_POOL_OK);
    while (dst->count < ENGINE_EVENTS - 1) assert(p2p_engine_publish(dst, &e, NULL) == P2P_OK);
    assert(udp_receive(active, table, pool, &io, 4, unpack, NULL) == P2P_AGAIN);
    assert(p2p_next_event_v1(dst, &e, NULL, &bytes) == P2P_OK);
    event = &dst->events[(dst->head + dst->count) % ENGINE_EVENTS];
    assert(udp_receive(active, table, pool, &io, 4, unpack, NULL) == P2P_OK);
    assert(dst->count == ENGINE_EVENTS - 1 && event->header.type == P2P_EV_DATA);
    assert(event->header.payload_bytes == 2 && !memcmp(event->payload, payload, 2));
    assert(!p->received && peer_find(table, 1)->received == received + 1);
    assert(pool->fifo[P2P_PACKET_POOL_DATA].count == 1 && pool->fifo[P2P_PACKET_POOL_CONTROL].count == 1);
    p2p_destroy(ctx);
    assert(udp_close(&sender) == P2P_OK);
}

int main(void)
{
    udp_endpoint active = { .socket = PAL_INVALID_SOCKET }, next = active, receiver = active;
    p2p_t *ctx;
    peer_table table = {0};
    data_peer *p;
    p2p_packet_pool_v1 pool;
    const p2p_packet_pool_config_v1 config = {4, 1, 1, 0, 0};
    uint8_t storage[8], used[2], buf[4];
    uint16_t gen[2], slots[2], budget;
    pal_socket old;
    pal_addr from;
    uint32_t bytes;
    active_data_plan plan;
    assert(p2p_packet_pool_init_indexed(&pool, storage, &config, gen, used, slots, 2));
    assert(p2p_create(P2P_ABI_V1, &ctx) == P2P_OK);
    assert(p2p_start(ctx) == P2P_OK && p2p_poll(ctx, 0) == P2P_OK);
    assert(session_engine_bind(&table.session, ctx) == P2P_OK);
    assert(udp_bind_loopback(&next, 0) == P2P_OK);
    assert(udp_bind_loopback(&receiver, next.addr.port) == PAL_ADDR_IN_USE);
    assert(receiver.socket == PAL_INVALID_SOCKET && !receiver.addr.port);
    assert(udp_bind_loopback(&receiver, 0) == P2P_OK);
    assert(udp_activate(ctx, &active, &next) == P2P_OK);
    old = active.socket;
    assert(udp_bind_loopback(&next, 0) == P2P_OK);
    /* Duplicate watch and missing old watch must both be atomic. */
    assert(pal_watch_add(ctx->waitset, next.socket, PAL_READ, 9) == P2P_OK);
    assert(udp_activate(ctx, &active, &next) == P2P_STATE && active.socket == old);
    assert(pal_watch_del(ctx->waitset, next.socket) == P2P_OK);
    assert(pal_watch_del(ctx->waitset, old) == P2P_OK);
    assert(udp_activate(ctx, &active, &next) == P2P_NOT_FOUND && active.socket == old);
    assert(pal_watch_del(ctx->waitset, next.socket) == P2P_NOT_FOUND);
    assert(pal_watch_add(ctx->waitset, old, PAL_READ, active.addr.port) == P2P_OK);
    assert(peer_route(&table, 1, 1, active.addr.port, receiver.addr.port, 4, 0) == P2P_INVALID);
    assert(!peer_find(&table, 1) && table.count == 0 && table.session.model.last_sid == 0);
    assert(peer_route(&table, 1, 1, active.addr.port, receiver.addr.port, 4, 3) == P2P_OK);
    p = peer_find(&table, 1);
    assert(p && p->plan.budget == 3 && table.session.model.plans[p->plan.slot].remaining == 3);
    plan = p->plan;
    budget = plan.budget;
    p->allowed.ip[3] = 2;
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 0, fill, "test") == P2P_INVALID);
    p->allowed.ip[3] = 1;
    assert(udp_send_planned(&active, &table, &pool, 1, UINT32_MAX, 1, fill, NULL) == P2P_TOO_LARGE);
    assert(table.session.model.plans[plan.slot].remaining == budget);
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 1, fill, NULL) == P2P_TOO_LARGE);
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 0, fill, NULL) == P2P_INVALID);
    assert(!calls);
    fault = P2P_IO;
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 0, fill, "test") == P2P_IO);
    assert(calls == 1 && !p->sent && table.session.model.plans[plan.slot].remaining == budget - 3);
    assert(pool.fifo[P2P_PACKET_POOL_DATA].count == 1 && pool.fifo[P2P_PACKET_POOL_CONTROL].count == 1);
    fault = P2P_OK;
    assert(udp_activate(ctx, &active, &next) == P2P_OK && next.socket == old);
    assert(pal_watch_del(ctx->waitset, old) == P2P_NOT_FOUND);
    /* The configured attempt budget is per route generation. */
    assert(peer_route(&table, 1, 2, active.addr.port, receiver.addr.port, 4, 2) == P2P_OK);
    assert(peer_find(&table, 1)->plan.budget == 2 &&
           table.session.model.plans[plan.slot].remaining == 2);
    assert(model_plan_take(&table.session.model, &plan, 1) == P2P_STATE);
    assert(udp_send_planned(&next, &table, &pool, 1, 4, 0, fill, "test") == P2P_STATE);
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 0, fill, "test") == P2P_OK);
    assert(calls == 2 && p->sent == 1 && !used[0] && !used[1]);
    assert(pal_udp_recv(NULL, receiver.socket, &from, buf, sizeof buf, &bytes) == P2P_OK);
    assert(from.port == active.addr.port && bytes == 4 && !memcmp(buf, "test", 4));
    receive_test(&active, &receiver, &table, &pool);
    isolation_test(&active, &receiver, &next, &table, &pool);
    p2p_destroy(ctx);
    assert(udp_send_planned(&active, &table, &pool, 1, 4, 0, fill, "test") == P2P_STATE);
    assert(udp_close(&active) == P2P_OK && udp_close(&next) == P2P_OK);
    assert(udp_close(&receiver) == P2P_OK);
    puts("PASS UDP endpoint: watch rollback, failed attempts, lease recovery and migration without codec");
    return 0;
}
