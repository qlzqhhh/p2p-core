#include "process_node.h"
#include "loopback_fixture.h"
#include <string.h>

static const pal_addr localhost = { .family = P2P_IP4, .ip = {127, 0, 0, 1} };

process_peer *process_node_peer(process_node *n, uint64_t association)
{
    unsigned i;
    for (i = 0; i < n->count; ++i)
        if (n->peers[i].binding.association == association) return &n->peers[i];
    return NULL;
}

p2p_rc process_node_route(process_node *n, uint64_t association, uint64_t generation,
                          uint16_t port)
{
    process_peer *p = process_node_peer(n, association);
    session_engine *s = &n->session;
    model_path path, alternate;
    p2p_sid sid;
    p2p_rc rc;
    if (!association || !generation || !port || port == n->addr.port) return P2P_INVALID;
    if (!n->ctx || n->ctx->state != P2P_RUNNING) return P2P_STATE;
    if (p && generation <= p->binding.generation) return P2P_STATE;
    if (n->ctx->count >= ENGINE_EVENTS - 1) return P2P_AGAIN;
    if (s->model.last_generation == UINT64_MAX) return P2P_LIMIT;
    if (!p) {
        /* Two local handles per slot. Alternate even when only the remote
         * peer changed route, so every old TX plan becomes stale. */
        if (n->count == MODEL_SESSIONS || s->model.last_path > UINT64_MAX - 2)
            return P2P_LIMIT;
        rc = session_engine_open(s, P2P_DIRECT_ONLY, &sid);
        if (rc != P2P_OK) return rc;
        LOOP_CHECK(session_engine_authorize(s, sid, true, true) == P2P_OK);
        LOOP_CHECK(session_engine_add(s, sid, P2P_DIRECT, &path) == P2P_OK);
        LOOP_CHECK(session_engine_add(s, sid, P2P_DIRECT, &alternate) == P2P_OK);
        p = &n->peers[n->count++];
        *p = (process_peer){ .allowed = localhost };
    } else {
        sid = p->plan.sid;
        path = p->alternate;
        alternate = p->plan.path;
    }
    LOOP_CHECK(session_engine_select(s, sid, &path) == P2P_OK);
    LOOP_CHECK(model_plan_bind(&s->model, sid, PROCESS_PAYLOAD, UINT16_MAX, &p->plan) == P2P_OK);
    p->alternate = alternate;
    p->allowed.port = port;
    p->binding = (process_binding){association, generation, {sid, path.id, path.generation}};
    return P2P_OK;
}

static uint8_t *checkout(process_node *n, p2p_packet_lease_v1 *lease, uint16_t size)
{
    uint8_t *buf;
    p2p_packet_pool_result result = p2p_packet_pool_acquire(&n->pool, P2P_PACKET_POOL_DATA, lease);
    if (result == P2P_PACKET_POOL_EXHAUSTED) return NULL;
    LOOP_CHECK(result == P2P_PACKET_POOL_OK);
    LOOP_CHECK(p2p_packet_ref_put(&n->pool, &lease->ref, P2P_PACKET_READ_WRITE, size, &buf));
    return buf;
}

p2p_rc process_node_send(process_node *n, uint64_t association, uint8_t kind,
                         uint32_t sequence, const void *payload, uint32_t bytes)
{
    process_peer *p = process_node_peer(n, association);
    p2p_packet_lease_v1 lease;
    process_frame frame;
    uint8_t *buf;
    p2p_rc rc;
    if (!n->ctx || n->ctx->state != P2P_RUNNING) return P2P_STATE;
    if (!p) return P2P_NOT_FOUND;
    if ((!payload && bytes) || (kind != PROCESS_REQUEST && kind != PROCESS_RESPONSE))
        return P2P_INVALID;
    rc = model_plan_take(&n->session.model, &p->plan, bytes);
    if (rc != P2P_OK) return rc;
    buf = checkout(n, &lease, PROCESS_HEADER + bytes);
    if (!buf) return P2P_AGAIN;
    frame = (process_frame){association, p->binding.generation, sequence, kind, payload, bytes};
    LOOP_CHECK(process_encode(buf, lease.ref.length, &frame) == lease.ref.length);
    rc = pal_udp_send(NULL, n->socket, &p->allowed, buf, lease.ref.length);
    LOOP_CHECK(p2p_packet_pool_release(&n->pool, &lease) == P2P_PACKET_POOL_OK);
    if (rc == P2P_OK) ++p->sent;
    return rc;
}

static bool deliver(process_node *n, const pal_addr *src, const uint8_t *buf, uint32_t bytes)
{
    process_frame f;
    process_peer *p;
    model_session s;
    process_local active;
    p2p_event_v1 e = { .type = P2P_EV_DATA };
    unsigned tail = (n->ctx->head + n->ctx->count) % ENGINE_EVENTS;
    if (!process_decode(buf, bytes, &f)) return false;
    p = process_node_peer(n, f.association);
    if (!p || src->port != p->allowed.port || src->family != P2P_IP4 ||
        memcmp(src->ip, localhost.ip, 4)) return false;
    if (model_snapshot(&n->session.model, p->binding.local.sid, &s) != P2P_OK ||
        s.state != P2P_CONNECTED) return false;
    active = (process_local){s.sid, s.active.id, s.active.generation};
    if (!process_resolve(&f, &p->binding, &active)) return false;
    e.session = s.sid;
    e.path = s.active.id;
    e.payload_bytes = (uint32_t)f.length;
    LOOP_CHECK(p2p_engine_publish(n->ctx, &e, f.payload) == P2P_OK);
    n->meta[tail] = (process_meta){f.association, f.generation, f.sequence, f.kind};
    ++p->received;
    return true;
}

static p2p_rc ready(p2p_t *ctx, const pal_event *io)
{
    process_node *n = ctx->adapter;
    p2p_packet_lease_v1 lease;
    pal_addr src;
    uint32_t bytes;
    uint8_t *buf;
    pal_rc rc;
    if (io->token != n->addr.port || io->events != PAL_READ) return P2P_IO;
    /* Reserve FIFO and DATA before consuming one datagram. */
    if (ctx->count >= ENGINE_EVENTS - 1) return P2P_AGAIN;
    buf = checkout(n, &lease, PROCESS_MAX_FRAME);
    if (!buf) return P2P_AGAIN;
    rc = pal_udp_recv(NULL, n->socket, &src, buf, PROCESS_MAX_FRAME, &bytes);
    if (rc == PAL_TRUNCATED || (rc == P2P_OK && !deliver(n, &src, buf, bytes))) {
        ++n->rejected;
        rc = P2P_OK;
    }
    LOOP_CHECK(p2p_packet_pool_release(&n->pool, &lease) == P2P_PACKET_POOL_OK);
    return rc == P2P_AGAIN ? P2P_OK : rc;
}

p2p_rc process_node_next(process_node *n, p2p_event_v1 *event, process_meta *meta,
                         void *payload, uint32_t *bytes)
{
    unsigned head = n->ctx->head;
    p2p_rc rc = p2p_next_event_v1(n->ctx, event, payload, bytes);
    if (rc == P2P_OK && meta && event->type == P2P_EV_DATA) *meta = n->meta[head];
    return rc;
}

p2p_rc process_node_start(process_node *n)
{
    const p2p_packet_pool_config_v1 config = {PROCESS_MAX_FRAME, PROCESS_DATA, 1, 0, 0};
    p2p_event_v1 e;
    uint32_t bytes = 0;
    p2p_rc rc;
    if (n->ctx) return P2P_STATE;
    n->socket = PAL_INVALID_SOCKET;
    n->count = n->rejected = 0;
    LOOP_CHECK(p2p_packet_pool_init_indexed(&n->pool, n->slab, &config,
               n->generation, n->used, n->slots, PROCESS_SLOTS));
    rc = p2p_create(P2P_ABI_V1, &n->ctx);
    if (rc != P2P_OK) return rc;
    LOOP_CHECK(p2p_start(n->ctx) == P2P_OK);
    rc = p2p_poll(n->ctx, 0);
    if (rc != P2P_OK) goto fail;
    LOOP_CHECK(p2p_next_event_v1(n->ctx, &e, NULL, &bytes) == P2P_OK);
    rc = e.status;
    if (rc != P2P_OK) goto fail;
    LOOP_CHECK(e.type == P2P_EV_STARTED);
    LOOP_CHECK(session_engine_bind(&n->session, n->ctx) == P2P_OK);
    rc = pal_open(NULL, P2P_IP4, P2P_UDP, &n->socket);
    if (rc != P2P_OK) goto fail;
    rc = pal_bind(NULL, n->socket, &localhost);
    if (rc != P2P_OK) goto fail;
    rc = pal_local(NULL, n->socket, &n->addr);
    if (rc != P2P_OK) goto fail;
    LOOP_CHECK(n->addr.port && n->addr.family == P2P_IP4 && !memcmp(n->addr.ip, localhost.ip, 4));
    rc = pal_watch_add(n->ctx->waitset, n->socket, PAL_READ, n->addr.port);
    if (rc != P2P_OK) goto fail;
    n->ctx->adapter = n;
    n->ctx->ready = ready;
    return P2P_OK;
fail:
    process_node_finish(n);
    return rc;
}

void process_node_stop(process_node *n)
{
    if (!n->ctx || n->ctx->state == P2P_STOPPED) return;
    LOOP_CHECK(p2p_stop(n->ctx) == P2P_OK && p2p_poll(n->ctx, 0) == P2P_OK);
    LOOP_CHECK(!n->ctx->waitset && !n->session.engine);
    LOOP_CHECK(pal_close(NULL, n->socket) == P2P_OK);
    n->socket = PAL_INVALID_SOCKET;
}

void process_node_finish(process_node *n)
{
    if (!n->ctx) return;
    p2p_destroy(n->ctx);
    n->ctx = NULL;
    if (n->socket != PAL_INVALID_SOCKET) LOOP_CHECK(pal_close(NULL, n->socket) == P2P_OK);
    n->socket = PAL_INVALID_SOCKET;
    n->count = 0;
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_DATA].count == PROCESS_DATA);
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_CONTROL].count == 1);
}
