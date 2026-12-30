#ifndef TEST_PLAN_FIXTURE_H
#define TEST_PLAN_FIXTURE_H

#include "loopback_fixture.h"
#include "session_model.h"

/* Test-only binding. Changing logical paths never reroutes the UDP socket. */
typedef struct {
    session_model model;
    loop_node *node;
    p2p_sid sid;
    model_path direct;
    active_data_plan plan;
} plan_fixture;

static void plan_start(plan_fixture *f, loop_node *n, unsigned payload, unsigned budget)
{
    uint32_t ev;
    *f = (plan_fixture){0};
    f->node = n;
    LOOP_CHECK(payload <= LOOP_MTU);
    LOOP_CHECK(model_open(&f->model, P2P_AUTO, &f->sid) == P2P_OK);
    LOOP_CHECK(model_authorize(&f->model, f->sid, true, true) == P2P_OK);
    LOOP_CHECK(model_add(&f->model, f->sid, P2P_DIRECT, &f->direct) == P2P_OK);
    LOOP_CHECK(model_select(&f->model, f->sid, &f->direct, &ev) == P2P_OK &&
               ev == P2P_EV_CONNECTED);
    LOOP_CHECK(model_plan_bind(&f->model, f->sid, payload, budget, &f->plan) == P2P_OK);
}

static p2p_rc plan_send(plan_fixture *f, const active_data_plan *plan,
                        const void *data, uint32_t bytes)
{
    p2p_rc rc;
    if (!data && bytes) return P2P_INVALID;
    rc = model_plan_take(&f->model, plan, bytes);
    if (rc != P2P_OK) return rc;
    return loop_send(f->node, P2P_PACKET_POOL_DATA, data, (uint16_t)bytes);
}
#endif
