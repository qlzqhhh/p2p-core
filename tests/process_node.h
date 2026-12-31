#ifndef TEST_PROCESS_NODE_H
#define TEST_PROCESS_NODE_H

#include "engine.h"
#include "udp_endpoint.h"
#include "process_frame.h"

enum { PROCESS_DATA = PACKET_DATA_SLOTS, PROCESS_SLOTS = PACKET_SLOTS };

typedef char process_payload_fits_event[PROCESS_PAYLOAD <= (int)ENGINE_PAYLOAD ? 1 : -1];

typedef data_peer process_peer;

typedef struct {
    uint64_t association, generation;
    uint32_t sequence;
    uint8_t kind;
} process_meta;

/* Stationary, single owner, zero initialize once. Peers borrow the node's
 * socket. Only the owner configures routes; received packets never do. */
typedef struct {
    p2p_t *ctx;
    peer_table table;
    udp_endpoint active, parked;
    unsigned rejected;
    process_meta meta[ENGINE_EVENTS]; /* Same FIFO indices as Engine DATA. */
    p2p_packet_pool_v1 pool;
    uint8_t slab[PROCESS_MAX_FRAME * PROCESS_SLOTS], used[PROCESS_SLOTS];
    uint16_t generation[PROCESS_SLOTS], slots[PROCESS_SLOTS];
} process_node;

/* Start consumes STARTED. Route publishes CONNECTED or PATH_CHANGED. Only
 * 127.0.0.1:port is permitted, and replacement requires a newer wire epoch. */
p2p_rc process_node_start(process_node *n);
/* Migration fixture only: lazily bind B, then alternate the sole read watch. */
void process_node_switch_socket(process_node *n);
p2p_rc process_node_route(process_node *n, uint64_t association, uint64_t generation,
                          uint16_t port);
/* Removal publishes CLOSED before compacting peers; reacquire borrowed peer
 * pointers after success. A full FIFO leaves the route intact. */
p2p_rc process_node_remove(process_node *n, uint64_t association);
process_peer *process_node_peer(process_node *n, uint64_t association);
p2p_rc process_node_send(process_node *n, uint64_t association, uint8_t kind,
                         uint32_t sequence, const void *payload, uint32_t bytes);
/* As next_event_v1, additionally returning metadata for DATA only. */
p2p_rc process_node_next(process_node *n, p2p_event_v1 *event, process_meta *meta,
                         void *payload, uint32_t *bytes);
/* Stop leaves the FIFO readable through STOPPED. Finish also handles early exit. */
void process_node_stop(process_node *n);
void process_node_finish(process_node *n);
#endif
