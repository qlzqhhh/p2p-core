#ifndef P2P_UDP_ENDPOINT_H
#define P2P_UDP_ENDPOINT_H

#include "peer_table.h"
#include "../buffer/packet_ref_internal.h"

/* Owner initializes socket to PAL_INVALID_SOCKET. Only the active endpoint
 * is watched. The caller chooses when to bind, switch and update routes. */
typedef struct {
    pal_socket socket;
    pal_addr addr;
    p2p_t *owner; /* Non-NULL only while watched; borrowed, never dereferenced. */
} udp_endpoint;

p2p_rc udp_bind_loopback(udp_endpoint *, uint16_t port);
/* On success next holds the previous (unwatched) socket, if any. */
p2p_rc udp_activate(p2p_t *, udp_endpoint *active, udp_endpoint *next);
/* Close only after detaching or destroying the waitset. */
p2p_rc udp_close(udp_endpoint *);

/* Decoder borrows one datagram synchronously, without reentry. Describe
 * the payload as a slice of that datagram; never retain the buffer. */
typedef struct {
    uint64_t association, epoch;
    uint32_t offset, length;
} udp_view;
typedef bool (*udp_decoder)(const uint8_t *, uint32_t, udp_view *, void *);
/* One read notification. AGAIN means backpressure before recv; PROTOCOL
 * means a consumed reject. OK publishes one DATA or observes a stale read. */
p2p_rc udp_receive(const udp_endpoint *, peer_table *, p2p_packet_pool_v1 *,
                   const pal_event *, uint16_t capacity, udp_decoder, void *);

/* Synchronous writer borrows exactly overhead + bytes writable bytes. No
 * reentry. Validate application inputs before admission; a failed attempt
 * after model_plan_take still consumes its credit. */
typedef p2p_rc (*udp_writer)(uint8_t *, uint16_t, const data_peer *, const void *);
p2p_rc udp_send_planned(const udp_endpoint *, peer_table *, p2p_packet_pool_v1 *,
                        uint64_t association, uint32_t bytes, uint16_t overhead,
                        udp_writer, const void *);

#endif
