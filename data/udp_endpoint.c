#include "../internal/udp_endpoint.h"
#include "../internal/engine.h"
#include <string.h>

static const pal_addr localhost = { .family = P2P_IP4, .ip = {127, 0, 0, 1} };

static bool loopback(const pal_addr *addr)
{
    return addr->port && addr->family == P2P_IP4 && !memcmp(addr->ip, localhost.ip, 4);
}

p2p_rc udp_bind_loopback(udp_endpoint *ep, uint16_t port)
{
    pal_addr addr = localhost;
    pal_socket s;
    p2p_rc rc;
    if (!ep) return P2P_INVALID;
    if (ep->socket != PAL_INVALID_SOCKET) return P2P_STATE;
    addr.port = port;
    rc = pal_open(NULL, P2P_IP4, P2P_UDP, &s);
    if (rc != P2P_OK) return rc;
    rc = pal_bind(NULL, s, &addr);
    if (rc == P2P_OK) rc = pal_local(NULL, s, &addr);
    if (rc == P2P_OK && !loopback(&addr)) rc = P2P_IO;
    if (rc != P2P_OK) {
        pal_close(NULL, s);
        return rc;
    }
    *ep = (udp_endpoint){ .socket = s, .addr = addr };
    return P2P_OK;
}

p2p_rc udp_activate(p2p_t *ctx, udp_endpoint *active, udp_endpoint *next)
{
    udp_endpoint old;
    p2p_rc rc;
    if (!ctx || !active || !next || !loopback(&next->addr)) return P2P_INVALID;
    if (next->owner || (active->owner && active->owner != ctx) ||
        ctx->state != P2P_RUNNING || !ctx->waitset) return P2P_STATE;
    /* Reserve first: a full waitset must not strand the current route. */
    rc = pal_watch_add(ctx->waitset, next->socket, PAL_READ, next->addr.port);
    if (rc != P2P_OK) return rc;
    old = *active;
    if (old.socket != PAL_INVALID_SOCKET) {
        rc = pal_watch_del(ctx->waitset, old.socket);
        if (rc != P2P_OK) {
            pal_watch_del(ctx->waitset, next->socket);
            return rc;
        }
    }
    *active = *next;
    active->owner = ctx;
    *next = old;
    next->owner = NULL;
    return P2P_OK;
}

p2p_rc udp_close(udp_endpoint *ep)
{
    pal_socket s;
    if (!ep) return P2P_INVALID;
    s = ep->socket;
    *ep = (udp_endpoint){ .socket = PAL_INVALID_SOCKET };
    return s == PAL_INVALID_SOCKET ? P2P_OK : pal_close(NULL, s);
}

static p2p_rc udp_return(p2p_packet_lease_v1 *lease, p2p_rc result)
{
    return p2p_packet_pool_release(lease->owner, lease) == P2P_PACKET_POOL_OK ? result : P2P_STATE;
}

static p2p_rc udp_checkout(p2p_packet_pool_v1 *pool, uint16_t size, p2p_packet_lease_v1 *lease,
                           uint8_t **buf)
{
    p2p_packet_pool_result result = p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, lease);
    if (result == P2P_PACKET_POOL_EXHAUSTED) return P2P_AGAIN;
    if (result != P2P_PACKET_POOL_OK) return P2P_INVALID;
    if (!p2p_packet_ref_put(pool, &lease->ref, P2P_PACKET_READ_WRITE, size, buf))
        return udp_return(lease, P2P_TOO_LARGE);
    return P2P_OK;
}

static bool running(const udp_endpoint *ep, const peer_table *table)
{
    const p2p_t *ctx = table->session.engine;
    return ctx && ep->owner == ctx && ctx->state == P2P_RUNNING &&
           ep->socket != PAL_INVALID_SOCKET;
}

p2p_rc udp_send_planned(const udp_endpoint *ep, peer_table *table, p2p_packet_pool_v1 *pool,
                        uint64_t association, uint32_t bytes, uint16_t overhead,
                        udp_writer write, const void *arg)
{
    data_peer *p;
    p2p_packet_lease_v1 lease;
    uint8_t *buf;
    p2p_rc rc;
    if (!ep || !table || !pool || !write) return P2P_INVALID;
    if (!running(ep, table)) return P2P_STATE;
    p = peer_find(table, association);
    if (!p) return P2P_NOT_FOUND;
    if (!loopback(&p->allowed) || p->allowed.port == ep->addr.port) return P2P_INVALID;
    if (bytes > (uint32_t)UINT16_MAX - overhead) return P2P_TOO_LARGE;
    rc = model_plan_take(&table->session.model, &p->plan, bytes);
    if (rc != P2P_OK) return rc;
    rc = udp_checkout(pool, (uint16_t)(overhead + bytes), &lease, &buf);
    if (rc != P2P_OK) return rc;
    rc = write(buf, lease.ref.length, p, arg);
    if (rc == P2P_OK) rc = pal_udp_send(NULL, ep->socket, &p->allowed, buf, lease.ref.length);
    if (rc == P2P_OK) ++p->sent;
    return udp_return(&lease, rc);
}

static p2p_rc dispatch(peer_table *table, const pal_addr *src, const uint8_t *buf,
                       uint32_t bytes, udp_decoder decode, void *arg)
{
    udp_view view = {0};
    data_peer *p;
    p2p_event_v1 event = { .type = P2P_EV_DATA };
    p2p_rc rc;
    if (!loopback(src) || !decode(buf, bytes, &view, arg) ||
        view.offset > bytes || view.length > bytes - view.offset) return P2P_PROTOCOL;
    p = peer_find(table, view.association);
    if (!p || !loopback(&p->allowed) || src->port != p->allowed.port ||
        view.epoch != p->generation || view.length > p->plan.max_payload ||
        model_plan_check(&table->session.model, &p->plan) != P2P_OK) return P2P_PROTOCOL;
    event.session = p->plan.sid;
    event.path = p->plan.path.id;
    event.payload_bytes = view.length;
    rc = p2p_engine_publish(table->session.engine, &event, buf + view.offset);
    if (rc == P2P_OK) ++p->received;
    return rc;
}

p2p_rc udp_receive(const udp_endpoint *ep, peer_table *table, p2p_packet_pool_v1 *pool,
                   const pal_event *io, uint16_t capacity, udp_decoder decode, void *arg)
{
    p2p_packet_lease_v1 lease;
    pal_addr src;
    uint32_t bytes;
    uint8_t *buf;
    p2p_rc rc;
    if (!ep || !table || !pool || !io || !capacity || !decode) return P2P_INVALID;
    if (!running(ep, table)) return P2P_STATE;
    if (io->token != ep->addr.port || io->events != PAL_READ) return P2P_IO;
    /* Leave STOPPED its slot and the datagram in the socket under pressure. */
    if (table->session.engine->count >= ENGINE_EVENT_LIMIT) return P2P_AGAIN;
    rc = udp_checkout(pool, capacity, &lease, &buf);
    if (rc != P2P_OK) return rc;
    rc = pal_udp_recv(NULL, ep->socket, &src, buf, capacity, &bytes);
    if (rc == P2P_OK) {
        rc = src.port == ep->addr.port ? P2P_PROTOCOL :
             dispatch(table, &src, buf, bytes, decode, arg);
    } else if (rc == PAL_TRUNCATED) rc = P2P_PROTOCOL;
    else if (rc == P2P_AGAIN) rc = P2P_OK;
    return udp_return(&lease, rc);
}
