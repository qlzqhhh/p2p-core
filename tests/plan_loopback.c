#include "plan_fixture.h"

static void receive(loop_node *n, const char *data, uint16_t bytes)
{
    LOOP_CHECK(p2p_poll(n->ctx, 1000) == P2P_OK);
    loop_expect(n, P2P_EV_DATA, data, bytes);
    loop_check_free(n);
}

int main(void)
{
    loop_node a, b = {0};
    plan_fixture tx, rx;
    model_path standby;
    active_data_plan old;
    p2p_packet_lease_v1 held[LOOP_DATA];
    uint32_t ev;
    unsigned i;
    loop_start(&a, &b);
    loop_start(&b, &a);
    plan_start(&tx, &a, 4, 1);
    plan_start(&rx, &b, 4, 1);
    old = tx.plan;
    LOOP_CHECK(plan_send(&rx, &old, "bad", 3) == P2P_STATE);
    LOOP_CHECK(plan_send(&tx, &old, "large", 5) == P2P_TOO_LARGE);
    LOOP_CHECK(plan_send(&tx, &old, "data", 4) == P2P_OK);
    receive(&b, "data", 4);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "bad", 3) == P2P_AGAIN);
    LOOP_CHECK(model_plan_refill(&tx.model, &old) == P2P_OK);
    LOOP_CHECK(plan_send(&tx, &old, "ok", 2) == P2P_OK);
    receive(&b, "ok", 2);
    LOOP_CHECK(plan_send(&rx, &rx.plan, "pong", 4) == P2P_OK);
    receive(&a, "pong", 4);
    puts("PASS two owners: exact limit, oversize, shared budget, refill and return path");

    LOOP_CHECK(model_add(&tx.model, tx.sid, P2P_RELAYED, &standby) == P2P_OK);
    LOOP_CHECK(model_select(&tx.model, tx.sid, &standby, &ev) == P2P_OK &&
               ev == P2P_EV_PATH_CHANGED);
    LOOP_CHECK(model_plan_bind(&tx.model, tx.sid, 2, 2, &tx.plan) == P2P_OK);
    LOOP_CHECK(tx.plan.sid == old.sid && tx.plan.path.id == standby.id &&
               tx.plan.path.generation == standby.generation &&
               tx.plan.path.generation != old.path.generation);
    LOOP_CHECK(plan_send(&tx, &old, "x", 1) == P2P_STATE);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "bad", 3) == P2P_TOO_LARGE);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_acquire(&a.pool, P2P_PACKET_POOL_DATA,
                                          &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "x", 1) == P2P_AGAIN);
    for (i = 0; i < LOOP_DATA; ++i)
        LOOP_CHECK(p2p_packet_pool_release(&a.pool, &held[i]) == P2P_PACKET_POOL_OK);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "go", 2) == P2P_OK);
    receive(&b, "go", 2);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "x", 1) == P2P_AGAIN);
    LOOP_CHECK(model_fail_active(&tx.model, tx.sid, standby, &ev) == P2P_OK);
    LOOP_CHECK(plan_send(&tx, &tx.plan, "x", 1) == P2P_STATE);
    LOOP_CHECK(p2p_poll(b.ctx, 0) == P2P_OK && !b.ctx->count);
    LOOP_CHECK(model_close(&tx.model, tx.sid, &ev) == P2P_OK);
    LOOP_CHECK(model_close(&rx.model, rx.sid, &ev) == P2P_OK);
    loop_stop(&a);
    loop_stop(&b);
    loop_expect(&a, P2P_EV_STOPPED, NULL, 0);
    loop_expect(&b, P2P_EV_STOPPED, NULL, 0);
    p2p_destroy(a.ctx);
    p2p_destroy(b.ctx);
    puts("PASS logical switch: stable sid, new limits, stale rejection, pool pressure and recovery");
    return 0;
}
