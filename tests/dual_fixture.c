#include "dual_fixture.h"
#include <string.h>

static const pal_addr localhost = { .family = P2P_IP4, .ip = {127, 0, 0, 1} };

static bool local(const pal_addr *a)
{
    return a->family == P2P_IP4 && a->port && !memcmp(a->ip, localhost.ip, 4);
}

static bool permitted(const dual_leg *l, const pal_addr *a)
{
    return local(a) && local(&l->allowed) && a->port == l->allowed.port;
}

static bool current(const dual_fixture *f, const dual_leg *l)
{
    model_session s;
    return l->token && f->session.engine == f->ctx && f->ctx->state == P2P_RUNNING &&
           model_snapshot(&f->session.model, f->sid, &s) == P2P_OK &&
           s.state == P2P_CONNECTED && s.active.id == l->path.id &&
           s.active.generation == l->path.generation;
}

static p2p_rc endpoint(dual_fixture *f, model_path path, dual_leg **out)
{
    unsigned i;
    for (i = 0; i < 2; ++i) {
        dual_leg *l = &f->leg[i];
        if (path.id != l->path.id || path.generation != l->path.generation || !current(f, l))
            continue;
        if (l->local.peer != &l->peer || !permitted(l, &l->peer.addr)) return P2P_DENIED;
        *out = l;
        return P2P_OK;
    }
    return P2P_STATE;
}

p2p_rc dual_send(dual_fixture *f, model_path path, const void *data, uint32_t bytes)
{
    dual_leg *l;
    p2p_rc rc;
    if (!data && bytes) return P2P_INVALID;
    if (bytes > LOOP_MTU) return P2P_TOO_LARGE;
    rc = endpoint(f, path, &l);
    if (rc != P2P_OK) return rc;
    return pal_udp_send(NULL, l->local.socket, &l->allowed, data, bytes);
}

p2p_rc dual_plan_bind(dual_fixture *f, uint32_t payload, uint32_t budget, active_data_plan *out)
{
    model_session s;
    dual_leg *l;
    p2p_rc rc;
    if (!out) return P2P_INVALID;
    if (payload > LOOP_MTU) return P2P_TOO_LARGE;
    if (!f->session.engine || f->ctx->state != P2P_RUNNING) return P2P_STATE;
    rc = model_snapshot(&f->session.model, f->sid, &s);
    if (rc != P2P_OK) return rc;
    if (s.state != P2P_CONNECTED) return P2P_NO_PATH;
    rc = endpoint(f, s.active, &l);
    if (rc != P2P_OK) return rc;
    return model_plan_bind(&f->session.model, f->sid, payload, budget, out);
}

p2p_rc dual_plan_send(dual_fixture *f, const active_data_plan *plan, const void *data, uint32_t bytes)
{
    dual_leg *l;
    p2p_rc rc;
    if (!plan || (!data && bytes)) return P2P_INVALID;
    if (plan->sid != f->sid) return P2P_STATE;
    rc = endpoint(f, plan->path, &l);
    if (rc != P2P_OK) return rc;
    if (bytes > LOOP_MTU) return P2P_TOO_LARGE;
    rc = model_plan_take(&f->session.model, plan, bytes);
    if (rc != P2P_OK) return rc;
    return loop_send(&l->local, P2P_PACKET_POOL_DATA, data, (uint16_t)bytes);
}

static p2p_rc ready(p2p_t *ctx, const pal_event *io)
{
    dual_fixture *f = ctx->adapter;
    pal_addr src;
    unsigned i;
    for (i = 0; i < 2; ++i) {
        dual_leg *l = &f->leg[i];
        p2p_event_v1 e = { .type = P2P_EV_DATA, .session = f->sid, .path = l->path.id };
        p2p_packet_pool_v1 *pool = &l->local.pool;
        p2p_packet_lease_v1 rx;
        p2p_packet_pool_result result;
        uint64_t expected[2] = {f->sid, l->path.generation};
        uint8_t *frame;
        uint32_t bytes;
        pal_rc rc;
        if (!l->token || io->token != l->token) continue;
        if (io->events != PAL_READ) return P2P_IO;
        /* Single owner: reserve FIFO capacity and DATA before consuming UDP.
         * Level readiness retries the same datagram against live state. */
        if (ctx->count >= ENGINE_EVENT_LIMIT) return P2P_AGAIN;
        result = p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, &rx);
        if (result == P2P_PACKET_POOL_EXHAUSTED) return P2P_AGAIN;
        LOOP_CHECK(result == P2P_PACKET_POOL_OK);
        LOOP_CHECK(p2p_packet_ref_put(pool, &rx.ref, P2P_PACKET_READ_WRITE, LOOP_MTU, &frame));
        LOOP_CHECK(p2p_packet_ref_push(pool, &rx.ref, P2P_PACKET_READ_WRITE, DUAL_TAG, &frame));
        rc = pal_udp_recv(NULL, l->local.socket, &src, frame, rx.ref.length, &bytes);
        if (rc == PAL_TRUNCATED || (rc == P2P_OK &&
            (!current(f, l) || !permitted(l, &src) || bytes < DUAL_TAG ||
             memcmp(frame, expected, DUAL_TAG)))) {
            ++l->rejected;
            rc = P2P_OK;
        } else if (rc == P2P_OK) {
            e.payload_bytes = bytes - DUAL_TAG;
            rc = p2p_engine_publish(ctx, &e, frame + DUAL_TAG);
        } else if (rc == P2P_AGAIN) {
            rc = P2P_OK; /* stale readiness */
        }
        LOOP_CHECK(p2p_packet_pool_release(pool, &rx) == P2P_PACKET_POOL_OK);
        return rc;
    }
    return P2P_OK; /* Snapshot predates unregistration or re-selection. */
}

void dual_start(dual_fixture *f)
{
    unsigned i;
    /* Preserve S1 counters and readiness epochs across a fixture restart. */
    LOOP_CHECK(!f->ctx && !f->session.engine);
    f->now_ms = f->deadline_ms = 0;
    memset(f->leg, 0, sizeof f->leg);
    LOOP_CHECK(p2p_create(P2P_ABI_V1, &f->ctx) == P2P_OK);
    LOOP_CHECK(p2p_start(f->ctx) == P2P_OK && p2p_poll(f->ctx, 0) == P2P_OK);
    f->ctx->adapter = f;
    f->ctx->ready = ready;
    LOOP_CHECK(session_engine_bind(&f->session, f->ctx) == P2P_OK);
    LOOP_CHECK(session_engine_open(&f->session, P2P_AUTO, &f->sid) == P2P_OK);
    LOOP_CHECK(session_engine_authorize(&f->session, f->sid, true, true) == P2P_OK);
    for (i = 0; i < 2; ++i) {
        dual_leg *l = &f->leg[i];
        loop_node *n = &l->local;
        const p2p_packet_pool_config_v1 config = {LOOP_STRIDE, LOOP_DATA, PACKET_CONTROL_SLOTS, 16, 16};
        n->ctx = f->ctx;
        n->peer = &l->peer;
        LOOP_CHECK(p2p_packet_pool_init_indexed(&n->pool, n->slab, &config,
                   n->generation, n->used, n->slots, LOOP_SLOTS));
        LOOP_CHECK(pal_open(NULL, P2P_IP4, P2P_UDP, &n->socket) == P2P_OK);
        LOOP_CHECK(pal_bind(NULL, n->socket, &localhost) == P2P_OK);
        LOOP_CHECK(pal_local(NULL, n->socket, &n->addr) == P2P_OK && local(&n->addr));
        loop_start(&l->peer, n);
        l->allowed = l->peer.addr;
        LOOP_CHECK(session_engine_add(&f->session, f->sid, i ? P2P_RELAYED : P2P_DIRECT,
                                      &l->path) == P2P_OK);
        l->token = ++f->last_token;
        LOOP_CHECK(pal_watch_add(f->ctx->waitset, n->socket, PAL_READ, l->token) == P2P_OK);
    }
    loop_expect(&f->leg[0].local, P2P_EV_STARTED, NULL, 0);
}

p2p_rc dual_select(dual_fixture *f, unsigned i)
{
    dual_leg *l;
    p2p_rc rc;
    if (i >= 2) return P2P_INVALID;
    l = &f->leg[i];
    if (!l->token || !f->session.engine || f->ctx->state != P2P_RUNNING) return P2P_STATE;
    if (f->deadline_ms && f->now_ms >= f->deadline_ms) return P2P_STATE;
    if (current(f, l)) return P2P_OK;
    if (f->last_token == UINT64_MAX) return P2P_LIMIT;
    /* Never drain on selection: a delayed old datagram can arrive even later.
     * The fixture's selection generation disambiguates A -> B -> A at RX. */
    rc = session_engine_select(&f->session, f->sid, &l->path);
    if (rc != P2P_OK) return rc;
    f->deadline_ms = 0;
    l->token = ++f->last_token;
    LOOP_CHECK(pal_watch_mod(f->ctx->waitset, l->local.socket, PAL_READ, l->token) == P2P_OK);
    return P2P_OK;
}

void dual_unwatch(dual_fixture *f, unsigned i)
{
    dual_leg *l;
    LOOP_CHECK(i < 2);
    l = &f->leg[i];
    if (!l->token) return;
    if (f->ctx->waitset)
        LOOP_CHECK(pal_watch_del(f->ctx->waitset, l->local.socket) == P2P_OK);
    l->token = 0;
}

p2p_rc dual_fail(dual_fixture *f, model_path failed)
{
    unsigned i;
    p2p_rc rc;
    if (f->now_ms > UINT64_MAX - DUAL_RECOVERY_MS) return P2P_LIMIT;
    rc = session_engine_fail_active(&f->session, f->sid, failed);
    if (rc != P2P_OK) return rc;
    /* No watch or deadline changes until RECOVERING is in the FIFO. */
    for (i = 0; i < 2; ++i)
        if (f->leg[i].path.id == failed.id) dual_unwatch(f, i);
    f->deadline_ms = f->now_ms + DUAL_RECOVERY_MS;
    return P2P_OK;
}

p2p_rc dual_advance(dual_fixture *f, uint64_t now_ms)
{
    p2p_rc rc;
    if (!f->session.engine || f->ctx->state != P2P_RUNNING) return P2P_STATE;
    if (now_ms < f->now_ms) return P2P_INVALID;
    f->now_ms = now_ms;
    if (!f->deadline_ms || now_ms < f->deadline_ms) return P2P_OK;
    rc = session_engine_close(&f->session, f->sid);
    if (rc != P2P_OK) return rc;
    f->deadline_ms = 0;
    dual_unwatch(f, 0);
    dual_unwatch(f, 1);
    return P2P_OK;
}

void dual_finish(dual_fixture *f)
{
    unsigned i;
    if (!f->ctx) return;
    for (i = 0; i < 2; ++i) {
        dual_leg *l = &f->leg[i];
        dual_unwatch(f, i);
        LOOP_CHECK(pal_close(NULL, l->local.socket) == P2P_OK);
        l->local.socket = PAL_INVALID_SOCKET;
        l->local.ctx = NULL;
        loop_check_free(&l->local);
        loop_stop(&l->peer);
        p2p_destroy(l->peer.ctx);
        l->peer.ctx = NULL;
    }
    f->ctx->ready = NULL;
    f->ctx->adapter = NULL;
    p2p_destroy(f->ctx);
    f->ctx = NULL;
    f->deadline_ms = 0;
    LOOP_CHECK(!f->session.engine);
}
