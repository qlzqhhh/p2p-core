#include "process_node.h"
#include "loopback_fixture.h"

process_peer *process_node_peer(process_node *n, uint64_t association)
{
    return peer_find(&n->table, association);
}

p2p_rc process_node_route(process_node *n, uint64_t association, uint64_t generation,
                          uint16_t port)
{
    return peer_route(&n->table, association, generation, n->active.addr.port, port,
                      PROCESS_PAYLOAD, UINT16_MAX);
}

p2p_rc process_node_remove(process_node *n, uint64_t association)
{
    return peer_remove(&n->table, association);
}

static p2p_rc encode(uint8_t *buf, uint16_t size, const data_peer *p, const void *arg)
{
    process_frame frame = *(const process_frame *)arg;
    frame.generation = p->generation;
    return process_write(buf, &frame) == size ? P2P_OK : P2P_INVALID;
}

p2p_rc process_node_send(process_node *n, uint64_t association, uint8_t kind,
                         uint32_t sequence, const void *payload, uint32_t bytes)
{
    process_frame frame = {association, 0, sequence, kind, payload, bytes};
    if ((!payload && bytes) || (kind != PROCESS_REQUEST && kind != PROCESS_RESPONSE))
        return P2P_INVALID;
    return udp_send_planned(&n->active, &n->table, &n->pool, association, bytes,
                            PROCESS_HEADER, encode, &frame);
}

static bool decode(const uint8_t *buf, uint32_t bytes, udp_view *view, void *arg)
{
    process_frame f;
    if (!process_decode(buf, bytes, &f)) return false;
    *view = (udp_view){f.association, f.generation, PROCESS_HEADER, (uint32_t)f.length};
    *(process_meta *)arg = (process_meta){f.association, f.generation, f.sequence, f.kind};
    return true;
}

static p2p_rc ready(p2p_t *ctx, const pal_event *io)
{
    process_node *n = ctx->adapter;
    process_meta meta;
    unsigned before = ctx->count;
    p2p_rc rc = udp_receive(&n->active, &n->table, &n->pool, io, PROCESS_MAX_FRAME,
                            decode, &meta);
    if (rc == P2P_PROTOCOL) {
        ++n->rejected;
        return P2P_OK;
    }
    if (ctx->count != before) n->meta[(ctx->head + before) % ENGINE_EVENTS] = meta;
    return rc;
}

p2p_rc process_node_next(process_node *n, p2p_event_v1 *event, process_meta *meta,
                         void *payload, uint32_t *bytes)
{
    unsigned head = n->ctx->head;
    p2p_rc rc = p2p_next_event_v1(n->ctx, event, payload, bytes);
    if (rc == P2P_OK && meta && event->type == P2P_EV_DATA) *meta = n->meta[head];
    return rc;
}

void process_node_switch_socket(process_node *n)
{
    if (n->parked.socket == PAL_INVALID_SOCKET)
        LOOP_CHECK(udp_bind_loopback(&n->parked, 0) == P2P_OK);
    LOOP_CHECK(udp_activate(n->ctx, &n->active, &n->parked) == P2P_OK);
}

p2p_rc process_node_start(process_node *n)
{
    const p2p_packet_pool_config_v1 config = {PROCESS_MAX_FRAME, PROCESS_DATA, PACKET_CONTROL_SLOTS, 0, 0};
    p2p_event_v1 e;
    uint32_t bytes = 0;
    p2p_rc rc;
    if (n->ctx) return P2P_STATE;
    n->active.socket = n->parked.socket = PAL_INVALID_SOCKET;
    n->table.count = n->rejected = 0;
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
    rc = session_engine_bind(&n->table.session, n->ctx);
    if (rc != P2P_OK) goto fail;
    rc = udp_bind_loopback(&n->parked, 0);
    if (rc != P2P_OK) goto fail;
    rc = udp_activate(n->ctx, &n->active, &n->parked);
    if (rc != P2P_OK) goto fail;
    n->ctx->adapter = n;
    n->ctx->ready = ready;
    return P2P_OK;
fail:
    process_node_finish(n);
    return rc;
}

static void close_sockets(process_node *n)
{
    LOOP_CHECK(udp_close(&n->active) == P2P_OK);
    LOOP_CHECK(udp_close(&n->parked) == P2P_OK);
}

void process_node_stop(process_node *n)
{
    if (!n->ctx || n->ctx->state == P2P_STOPPED) return;
    LOOP_CHECK(p2p_stop(n->ctx) == P2P_OK && p2p_poll(n->ctx, 0) == P2P_OK);
    LOOP_CHECK(!n->ctx->waitset && !n->table.session.engine);
    close_sockets(n);
}

void process_node_finish(process_node *n)
{
    if (!n->ctx) return;
    p2p_destroy(n->ctx);
    n->ctx = NULL;
    close_sockets(n);
    n->table.count = 0;
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_DATA].count == PROCESS_DATA);
    LOOP_CHECK(n->pool.fifo[P2P_PACKET_POOL_CONTROL].count == PACKET_CONTROL_SLOTS);
}
