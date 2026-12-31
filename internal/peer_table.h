#ifndef P2P_PEER_TABLE_H
#define P2P_PEER_TABLE_H

#include "pal.h"
#include "session_engine.h"

typedef struct {
    uint64_t association, generation;
    pal_addr allowed;
    active_data_plan plan;
    model_path alternate;
    unsigned sent, received;
} data_peer;

/* Single owner. Zero initialize once, keep stationary and bind session to the
 * owner's Engine. Discard entries on teardown, retaining the epoch floor. */
typedef struct {
    session_engine session;
    data_peer peers[MODEL_PEERS];
    uint64_t retired_epoch;
    unsigned count;
} peer_table;

/* Borrowed until removal or teardown. Only explicit control installs routes;
 * a configured loopback port is a source filter, not authentication. */
data_peer *peer_find(peer_table *, uint64_t association);
/* A nonzero attempt budget is installed atomically with each route generation. */
p2p_rc peer_route(peer_table *, uint64_t association, uint64_t generation,
                  uint16_t local_port, uint16_t remote_port, uint16_t max_payload,
                  uint16_t max_attempts);
p2p_rc peer_remove(peer_table *, uint64_t association);

#endif
