#include "../internal/session_engine.h"
#include "../internal/engine.h"
#include <stddef.h>

static void detach(void *arg)
{
    session_engine *a = arg;
    /* Rebinding the same storage must not revive old handles or plans. */
    a->model = (session_model){ .last_sid = a->model.last_sid,
                               .last_path = a->model.last_path,
                               .last_generation = a->model.last_generation };
    a->engine = NULL;
}

p2p_rc session_engine_bind(session_engine *a, p2p_t *ctx)
{
    if (!a || !ctx) return P2P_INVALID;
    if (a->engine || ctx->state != P2P_RUNNING || ctx->teardown || ctx->teardown_arg)
        return P2P_STATE;
    ctx->teardown = detach;
    ctx->teardown_arg = a;
    a->engine = ctx;
    return P2P_OK;
}

static p2p_rc begin(session_engine *a, session_model *next)
{
    if (!a) return P2P_INVALID;
    if (!a->engine || a->engine->state != P2P_RUNNING || a->engine->teardown_arg != a)
        return P2P_STATE;
    *next = a->model;
    return P2P_OK;
}

/* Publication only copies into the owner FIFO; it never invokes callbacks. */
static p2p_rc commit(session_engine *a, const session_model *next, uint32_t type,
                     p2p_sid sid, p2p_path_id path)
{
    if (type) {
        p2p_event_v1 e = { .type = type, .session = sid, .path = path, .status = P2P_OK };
        p2p_rc rc = p2p_engine_publish(a->engine, &e, NULL);
        if (rc != P2P_OK) return rc;
    }
    a->model = *next;
    return P2P_OK;
}

p2p_rc session_engine_direct(session_engine *a, active_data_plan *plan,
                             model_path *alternate, uint16_t max_payload,
                             uint16_t max_attempts)
{
    session_model next;
    active_data_plan bound;
    model_path path, spare;
    p2p_sid sid;
    uint32_t type;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    if (!plan || !alternate || !max_payload || !max_attempts) return P2P_INVALID;
    sid = plan->sid;
    if (!sid) {
        rc = model_open(&next, P2P_DIRECT_ONLY, &sid);
        if (rc == P2P_OK) rc = model_authorize(&next, sid, true, true);
        if (rc == P2P_OK) rc = model_add(&next, sid, P2P_DIRECT, &path);
        if (rc == P2P_OK) rc = model_add(&next, sid, P2P_DIRECT, &spare);
        if (rc != P2P_OK) return rc;
    } else {
        /* Even a remote-only change must invalidate every old plan. */
        if (plan->owner != &a->model) return P2P_STATE;
        path = *alternate;
        spare = plan->path;
    }
    rc = model_select(&next, sid, &path, &type);
    if (rc != P2P_OK) return rc;
    if (!type) return P2P_STATE;
    rc = model_plan_bind(&next, sid, max_payload, max_attempts, &bound);
    if (rc == P2P_OK) rc = commit(a, &next, type, sid, path.id);
    if (rc != P2P_OK) return rc;
    bound.owner = &a->model;
    *plan = bound;
    *alternate = spare;
    return P2P_OK;
}

p2p_rc session_engine_open(session_engine *a, uint32_t mode, p2p_sid *out)
{
    session_model next;
    p2p_sid sid;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    if (!out) return P2P_INVALID;
    rc = model_open(&next, mode, &sid);
    if (rc == P2P_OK) {
        a->model = next;
        *out = sid;
    }
    return rc;
}

p2p_rc session_engine_authorize(session_engine *a, p2p_sid sid, bool allowed, bool verified)
{
    session_model next;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    rc = model_authorize(&next, sid, allowed, verified);
    if (rc == P2P_OK) a->model = next;
    return rc;
}

p2p_rc session_engine_add(session_engine *a, p2p_sid sid, uint32_t kind, model_path *out)
{
    session_model next;
    model_path p;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    if (!out) return P2P_INVALID;
    rc = model_add(&next, sid, kind, &p);
    if (rc == P2P_OK) {
        a->model = next;
        *out = p;
    }
    return rc;
}

p2p_rc session_engine_select(session_engine *a, p2p_sid sid, model_path *inout)
{
    session_model next;
    model_path p;
    uint32_t type;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    if (!inout) return P2P_INVALID;
    p = *inout;
    rc = model_select(&next, sid, &p, &type);
    if (rc == P2P_OK) rc = commit(a, &next, type, sid, p.id);
    if (rc == P2P_OK) *inout = p;
    return rc;
}

p2p_rc session_engine_remove(session_engine *a, p2p_sid sid, model_path p)
{
    session_model next;
    uint32_t type;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    rc = model_remove(&next, sid, p, &type);
    return rc == P2P_OK ? commit(a, &next, type, sid, p.id) : rc;
}

p2p_rc session_engine_fail_active(session_engine *a, p2p_sid sid, model_path p)
{
    session_model next;
    uint32_t type;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    rc = model_fail_active(&next, sid, p, &type);
    return rc == P2P_OK ? commit(a, &next, type, sid, p.id) : rc;
}

p2p_rc session_engine_close(session_engine *a, p2p_sid sid)
{
    session_model next;
    model_session s;
    uint32_t type;
    p2p_rc rc = begin(a, &next);
    if (rc != P2P_OK) return rc;
    rc = model_snapshot(&next, sid, &s);
    if (rc != P2P_OK) return rc;
    rc = model_close(&next, sid, &type);
    return rc == P2P_OK ? commit(a, &next, type, sid, s.active.id) : rc;
}
