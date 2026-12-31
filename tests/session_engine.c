#include "session_engine.h"
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void expect(p2p_t *ctx, uint32_t type, p2p_sid sid, p2p_path_id path)
{
    p2p_event_v1 e;
    uint32_t n = 0;
    CHECK(p2p_next_event_v1(ctx, &e, NULL, &n) == P2P_OK);
    CHECK(e.type == type && e.session == sid && e.path == path);
    CHECK(!n && !e.payload_bytes && !e.channel && e.status == P2P_OK);
}

static p2p_t *start(session_engine *a)
{
    p2p_t *ctx;
    session_engine other = {0};
    CHECK(p2p_create(P2P_ABI_V1, &ctx) == P2P_OK);
    CHECK(session_engine_bind(a, ctx) == P2P_STATE);
    CHECK(p2p_start(ctx) == P2P_OK && p2p_poll(ctx, 0) == P2P_OK);
    expect(ctx, P2P_EV_STARTED, 0, 0);
    ctx->adapter = a;
    CHECK(session_engine_bind(a, ctx) == P2P_OK);
    CHECK(session_engine_bind(&other, ctx) == P2P_STATE && !other.engine);
    CHECK(ctx->adapter == a);
    return ctx;
}

static p2p_sid prepare(session_engine *a, model_path *p)
{
    p2p_sid sid;
    CHECK(session_engine_open(a, P2P_AUTO, &sid) == P2P_OK);
    CHECK(session_engine_authorize(a, sid, true, true) == P2P_OK);
    CHECK(session_engine_add(a, sid, P2P_DIRECT, p) == P2P_OK);
    return sid;
}

static void lifecycle(void)
{
    session_engine a = {0};
    p2p_t *ctx = start(&a);
    model_path direct, relay, stale;
    p2p_sid sid = prepare(&a, &direct), pending;
    active_data_plan plan;
    CHECK(session_engine_add(&a, sid, P2P_RELAYED, &relay) == P2P_OK);
    CHECK(!ctx->count);
    CHECK(session_engine_select(&a, sid, &direct) == P2P_OK && direct.generation);
    stale = direct;
    CHECK(session_engine_select(&a, sid, &direct) == P2P_OK && ctx->count == 1);
    CHECK(model_plan_bind(&a.model, sid, 256, 3, &plan) == P2P_OK);
    CHECK(session_engine_select(&a, sid, &relay) == P2P_OK);
    CHECK(model_plan_take(&a.model, &plan, 1) == P2P_STATE);
    CHECK(session_engine_select(&a, sid, &direct) == P2P_OK);
    CHECK(session_engine_fail_active(&a, sid, stale) == P2P_NOT_FOUND);
    CHECK(session_engine_fail_active(&a, sid, direct) == P2P_OK);
    CHECK(session_engine_select(&a, sid, &relay) == P2P_OK);
    CHECK(session_engine_close(&a, sid) == P2P_OK);
    CHECK(session_engine_open(&a, P2P_AUTO, &pending) == P2P_OK);
    CHECK(session_engine_close(&a, pending) == P2P_OK);
    CHECK(session_engine_authorize(&a, pending, true, true) == P2P_NOT_FOUND);
    expect(ctx, P2P_EV_CONNECTED, sid, direct.id);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, relay.id);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, direct.id);
    expect(ctx, P2P_EV_RECOVERING, sid, direct.id);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, relay.id);
    expect(ctx, P2P_EV_CLOSED, sid, relay.id);
    expect(ctx, P2P_EV_CLOSED, pending, 0);
    CHECK(!ctx->count);
    sid = prepare(&a, &direct);
    CHECK(session_engine_select(&a, sid, &direct) == P2P_OK);
    CHECK(model_plan_bind(&a.model, sid, 256, 3, &plan) == P2P_OK);
    p2p_destroy(ctx);
    CHECK(!a.engine && !a.model.sessions[0].sid && !a.model.paths[0].owner);
    CHECK(!a.model.plans[0].remaining && model_plan_take(&a.model, &plan, 1) == P2P_STATE);
}

static void backpressure(void)
{
    session_engine a = {0};
    p2p_t *ctx = start(&a);
    model_path p;
    p2p_sid sid = prepare(&a, &p);
    session_model before;
    p2p_event_v1 fill = { .type = P2P_EV_WRITABLE };
    unsigned i;
    for (i = 0; i < ENGINE_EVENTS - 1; ++i)
        CHECK(p2p_engine_publish(ctx, &fill, NULL) == P2P_OK);
    memcpy(&before, &a.model, sizeof before);
    CHECK(session_engine_select(&a, sid, &p) == P2P_AGAIN);
    CHECK(!p.generation && !memcmp(&before, &a.model, sizeof before));
    expect(ctx, fill.type, 0, 0);
    CHECK(session_engine_select(&a, sid, &p) == P2P_OK && p.generation == 1);
    CHECK(session_engine_select(&a, sid, &p) == P2P_OK);
    memcpy(&before, &a.model, sizeof before);
    CHECK(session_engine_remove(&a, sid, p) == P2P_AGAIN);
    CHECK(session_engine_close(&a, sid) == P2P_AGAIN);
    CHECK(!memcmp(&before, &a.model, sizeof before));
    CHECK(p2p_stop(ctx) == P2P_OK);
    CHECK(session_engine_close(&a, sid) == P2P_STATE && a.engine == ctx);
    CHECK(p2p_poll(ctx, 0) == P2P_OK && !a.engine && !a.model.sessions[0].sid);
    for (i = 0; i < ENGINE_EVENTS - 2; ++i) expect(ctx, fill.type, 0, 0);
    expect(ctx, P2P_EV_CONNECTED, sid, p.id);
    expect(ctx, P2P_EV_STOPPED, 0, 0);
    CHECK(!ctx->count);
    p2p_destroy(ctx);
}

/* Every step starts and ends with the ordinary FIFO full. */
#define RETRY(op) do { \
    memcpy(&before, &a.model, sizeof before); \
    CHECK((op) == P2P_AGAIN); \
    CHECK(!memcmp(&before, &a.model, sizeof before)); \
    CHECK(ctx->count == ENGINE_EVENTS - 1); \
    expect(ctx, fill.type, 0, 0); \
    CHECK((op) == P2P_OK && ctx->count == ENGINE_EVENTS - 1); \
} while (0)

static void retry_transitions(void)
{
    session_engine a = {0};
    p2p_t *ctx = start(&a);
    model_path direct, relay, replacement;
    p2p_sid sid = prepare(&a, &direct), pending;
    session_model before;
    active_data_plan plan;
    p2p_event_v1 fill = { .type = P2P_EV_WRITABLE };
    unsigned i;
    CHECK(session_engine_add(&a, sid, P2P_RELAYED, &relay) == P2P_OK);
    CHECK(session_engine_select(&a, sid, &direct) == P2P_OK);
    expect(ctx, P2P_EV_CONNECTED, sid, direct.id);
    CHECK(model_plan_bind(&a.model, sid, 256, 2, &plan) == P2P_OK);
    CHECK(model_plan_take(&a.model, &plan, 1) == P2P_OK);
    for (i = 0; i < ENGINE_EVENTS - 1; ++i)
        CHECK(p2p_engine_publish(ctx, &fill, NULL) == P2P_OK);
    RETRY(session_engine_select(&a, sid, &relay));
    CHECK(relay.generation == direct.generation + 1);
    CHECK(model_plan_take(&a.model, &plan, 1) == P2P_STATE);
    RETRY(session_engine_fail_active(&a, sid, relay));
    CHECK(session_engine_fail_active(&a, sid, relay) == P2P_NOT_FOUND);
    RETRY(session_engine_select(&a, sid, &direct));
    RETRY(session_engine_remove(&a, sid, direct));
    CHECK(session_engine_remove(&a, sid, direct) == P2P_NOT_FOUND);
    CHECK(session_engine_add(&a, sid, P2P_DIRECT, &replacement) == P2P_OK);
    RETRY(session_engine_select(&a, sid, &replacement));
    CHECK(model_plan_bind(&a.model, sid, 256, 2, &plan) == P2P_OK);
    RETRY(session_engine_close(&a, sid));
    CHECK(model_plan_refill(&a.model, &plan) == P2P_STATE);
    CHECK(session_engine_open(&a, P2P_AUTO, &pending) == P2P_OK);
    RETRY(session_engine_close(&a, pending));
    CHECK(session_engine_authorize(&a, pending, true, true) == P2P_NOT_FOUND);
    CHECK(session_engine_close(&a, pending) == P2P_NOT_FOUND);
    CHECK(session_engine_select(&a, sid, &replacement) == P2P_NOT_FOUND);
    for (i = 0; i < ENGINE_EVENTS - 1 - 7; ++i) expect(ctx, fill.type, 0, 0);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, relay.id);
    expect(ctx, P2P_EV_RECOVERING, sid, relay.id);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, direct.id);
    expect(ctx, P2P_EV_RECOVERING, sid, direct.id);
    expect(ctx, P2P_EV_PATH_CHANGED, sid, replacement.id);
    expect(ctx, P2P_EV_CLOSED, sid, replacement.id);
    expect(ctx, P2P_EV_CLOSED, pending, 0);
    CHECK(!ctx->count);
    p2p_destroy(ctx);
}
#undef RETRY

static void rebind(bool stop)
{
    session_engine a = {0};
    p2p_t *ctx = start(&a), *next;
    model_path old, current;
    p2p_sid sid = prepare(&a, &old), fresh;
    active_data_plan plan, live;
    unsigned i;
    CHECK(session_engine_select(&a, sid, &old) == P2P_OK);
    CHECK(model_plan_bind(&a.model, sid, 256, 1, &plan) == P2P_OK);
    for (i = 1; i < MODEL_SESSIONS; ++i) {
        fresh = prepare(&a, &current);
        CHECK(session_engine_select(&a, fresh, &current) == P2P_OK);
        CHECK(model_plan_bind(&a.model, fresh, 256, 1, &live) == P2P_OK);
    }
    if (stop) {
        CHECK(p2p_stop(ctx) == P2P_OK && p2p_poll(ctx, 0) == P2P_OK);
        CHECK(ctx->count == MODEL_SESSIONS + 1 && !ctx->teardown && !ctx->teardown_arg);
    } else {
        p2p_destroy(ctx);
    }
    CHECK(!a.engine && session_engine_close(&a, sid) == P2P_STATE);
    for (i = 0; i < MODEL_SESSIONS; ++i) {
        CHECK(!a.model.sessions[i].sid && !a.model.sessions[i].active.id);
        CHECK(!a.model.plans[i].budget && !a.model.plans[i].remaining && !a.model.plans[i].payload);
    }
    for (i = 0; i < MODEL_PATHS; ++i)
        CHECK(!a.model.paths[i].owner && !a.model.paths[i].handle.id);
    next = start(&a);
    if (stop) p2p_destroy(ctx); /* Old teardown cannot detach the new binding. */
    fresh = prepare(&a, &current);
    CHECK(fresh > MODEL_SESSIONS && current.id > MODEL_SESSIONS);
    CHECK(session_engine_select(&a, fresh, &current) == P2P_OK && current.generation > MODEL_SESSIONS);
    CHECK(model_plan_bind(&a.model, fresh, 256, 1, &live) == P2P_OK);
    CHECK(session_engine_close(&a, sid) == P2P_NOT_FOUND);
    CHECK(session_engine_select(&a, fresh, &old) == P2P_NOT_FOUND);
    CHECK(session_engine_fail_active(&a, fresh, old) == P2P_NOT_FOUND);
    CHECK(model_plan_take(&a.model, &plan, 1) == P2P_STATE);
    CHECK(model_plan_take(&a.model, &live, 1) == P2P_OK);
    CHECK(model_plan_refill(&a.model, &plan) == P2P_STATE);
    CHECK(model_plan_take(&a.model, &live, 1) == P2P_AGAIN);
    expect(next, P2P_EV_CONNECTED, fresh, current.id);
    CHECK(!next->count);
    p2p_destroy(next);
}

int main(void)
{
    retry_transitions();
    rebind(true);
    rebind(false);
    lifecycle();
    backpressure();
    puts("PASS session engine transitions, rollback, retry and teardown");
    return 0;
}
