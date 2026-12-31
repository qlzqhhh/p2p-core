#include "session_model.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static void transitions(void)
{
    session_model m = {0};
    model_session s;
    model_path relay, direct, old;
    uint32_t ev;
    p2p_sid a, b;
    CHECK(model_open(&m, 99, &a) == P2P_INVALID);
    CHECK(model_snapshot(&m, 0, &s) == P2P_INVALID);
    CHECK(model_open(&m, P2P_AUTO, &a) == P2P_OK && a);
    CHECK(model_open(&m, P2P_DIRECT_ONLY, &b) == P2P_OK && b != a);
    CHECK(model_authorize(&m, a, false, true) == P2P_DENIED);
    CHECK(model_authorize(&m, a, true, false) == P2P_AUTH);
    CHECK(model_add(&m, a, P2P_RELAYED, &relay) == P2P_DENIED);
    CHECK(model_snapshot(&m, a, &s) == P2P_OK && s.state == P2P_PENDING);
    CHECK(model_authorize(&m, a, true, true) == P2P_OK);
    CHECK(model_authorize(&m, a, true, true) == P2P_STATE);
    CHECK(model_authorize(&m, b, true, true) == P2P_OK);
    CHECK(model_add(&m, b, P2P_RELAYED, &relay) == P2P_DENIED);
    CHECK(model_add(&m, a, P2P_RELAYED, &relay) == P2P_OK);
    CHECK(model_add(&m, a, P2P_DIRECT, &direct) == P2P_OK);
    CHECK(model_select(&m, b, &relay, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_select(&m, a, &relay, &ev) == P2P_OK && ev == P2P_EV_CONNECTED);
    old = relay;
    CHECK(model_select(&m, a, &relay, &ev) == P2P_OK && !ev);
    CHECK(model_select(&m, a, &direct, &ev) == P2P_OK && ev == P2P_EV_PATH_CHANGED);
    CHECK(model_fail_active(&m, a, old, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_remove(&m, b, direct, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_snapshot(&m, a, &s) == P2P_OK && s.active.id == direct.id && s.sid == a);
    CHECK(model_select(&m, a, &relay, &ev) == P2P_OK && ev == P2P_EV_PATH_CHANGED);
    CHECK(relay.id == old.id && relay.generation != old.generation);
    CHECK(model_fail_active(&m, a, old, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_remove(&m, a, old, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_remove(&m, a, direct, &ev) == P2P_OK && !ev);
    CHECK(model_snapshot(&m, a, &s) == P2P_OK && s.active.id == relay.id && s.sid == a);
    CHECK(model_fail_active(&m, a, relay, &ev) == P2P_OK && ev == P2P_EV_RECOVERING);
    CHECK(model_snapshot(&m, a, &s) == P2P_OK && !s.active.id && s.state == P2P_RECOVERING);
    CHECK(model_add(&m, a, P2P_DIRECT, &direct) == P2P_OK);
    CHECK(model_select(&m, a, &relay, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_select(&m, a, &direct, &ev) == P2P_OK && ev == P2P_EV_PATH_CHANGED);
    CHECK(model_close(&m, a, &ev) == P2P_OK && ev == P2P_EV_CLOSED);
    CHECK(model_close(&m, a, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_snapshot(&m, b, &s) == P2P_OK && s.state == P2P_CONNECTING);
    CHECK(model_open(&m, P2P_RELAY_ONLY, &b) == P2P_OK && b != a);
    CHECK(model_authorize(&m, a, true, true) == P2P_NOT_FOUND);
    CHECK(model_authorize(&m, b, true, true) == P2P_OK);
    CHECK(model_add(&m, b, P2P_DIRECT, &direct) == P2P_DENIED);
    CHECK(model_fail_active(&m, a, direct, &ev) == P2P_NOT_FOUND && !ev);
    puts("PASS authorization, mode, ownership, switch, late failure, recovery and close");
}

static void cancel(void)
{
    session_model m = {0};
    p2p_sid pending, connecting, fresh;
    model_path old, current;
    model_session s;
    uint32_t ev;
    CHECK(model_open(&m, P2P_AUTO, &pending) == P2P_OK);
    CHECK(model_close(&m, pending, &ev) == P2P_OK && ev == P2P_EV_CLOSED);
    CHECK(model_open(&m, P2P_AUTO, &connecting) == P2P_OK);
    CHECK(model_authorize(&m, pending, true, true) == P2P_NOT_FOUND);
    CHECK(model_authorize(&m, connecting, true, true) == P2P_OK);
    CHECK(model_add(&m, connecting, P2P_DIRECT, &old) == P2P_OK);
    CHECK(model_close(&m, connecting, &ev) == P2P_OK && ev == P2P_EV_CLOSED);
    CHECK(model_open(&m, P2P_AUTO, &fresh) == P2P_OK);
    CHECK(model_authorize(&m, fresh, true, true) == P2P_OK);
    CHECK(model_add(&m, fresh, P2P_DIRECT, &current) == P2P_OK);
    CHECK(model_select(&m, connecting, &old, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_select(&m, fresh, &old, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_close(&m, connecting, &ev) == P2P_NOT_FOUND && !ev);
    CHECK(model_snapshot(&m, fresh, &s) == P2P_OK && s.state == P2P_CONNECTING);
    CHECK(model_select(&m, fresh, &current, &ev) == P2P_OK && ev == P2P_EV_CONNECTED);
    puts("PASS cancellation and late results after slot reuse");
}

static void limits(void)
{
    session_model m = {0};
    p2p_sid ids[MODEL_SESSIONS], a, b;
    model_path p, q;
    uint32_t ev;
    unsigned i;
    for (i = 0; i < MODEL_SESSIONS; ++i)
        CHECK(model_open(&m, P2P_AUTO, &ids[i]) == P2P_OK);
    CHECK(model_open(&m, P2P_AUTO, &a) == P2P_LIMIT);
    a = ids[0];
    CHECK(model_authorize(&m, a, true, true) == P2P_OK);
    for (i = 0; i < MODEL_PATHS; ++i)
        CHECK(model_add(&m, a, P2P_DIRECT, &p) == P2P_OK);
    CHECK(model_add(&m, a, P2P_DIRECT, &p) == P2P_LIMIT);
    CHECK(model_select(&m, a, &p, &ev) == P2P_OK);
    CHECK(model_close(&m, a, &ev) == P2P_OK);
    CHECK(model_open(&m, P2P_AUTO, &b) == P2P_OK && b > ids[MODEL_SESSIONS - 1]);
    CHECK(model_authorize(&m, b, true, true) == P2P_OK);
    for (i = 0; i < MODEL_PATHS; ++i)
        CHECK(model_add(&m, b, P2P_DIRECT, &q) == P2P_OK && q.id > p.id);
    CHECK(model_select(&m, b, &p, &ev) == P2P_NOT_FOUND);
    m.last_generation = UINT64_MAX;
    CHECK(model_select(&m, b, &q, &ev) == P2P_LIMIT && !ev);
    CHECK(model_remove(&m, b, q, &ev) == P2P_OK && !ev);
    m.last_path = UINT64_MAX;
    CHECK(model_add(&m, b, P2P_DIRECT, &q) == P2P_LIMIT);
    CHECK(model_close(&m, b, &ev) == P2P_OK);
    m.last_sid = UINT64_MAX;
    CHECK(model_open(&m, P2P_AUTO, &b) == P2P_LIMIT);
    puts("PASS bounded tables, reclamation, stale handles and counter exhaustion");
}

static void plans(void)
{
    session_model m = {0};
    active_data_plan p, copy;
    model_path a, b;
    p2p_sid sid;
    uint32_t ev;
    CHECK(model_open(&m, P2P_AUTO, &sid) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 1, 1, &p) == P2P_NO_PATH);
    CHECK(model_authorize(&m, sid, true, true) == P2P_OK);
    CHECK(model_add(&m, sid, P2P_DIRECT, &a) == P2P_OK);
    CHECK(model_add(&m, sid, P2P_DIRECT, &b) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 1, 1, &p) == P2P_NO_PATH);
    CHECK(model_select(&m, sid, &a, &ev) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 0, 1, &p) == P2P_INVALID);
    CHECK(model_plan_bind(&m, sid, 1, 0, &p) == P2P_INVALID);
    CHECK(model_plan_bind(&m, sid, UINT32_MAX, 1, &p) == P2P_INVALID);
    CHECK(model_plan_bind(&m, sid, 1, UINT32_MAX, &p) == P2P_INVALID);
    CHECK(model_plan_bind(&m, sid, 1, 1, &p) == P2P_OK);
    CHECK(model_plan_take(&m, &p, UINT32_MAX) == P2P_TOO_LARGE);
    CHECK(model_plan_take(&m, &p, 0) == P2P_OK);
    CHECK(model_select(&m, sid, &a, &ev) == P2P_OK && !ev);
    CHECK(model_plan_bind(&m, sid, 1, 2, &copy) == P2P_STATE);
    CHECK(model_plan_bind(&m, sid, 1, 1, &copy) == P2P_OK);
    CHECK(model_plan_take(&m, &copy, 1) == P2P_AGAIN);
    ++copy.max_payload;
    CHECK(model_plan_refill(&m, &copy) == P2P_STATE);
    CHECK(model_select(&m, sid, &b, &ev) == P2P_OK);
    CHECK(model_select(&m, sid, &a, &ev) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 1, 1, &copy) == P2P_OK);
    CHECK(model_plan_refill(&m, &p) == P2P_STATE);
    CHECK(model_plan_take(&m, &p, 1) == P2P_STATE);
    CHECK(model_remove(&m, sid, b, &ev) == P2P_OK);
    CHECK(model_plan_take(&m, &copy, 1) == P2P_OK);
    CHECK(model_remove(&m, sid, a, &ev) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 1, 1, &p) == P2P_NO_PATH);
    CHECK(model_plan_refill(&m, &copy) == P2P_STATE);
    CHECK(model_add(&m, sid, P2P_DIRECT, &a) == P2P_OK);
    CHECK(model_select(&m, sid, &a, &ev) == P2P_OK);
    CHECK(model_plan_bind(&m, sid, 1, 1, &p) == P2P_OK);
    CHECK(model_close(&m, sid, &ev) == P2P_OK);
    CHECK(!m.plans[p.slot].remaining && !m.plans[p.slot].payload && !m.plans[p.slot].budget);
    CHECK(model_open(&m, P2P_AUTO, &sid) == P2P_OK);
    CHECK(model_plan_take(&m, &p, 1) == P2P_STATE);
    puts("PASS active plan: limits, shared credits, switch-back, removal and slot reuse");
}

int main(void)
{
    cancel();
    plans();
    transitions();
    limits();
    return 0;
}
