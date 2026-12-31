#include "../internal/session_model.h"

static unsigned session_index(const session_model *m, p2p_sid sid)
{
    unsigned i;
    for (i = 0; i < MODEL_SESSIONS; ++i)
        if (m->sessions[i].sid == sid) break;
    return i;
}

static unsigned path_index(const session_model *m, p2p_sid sid, model_path p)
{
    unsigned i;
    for (i = 0; i < MODEL_PATHS; ++i)
        if (m->paths[i].owner == sid && m->paths[i].handle.id == p.id &&
            m->paths[i].handle.generation == p.generation) break;
    return i;
}

p2p_rc model_open(session_model *m, uint32_t mode, p2p_sid *out)
{
    unsigned i;
    if (!m || !out || (mode != P2P_DIRECT_ONLY && mode != P2P_AUTO &&
                       mode != P2P_RELAY_ONLY)) return P2P_INVALID;
    i = session_index(m, 0);
    if (i == MODEL_SESSIONS || m->last_sid == UINT64_MAX) return P2P_LIMIT;
    m->sessions[i] = (model_session){ ++m->last_sid, mode, P2P_PENDING, {0, 0} };
    *out = m->sessions[i].sid;
    return P2P_OK;
}

p2p_rc model_authorize(session_model *m, p2p_sid sid, bool allowed, bool verified)
{
    unsigned i;
    if (!m || !sid) return P2P_INVALID;
    i = session_index(m, sid);
    if (i == MODEL_SESSIONS) return P2P_NOT_FOUND;
    if (m->sessions[i].state != P2P_PENDING) return P2P_STATE;
    if (!allowed) return P2P_DENIED;
    if (!verified) return P2P_AUTH;
    m->sessions[i].state = P2P_CONNECTING;
    return P2P_OK;
}

p2p_rc model_snapshot(const session_model *m, p2p_sid sid, model_session *out)
{
    unsigned i;
    if (!m || !sid || !out) return P2P_INVALID;
    i = session_index(m, sid);
    if (i == MODEL_SESSIONS) return P2P_NOT_FOUND;
    *out = m->sessions[i];
    return P2P_OK;
}

p2p_rc model_add(session_model *m, p2p_sid sid, uint32_t kind, model_path *out)
{
    model_session s;
    unsigned i;
    p2p_rc rc;
    if (!out || (kind != P2P_DIRECT && kind != P2P_RELAYED)) return P2P_INVALID;
    rc = model_snapshot(m, sid, &s);
    if (rc != P2P_OK) return rc;
    if (s.state == P2P_PENDING ||
        (s.mode == P2P_DIRECT_ONLY && kind != P2P_DIRECT) ||
        (s.mode == P2P_RELAY_ONLY && kind != P2P_RELAYED)) return P2P_DENIED;
    for (i = 0; i < MODEL_PATHS; ++i)
        if (!m->paths[i].owner) break;
    if (i == MODEL_PATHS || m->last_path == UINT64_MAX) return P2P_LIMIT;
    m->paths[i].owner = sid;
    m->paths[i].kind = kind;
    m->paths[i].handle = (model_path){ ++m->last_path, 0 };
    *out = m->paths[i].handle;
    return P2P_OK;
}

static void clear_plan(session_model *m, unsigned i)
{
    m->plans[i].payload = 0;
    m->plans[i].budget = 0;
    m->plans[i].remaining = 0;
}

p2p_rc model_select(session_model *m, p2p_sid sid, model_path *p, uint32_t *event)
{
    unsigned i, j;
    model_session *s;
    if (!event) return P2P_INVALID;
    *event = 0;
    if (!m || !sid || !p || !p->id) return P2P_INVALID;
    i = session_index(m, sid);
    j = path_index(m, sid, *p);
    if (i == MODEL_SESSIONS || j == MODEL_PATHS) return P2P_NOT_FOUND;
    s = &m->sessions[i];
    if (s->active.id == p->id) return P2P_OK;
    if (m->last_generation == UINT64_MAX) return P2P_LIMIT;
    *event = s->state == P2P_CONNECTING ? P2P_EV_CONNECTED : P2P_EV_PATH_CHANGED;
    m->paths[j].handle.generation = ++m->last_generation;
    *p = s->active = m->paths[j].handle;
    clear_plan(m, i);
    s->state = P2P_CONNECTED;
    return P2P_OK;
}

static void release_path(session_model *m, unsigned j)
{
    m->paths[j].owner = 0;
    m->paths[j].kind = 0;
    m->paths[j].handle = (model_path){0, 0};
}

p2p_rc model_remove(session_model *m, p2p_sid sid, model_path p, uint32_t *event)
{
    unsigned i, j;
    model_session *s;
    if (!event) return P2P_INVALID;
    *event = 0;
    if (!m || !sid || !p.id) return P2P_INVALID;
    i = session_index(m, sid);
    j = path_index(m, sid, p);
    if (i == MODEL_SESSIONS || j == MODEL_PATHS) return P2P_NOT_FOUND;
    s = &m->sessions[i];
    release_path(m, j);
    if (s->active.id == p.id) {
        s->active = (model_path){0, 0};
        clear_plan(m, i);
        s->state = P2P_RECOVERING;
        *event = P2P_EV_RECOVERING;
    }
    return P2P_OK;
}

p2p_rc model_fail_active(session_model *m, p2p_sid sid, model_path p, uint32_t *event)
{
    model_session s;
    p2p_rc rc;
    if (!event) return P2P_INVALID;
    *event = 0;
    if (!p.id || !p.generation) return P2P_INVALID;
    rc = model_snapshot(m, sid, &s);
    if (rc != P2P_OK) return rc;
    if (s.active.id != p.id || s.active.generation != p.generation)
        return P2P_NOT_FOUND;
    return model_remove(m, sid, p, event);
}

p2p_rc model_close(session_model *m, p2p_sid sid, uint32_t *event)
{
    unsigned i, j;
    if (!event) return P2P_INVALID;
    *event = 0;
    if (!m || !sid) return P2P_INVALID;
    i = session_index(m, sid);
    if (i == MODEL_SESSIONS) return P2P_NOT_FOUND;
    for (j = 0; j < MODEL_PATHS; ++j)
        if (m->paths[j].owner == sid) release_path(m, j);
    clear_plan(m, i);
    m->sessions[i] = (model_session){0};
    *event = P2P_EV_CLOSED;
    return P2P_OK;
}

p2p_rc model_plan_bind(session_model *m, p2p_sid sid, uint32_t max_payload,
                       uint32_t budget, active_data_plan *out)
{
    unsigned i;
    if (!m || !sid || !out || !max_payload || max_payload > UINT16_MAX ||
        !budget || budget > UINT16_MAX) return P2P_INVALID;
    i = session_index(m, sid);
    if (i == MODEL_SESSIONS) return P2P_NOT_FOUND;
    if (m->sessions[i].state != P2P_CONNECTED) return P2P_NO_PATH;
    if (m->plans[i].budget) {
        if (m->plans[i].budget != budget || m->plans[i].payload != max_payload)
            return P2P_STATE;
    } else {
        m->plans[i].payload = max_payload;
        m->plans[i].budget = budget;
        m->plans[i].remaining = budget;
    }
    *out = (active_data_plan){m, i, sid, m->sessions[i].active, max_payload, budget};
    return P2P_OK;
}

p2p_rc model_plan_check(const session_model *m, const active_data_plan *p)
{
    const model_session *s;
    unsigned i;
    if (!m || !p || p->slot >= MODEL_SESSIONS) return P2P_INVALID;
    i = p->slot;
    s = &m->sessions[i];
    if (p->owner != m || !p->budget || p->sid != s->sid || s->state != P2P_CONNECTED ||
        p->path.id != s->active.id || p->path.generation != s->active.generation ||
        p->max_payload != m->plans[i].payload || p->budget != m->plans[i].budget)
        return P2P_STATE;
    return P2P_OK;
}

p2p_rc model_plan_take(session_model *m, const active_data_plan *p, uint32_t bytes)
{
    p2p_rc rc = model_plan_check(m, p);
    if (rc != P2P_OK) return rc;
    if (bytes > p->max_payload) return P2P_TOO_LARGE;
    if (!m->plans[p->slot].remaining) return P2P_AGAIN;
    --m->plans[p->slot].remaining;
    return P2P_OK;
}

p2p_rc model_plan_refill(session_model *m, const active_data_plan *p)
{
    p2p_rc rc = model_plan_check(m, p);
    if (rc != P2P_OK) return rc;
    m->plans[p->slot].remaining = p->budget;
    return P2P_OK;
}
