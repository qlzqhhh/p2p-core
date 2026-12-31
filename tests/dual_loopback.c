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

static void exchange(dual_fixture *f, unsigned i)
{
    dual_leg *l = &f->leg[i];
    const char *tx = i ? "B-out" : "A-out", *rx = i ? "B-in" : "A-in";
    LOOP_CHECK(dual_send(f, l->path, tx, 5) == P2P_OK);
    LOOP_CHECK(p2p_poll(l->peer.ctx, 500) == P2P_OK);
    loop_expect(&l->peer, P2P_EV_DATA, tx, 5);
    LOOP_CHECK(!l->peer.rejected);
    LOOP_CHECK(loop_send(&l->peer, P2P_PACKET_POOL_DATA, rx, 4) == P2P_OK);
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
    LOOP_CHECK(pal_udp_send(NULL, b->peer.socket, &a->local.addr, "x", 1) == P2P_OK);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && a->rejected == 1 && !f.ctx->count);
    LOOP_CHECK(dual_select(&f, 1) == P2P_OK);
    expect(&f, 1, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(f.sid == sid && dual_fail(&f, old) == P2P_NOT_FOUND && !f.deadline_ms);
    LOOP_CHECK(dual_send(&f, old, "x", 1) == P2P_STATE);
    LOOP_CHECK(loop_send(&a->peer, P2P_PACKET_POOL_DATA, "late", 4) == P2P_OK);
    LOOP_CHECK(p2p_poll(f.ctx, 500) == P2P_OK && a->rejected == 2 && !f.ctx->count);
    exchange(&f, 1);
    LOOP_CHECK(loop_send(&a->peer, P2P_PACKET_POOL_DATA, "queued", 6) == P2P_OK);
    LOOP_CHECK(dual_select(&f, 0) == P2P_OK && a->rejected == 3);
    expect(&f, 0, P2P_EV_PATH_CHANGED, "");
    LOOP_CHECK(f.sid == sid && dual_fail(&f, old) == P2P_NOT_FOUND && !f.deadline_ms);
    LOOP_CHECK(a->path.generation != old.generation && dual_send(&f, old, "x", 1) == P2P_STATE);
    LOOP_CHECK(loop_send(&a->peer, P2P_PACKET_POOL_DATA, "fresh", 5) == P2P_OK);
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
    puts("PASS two PAL UDP round trips on one session Engine, peer filtering, stale paths and unregister");
    puts("PASS stable sid, stale failures, bounded recovery, FIFO retries and resource cleanup");
    return 0;
}
