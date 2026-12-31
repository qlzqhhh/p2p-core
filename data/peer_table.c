#include "../internal/peer_table.h"
#include "../internal/engine.h"
#include <stddef.h>

data_peer *peer_find(peer_table *t, uint64_t association)
{
    unsigned i;
    if (!t) return NULL;
    for (i = 0; i < t->count; ++i)
        if (t->peers[i].association == association) return &t->peers[i];
    return NULL;
}

p2p_rc peer_route(peer_table *t, uint64_t association, uint64_t generation,
                  uint16_t local_port, uint16_t remote_port, uint16_t max_payload,
                  uint16_t max_attempts)
{
    data_peer *p, next;
    p2p_rc rc;
    if (!t || !association || !generation || !remote_port || remote_port == local_port ||
        !max_payload || !max_attempts) return P2P_INVALID;
    if (!t->session.engine || t->session.engine->state != P2P_RUNNING) return P2P_STATE;
    p = peer_find(t, association);
    if (generation <= (p ? p->generation : t->retired_epoch)) return P2P_STATE;
    if (!p && t->count >= MODEL_PEERS) return P2P_LIMIT;
    next = p ? *p : (data_peer){ .association = association,
                                .allowed = { .family = P2P_IP4, .ip = {127, 0, 0, 1} } };
    rc = session_engine_direct(&t->session, &next.plan, &next.alternate,
                               max_payload, max_attempts);
    if (rc != P2P_OK) return rc;
    next.generation = generation;
    next.allowed.port = remote_port;
    if (!p) p = &t->peers[t->count++];
    *p = next;
    return P2P_OK;
}

p2p_rc peer_remove(peer_table *t, uint64_t association)
{
    data_peer *p = peer_find(t, association);
    p2p_rc rc;
    if (!p) return P2P_NOT_FOUND;
    rc = session_engine_close(&t->session, p->plan.sid);
    if (rc != P2P_OK) return rc;
    /* Live peers still advance independently of this bounded tombstone. */
    if (p->generation > t->retired_epoch) t->retired_epoch = p->generation;
    *p = t->peers[--t->count];
    t->peers[t->count] = (data_peer){0};
    return P2P_OK;
}
