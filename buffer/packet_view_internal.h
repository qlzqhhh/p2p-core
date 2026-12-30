#ifndef P2P_PACKET_VIEW_INTERNAL_H
#define P2P_PACKET_VIEW_INTERNAL_H

/* Internal phase-2.1 experiment; not part of the SDK ABI. */
#include <stdint.h>

typedef struct p2p_packet_view_v1 {
    uint8_t *base;
    uint16_t capacity;
    uint16_t offset;
    uint16_t length;
    uint16_t flags;
} p2p_packet_view_v1;

typedef enum p2p_packet_access {
    P2P_PACKET_READ_ONLY = 0,
    P2P_PACKET_READ_WRITE = 1
} p2p_packet_access;

int p2p_packet_view_valid(const p2p_packet_view_v1 *view);
int p2p_packet_view_data(const p2p_packet_view_v1 *view,
                         const uint8_t **data, uint16_t *length);
uint16_t p2p_packet_view_headroom(const p2p_packet_view_v1 *view);
uint16_t p2p_packet_view_tailroom(const p2p_packet_view_v1 *view);
int p2p_packet_view_push(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count, uint8_t **space);
int p2p_packet_view_pull(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count);
int p2p_packet_view_put(p2p_packet_view_v1 *view, p2p_packet_access access,
                        uint16_t count, uint8_t **space);
int p2p_packet_view_trim(p2p_packet_view_v1 *view, p2p_packet_access access,
                         uint16_t count);

#endif
