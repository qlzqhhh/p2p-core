#include "dual_fixture.h"
#include <string.h>

static void expect_path(dual_fixture *f, p2p_path_id path, uint32_t type, const char *text)
{
    p2p_event_v1 e;
    char data[32];
    uint32_t n = sizeof data;
    LOOP_CHECK(p2p_next_event_v1(f->ctx, &e, data, &n) == P2P_OK);
    LOOP_CHECK(e.session == f->sid && e.path == path);
    LOOP_CHECK(e.type == type && e.status == P2P_OK && e.payload_bytes == n);
    LOOP_CHECK(n == strlen(text) && !memcmp(data, text, n));
}

static void expect(dual_fixture *f, unsigned i, uint32_t type, const char *text)
{
    expect_path(f, f->leg[i].path.id, type, text);
}

static void inject(const dual_leg *sender, const dual_leg *target, p2p_sid sid,
                   uint64_t generation, const void *data, unsigned bytes)
{
    const uint64_t tag[2] = {sid, generation};
    uint8_t frame[DUAL_TAG + LOOP_MTU + 1]; /* allow a truncation probe */
    pal_addr dest = { .family = P2P_IP4, .ip = {127, 0, 0, 1}, .port = target->local.addr.port };
    LOOP_CHECK(bytes <= LOOP_MTU + 1);
    memcpy(frame, tag, sizeof tag);
    if (bytes) memcpy(frame + DUAL_TAG, data, bytes);
    LOOP_CHECK(pal_udp_send(NULL, sender->peer.socket, &dest, frame, DUAL_TAG + bytes) == P2P_OK);
}

static void exchange(dual_fixture *f, unsigned i)
{
    dual_leg *l = &f->leg[i];
    const char *tx = i ? "B-out" : "A-out", *rx = i ? "B-in" : "A-in";
    LOOP_CHECK(dual_send(f, l->path, tx, 5) == P2P_OK);
    LOOP_CHECK(p2p_poll(l->peer.ctx, 500) == P2P_OK);
    loop_expect(&l->peer, P2P_EV_DATA, tx, 5);
    LOOP_CHECK(!l->peer.rejected);
    inject(l, l, f->sid, l->path.generation, rx, 4);
    LOOP_CHECK(p2p_poll(f->ctx, 500) == P2P_OK);
    expect(f, i, P2P_EV_DATA, rx);
    LOOP_CHECK(!f->ctx->count);
}

static void fill(dual_fixture *f)
{
    p2p_event_v1 e = { .type = P2P_EV_WRITABLE };
    unsigned i;
    LOOP_CHECK(!f->ctx->count);
    for (i = 0; i < ENGINE_EVENTS - 1; ++i)
        LOOP_CHECK(p2p_engine_publish(f->ctx, &e, NULL) == P2P_OK);
    LOOP_CHECK(p2p_engine_publish(f->ctx, &e, NULL) == P2P_AGAIN);
}

static void drain_fill(dual_fixture *f)
{
    unsigned i;
    for (i = 0; i < ENGINE_EVENTS - 2; ++i)
        loop_expect(&f->leg[0].local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(f->ctx->count == 1);
}

static void released(const dual_fixture *f)
{
    const session_model *m = &f->session.model;
    unsigned i;
    LOOP_CHECK(!f->deadline_ms && !f->ctx && !f->session.engine);
    for (i = 0; i < 2; ++i) {
        const dual_leg *l = &f->leg[i];
        LOOP_CHECK(!l->token && !l->local.ctx && !l->peer.ctx && !l->peer.retry);
        LOOP_CHECK(l->local.socket == PAL_INVALID_SOCKET && l->peer.socket == PAL_INVALID_SOCKET);
        loop_check_free(&l->peer);
    }
    for (i = 0; i < MODEL_SESSIONS; ++i) {
        LOOP_CHECK(!m->sessions[i].sid && !m->sessions[i].active.id);
        LOOP_CHECK(!m->plans[i].payload && !m->plans[i].budget && !m->plans[i].remaining);
    }
    for (i = 0; i < MODEL_PATHS; ++i)
        LOOP_CHECK(!m->paths[i].owner && !m->paths[i].handle.id);
}

static void recovery(void)
{
    dual_fixture f = {0};
    dual_leg *a = &f.leg[0], *b = &f.leg[1];
    model_session s;
    active_data_plan plan;
    p2p_sid sid;
    uint64_t token, deadline;
    unsigned i;
    dual_start(&f);
    sid = f.sid;
    LOOP_CHECK(dual_advance(&f, 37) == P2P_OK);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    exchange(&f, 0);
    LOOP_CHECK(model_plan_bind(&f.session.model, sid, LOOP_MTU, 2, &plan) == P2P_OK);
    token = a->token;
    fill(&f);
    LOOP_CHECK(dual_fail(&f, a->path) == P2P_AGAIN && !f.deadline_ms && a->token == token);
    LOOP_CHECK(model_plan_take(&f.session.model, &plan, 1) == P2P_OK);
    loop_expect(&a->local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(dual_fail(&f, a->path) == P2P_OK && !a->token);
    deadline = 37 + DUAL_RECOVERY_MS;
    LOOP_CHECK(f.deadline_ms == deadline && f.ctx->count == ENGINE_EVENTS - 1);
    LOOP_CHECK(model_plan_take(&f.session.model, &plan, 1) == P2P_STATE);
    LOOP_CHECK(pal_watch_del(f.ctx->waitset, a->local.socket) == P2P_NOT_FOUND);
    LOOP_CHECK(model_snapshot(&f.session.model, sid, &s) == P2P_OK);
    LOOP_CHECK(s.state == P2P_RECOVERING && !s.active.id && !s.active.generation);
    LOOP_CHECK(dual_send(&f, a->path, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_send(&f, b->path, "x", 1) == P2P_STATE);
    drain_fill(&f);
    expect(&f, 0, P2P_EV_RECOVERING, "");
    LOOP_CHECK(loop_send(&a->peer, P2P_PACKET_POOL_DATA, "late", 4) == P2P_OK);
    LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_OK && !f.ctx->count && !a->rejected);
    LOOP_CHECK(dual_advance(&f, deadline - 1) == P2P_OK);
    LOOP_CHECK(dual_fail(&f, a->path) == P2P_NOT_FOUND && f.deadline_ms == deadline);
    token = b->token;
    fill(&f);
    LOOP_CHECK(dual_select(&f, 1) == P2P_AGAIN && b->token == token && !b->path.generation);
    LOOP_CHECK(f.deadline_ms == deadline);
    loop_expect(&a->local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(dual_select(&f, 1) == P2P_OK && !f.deadline_ms && b->token != token);
    drain_fill(&f);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(dual_advance(&f, deadline) == P2P_OK && !f.ctx->count && f.sid == sid);
    LOOP_CHECK(dual_fail(&f, a->path) == P2P_NOT_FOUND);
    exchange(&f, 1);

    /* Both real paths are gone. No candidate can extend the second window. */
    LOOP_CHECK(dual_fail(&f, b->path) == P2P_OK && !b->token);
    expect(&f, 1, P2P_EV_RECOVERING, "");
    for (i = 0; i < MODEL_PATHS; ++i) LOOP_CHECK(!f.session.model.paths[i].owner);
    LOOP_CHECK(pal_watch_del(f.ctx->waitset, b->local.socket) == P2P_NOT_FOUND);
    deadline += DUAL_RECOVERY_MS;
    LOOP_CHECK(dual_advance(&f, deadline - 1) == P2P_OK && !f.ctx->count);
    LOOP_CHECK(dual_advance(&f, deadline) == P2P_OK && !f.deadline_ms);
    LOOP_CHECK(model_snapshot(&f.session.model, sid, &s) == P2P_NOT_FOUND);
    LOOP_CHECK(f.ctx->count == 1 && !f.ctx->timers.count);
    expect_path(&f, 0, P2P_EV_CLOSED, "");
    dual_finish(&f);
    released(&f);
}

static void overdue(void)
{
    dual_fixture f = {0};
    model_session s;
    dual_start(&f);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    LOOP_CHECK(dual_fail(&f, f.leg[0].path) == P2P_OK);
    expect(&f, 0, P2P_EV_RECOVERING, "");
    fill(&f);
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS) == P2P_AGAIN);
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS + 1) == P2P_AGAIN);
    LOOP_CHECK(f.deadline_ms == DUAL_RECOVERY_MS && f.leg[1].token);
    LOOP_CHECK(model_snapshot(&f.session.model, f.sid, &s) == P2P_OK && s.state == P2P_RECOVERING);
    loop_expect(&f.leg[0].local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS - 1) == P2P_INVALID);
    LOOP_CHECK(dual_select(&f, 1) == P2P_STATE); /* Late candidate cannot win the freed slot. */
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS + 1) == P2P_OK);
    LOOP_CHECK(!f.deadline_ms && !f.leg[1].token && f.ctx->count == ENGINE_EVENTS - 1);
    LOOP_CHECK(pal_watch_del(f.ctx->waitset, f.leg[1].local.socket) == P2P_NOT_FOUND);
    drain_fill(&f);
    expect_path(&f, 0, P2P_EV_CLOSED, "");
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS + 2) == P2P_OK && !f.ctx->count);
    dual_finish(&f);
    released(&f);
}

static void quiet_peers(dual_fixture *f)
{
    unsigned i;
    for (i = 0; i < 2; ++i) {
        loop_node *n = &f->leg[i].peer;
        LOOP_CHECK(p2p_poll(n->ctx, 0) == P2P_OK && !n->ctx->count);
        LOOP_CHECK(!n->rejected && !n->truncated);
        loop_check_free(n);
    }
}

static void delivered(dual_fixture *f, unsigned i, const void *data, uint16_t bytes)
{
    loop_node *peer = &f->leg[i].peer;
    LOOP_CHECK(p2p_poll(peer->ctx, 500) == P2P_OK);
    loop_expect(peer, P2P_EV_DATA, data, bytes);
    loop_check_free(&f->leg[i].local);
    quiet_peers(f);
}

static void tx_plans(void)
{
    dual_fixture f = {0};
    active_data_plan a, b, fresh, copy;
    session_model *m = &f.session.model;
    loop_node *tx = &f.leg[1].local;
    p2p_packet_lease_v1 held[LOOP_DATA];
    uint8_t full[LOOP_MTU] = {1};
    unsigned i;
    dual_start(&f);
    LOOP_CHECK(dual_plan_bind(&f, 4, 1, &a) == P2P_NO_PATH);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    LOOP_CHECK(dual_plan_bind(&f, LOOP_MTU + 1, 1, &a) == P2P_TOO_LARGE);
    LOOP_CHECK(dual_plan_bind(&f, LOOP_MTU, 1, &a) == P2P_OK);
    LOOP_CHECK(dual_plan_send(&f, &a, NULL, 1) == P2P_INVALID);
    LOOP_CHECK(dual_plan_send(&f, &a, full, UINT32_MAX) == P2P_TOO_LARGE);
    f.leg[0].peer.addr = f.leg[1].allowed;
    LOOP_CHECK(dual_plan_send(&f, &a, "x", 1) == P2P_DENIED);
    f.leg[0].peer.addr = f.leg[0].allowed;
    LOOP_CHECK(dual_plan_send(&f, &a, full, sizeof full) == P2P_OK);
    delivered(&f, 0, full, sizeof full);
    LOOP_CHECK(dual_plan_bind(&f, LOOP_MTU, 1, &copy) == P2P_OK);
    LOOP_CHECK(dual_plan_send(&f, &copy, "x", 1) == P2P_AGAIN);

    LOOP_CHECK(dual_select(&f, 1) == P2P_OK);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(dual_plan_bind(&f, 2, 2, &b) == P2P_OK);
    LOOP_CHECK(a.sid == b.sid && b.path.id == f.leg[1].path.id);
    LOOP_CHECK(dual_plan_send(&f, &a, "x", 1) == P2P_STATE);
    LOOP_CHECK(model_plan_refill(m, &a) == P2P_STATE);
    LOOP_CHECK(dual_plan_send(&f, &b, "bad", 3) == P2P_TOO_LARGE);
    LOOP_CHECK(m->plans[b.slot].remaining == 2);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&tx->pool, P2P_PACKET_POOL_DATA,
                                           &held[i]) == P2P_PACKET_POOL_OK);
    copy = b;
    LOOP_CHECK(dual_plan_send(&f, &copy, "x", 1) == P2P_AGAIN);
    LOOP_CHECK(m->plans[b.slot].remaining == 1);
    LOOP_CHECK(tx->pool.fifo[P2P_PACKET_POOL_CONTROL].count == PACKET_CONTROL_SLOTS);
    quiet_peers(&f);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_release(&tx->pool, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(dual_plan_send(&f, &b, "ok", 2) == P2P_OK);
    delivered(&f, 1, "ok", 2);
    LOOP_CHECK(dual_plan_send(&f, &copy, "x", 1) == P2P_AGAIN);
    LOOP_CHECK(model_plan_refill(m, &copy) == P2P_OK);
    LOOP_CHECK(dual_plan_send(&f, &b, NULL, 0) == P2P_OK);
    delivered(&f, 1, NULL, 0);
    LOOP_CHECK(m->plans[b.slot].remaining == 1);

    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(dual_plan_bind(&f, LOOP_MTU, 1, &fresh) == P2P_OK);
    LOOP_CHECK(fresh.path.id == a.path.id && fresh.path.generation != a.path.generation);
    LOOP_CHECK(dual_plan_send(&f, &a, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_plan_send(&f, &b, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_plan_send(&f, &fresh, "back", 4) == P2P_OK);
    delivered(&f, 0, "back", 4);
    LOOP_CHECK(model_plan_refill(m, &fresh) == P2P_OK);
    dual_unwatch(&f, 0);
    LOOP_CHECK(dual_plan_send(&f, &fresh, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_plan_bind(&f, LOOP_MTU, 1, &copy) == P2P_STATE);
    LOOP_CHECK(m->plans[fresh.slot].remaining == 1);
    quiet_peers(&f);
    dual_finish(&f);
    released(&f);
    puts("PASS endpoint TX plans: A-B-A, stale generation, MTU, DATA pressure and shared credits");
}

static void rx_pressure(void)
{
    dual_fixture f = {0};
    dual_leg *a = &f.leg[0];
    p2p_packet_pool_v1 *pool = &a->local.pool;
    p2p_packet_lease_v1 held[LOOP_DATA];
    uint8_t full[LOOP_MTU + 1] = {1}, copy[LOOP_MTU];
    p2p_event_v1 e;
    uint32_t bytes = sizeof copy;
    uint64_t gen;
    unsigned i;
    dual_start(&f);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    gen = a->path.generation;
    inject(a, a, f.sid + 1, gen, "wrong", 5);
    inject(a, a, f.sid, gen, full, sizeof full);
    LOOP_CHECK(loop_send(&a->peer, P2P_PACKET_POOL_DATA, "short", 5) == P2P_OK);
    for (i = 1; i <= 3; ++i) {
        LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && !f.ctx->count && a->rejected == i);
        loop_check_free(&a->local);
    }

    fill(&f);
    inject(a, a, f.sid, gen, "first", 5);
    inject(a, a, f.sid, gen, NULL, 0);
    for (i = 0; i < 2; ++i) {
        LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_AGAIN && f.ctx->count == ENGINE_EVENTS - 1);
        loop_check_free(&a->local);
    }
    loop_expect(&a->local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_OK);
    drain_fill(&f);
    expect(&f, 0, P2P_EV_DATA, "first");
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK);
    expect(&f, 0, P2P_EV_DATA, "");
    LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_OK && !f.ctx->count);

    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, &held[i]) == P2P_PACKET_POOL_OK);
    full[LOOP_MTU - 1] = 42;
    inject(a, a, f.sid, gen, full, LOOP_MTU);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_AGAIN && !f.ctx->count);
    LOOP_CHECK(pool->fifo[P2P_PACKET_POOL_CONTROL].count == PACKET_CONTROL_SLOTS);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_release(pool, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK);
    loop_check_free(&a->local);
    LOOP_CHECK(p2p_next_event_v1(f.ctx, &e, copy, &bytes) == P2P_OK);
    LOOP_CHECK(e.type == P2P_EV_DATA && e.session == f.sid && e.path == a->path.id);
    LOOP_CHECK(bytes == LOOP_MTU && !memcmp(copy, full, bytes));

    /* The blocked A packet survives both switches in the kernel. */
    fill(&f);
    inject(a, a, f.sid, gen, "old", 3);
    LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_AGAIN);
    loop_expect(&a->local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(dual_select(&f, 1) == P2P_OK);
    drain_fill(&f);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_PATH_CHANGED, "");
    inject(a, a, f.sid, gen, "delayed", 7);
    inject(a, a, f.sid, a->path.generation, "new", 3);
    for (i = 4; i <= 5; ++i)
        LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && !f.ctx->count && a->rejected == i);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK);
    expect(&f, 0, P2P_EV_DATA, "new");

    fill(&f);
    inject(a, a, f.sid, a->path.generation, "closing", 7);
    LOOP_CHECK(p2p_poll(f.ctx, 0) == P2P_AGAIN);
    LOOP_CHECK(session_engine_close(&f.session, f.sid) == P2P_AGAIN);
    loop_expect(&a->local, P2P_EV_WRITABLE, NULL, 0);
    LOOP_CHECK(session_engine_close(&f.session, f.sid) == P2P_OK);
    drain_fill(&f);
    expect(&f, 0, P2P_EV_CLOSED, "");
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && !f.ctx->count && a->rejected == 6);
    loop_check_free(&a->local);
    dual_finish(&f);
    released(&f);
    puts("PASS session RX: FIFO and DATA pool retries, stale A-B-A packets, close and MTU");
}

int main(void)
{
    dual_fixture f = {0};
    dual_leg *a = &f.leg[0], *b = &f.leg[1];
    p2p_sid sid;
    model_path old;
    pal_event stale = { .events = PAL_READ };
    dual_start(&f);
    sid = f.sid;
    LOOP_CHECK(a->peer.ctx != b->peer.ctx && a->peer.ctx != f.ctx && b->peer.ctx != f.ctx);
    LOOP_CHECK(a->peer.socket != b->peer.socket);
    LOOP_CHECK(a->local.ctx == b->local.ctx && a->local.ctx == f.session.engine);
    LOOP_CHECK(a->local.socket != b->local.socket && a->local.addr.port != b->local.addr.port);
    LOOP_CHECK(a->allowed.port != b->allowed.port);
    LOOP_CHECK(dual_send(&f, a->path, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    exchange(&f, 0);
    old = a->path;
    stale.token = a->token;
    a->peer.addr.ip[3] = 2;
    LOOP_CHECK(dual_send(&f, old, "x", 1) == P2P_DENIED);
    a->peer.addr = b->allowed;
    LOOP_CHECK(dual_send(&f, old, "x", 1) == P2P_DENIED);
    a->peer.addr = a->allowed;
    /* A real datagram from the other permitted port is still wrong for A. */
    inject(b, a, sid, old.generation, "x", 1);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && a->rejected == 1 && !f.ctx->count);
    LOOP_CHECK(dual_select(&f, 1) == P2P_OK);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(f.sid == sid && dual_fail(&f, old) == P2P_NOT_FOUND && !f.deadline_ms);
    LOOP_CHECK(dual_send(&f, old, "x", 1) == P2P_STATE);
    inject(a, a, sid, old.generation, "late", 4);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && a->rejected == 2 && !f.ctx->count);
    exchange(&f, 1);
    inject(a, a, sid, old.generation, "queued", 6);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK);
    expect(&f, 0, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && a->rejected == 3 && !f.ctx->count);
    LOOP_CHECK(f.sid == sid && dual_fail(&f, old) == P2P_NOT_FOUND && !f.deadline_ms);
    LOOP_CHECK(a->path.generation != old.generation && dual_send(&f, old, "x", 1) == P2P_STATE);
    inject(a, a, sid, a->path.generation, "fresh", 5);
    LOOP_CHECK(f.ctx->ready(f.ctx, &stale) == P2P_OK && !f.ctx->count);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK);
    expect(&f, 0, P2P_EV_DATA, "fresh");
    stale.token = a->token;
    dual_unwatch(&f, 0);
    LOOP_CHECK(pal_watch_del(f.ctx->waitset, a->local.socket) == P2P_NOT_FOUND);
    LOOP_CHECK(dual_send(&f, a->path, "x", 1) == P2P_STATE);
    LOOP_CHECK(f.ctx->ready(f.ctx, &stale) == P2P_OK && !f.ctx->count);
    LOOP_CHECK(dual_select(&f, 1) == P2P_OK);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(session_engine_close(&f.session, f.sid) == P2P_OK);
    expect(&f, 1, P2P_EV_CLOSED, "");
    LOOP_CHECK(dual_send(&f, b->path, "x", 1) == P2P_STATE);
    dual_finish(&f);
    dual_start(&f);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK && a->path.id != old.id && a->token != stale.token);
    expect(&f, 0, P2P_EV_CONNECTED, "");
    LOOP_CHECK(dual_send(&f, old, "x", 1) == P2P_STATE);
    LOOP_CHECK(dual_fail(&f, a->path) == P2P_OK && f.deadline_ms);
    expect(&f, 0, P2P_EV_RECOVERING, "");
    LOOP_CHECK(p2p_stop(f.ctx) == P2P_OK && p2p_poll(f.ctx, 0) == P2P_OK);
    LOOP_CHECK(dual_advance(&f, DUAL_RECOVERY_MS) == P2P_STATE);
    loop_expect(&a->local, P2P_EV_STOPPED, NULL, 0);
    LOOP_CHECK(!f.ctx->count && !f.ctx->timers.count && !f.ctx->timers.slots);
    LOOP_CHECK(!f.session.engine && !f.ctx->waitset);
    dual_finish(&f);
    released(&f);
    recovery();
    overdue();
    tx_plans();
    rx_pressure();
    puts("PASS two PAL UDP round trips on one session Engine, peer filtering, stale paths and unregister");
    puts("PASS stable sid, stale failures, bounded recovery, FIFO retries and resource cleanup");
    return 0;
}
