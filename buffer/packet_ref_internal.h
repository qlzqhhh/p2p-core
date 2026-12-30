#ifndef P2P_PACKET_REF_INTERNAL_H
#define P2P_PACKET_REF_INTERNAL_H

/* Internal phase-2.2 experiment; not part of the SDK ABI. */
#include <stdint.h>
#include "packet_view_internal.h"

typedef struct p2p_packet_ref_v1 {
    uint32_t token; /* pool-local slot and generation */
    uint16_t offset;
    uint16_t length;
} p2p_packet_ref_v1;

typedef enum p2p_packet_pool_class_v1 {
    P2P_PACKET_POOL_DATA = 0,
    P2P_PACKET_POOL_CONTROL = 1
} p2p_packet_pool_class_v1;

typedef struct p2p_packet_pool_config_v1 {
    uint16_t stride;
    uint16_t data_count;
    uint16_t control_count;
    uint16_t headroom;
    uint16_t tailroom;
} p2p_packet_pool_config_v1;

typedef struct p2p_packet_free_fifo_v1 {
    uint16_t head; /* absolute position in free_slots */
    uint16_t count;
} p2p_packet_free_fifo_v1;

typedef struct p2p_packet_pool_v1 {
    uint8_t *base;
    uint16_t stride;
    uint16_t count;
    uint16_t headroom;
    uint16_t tailroom;
    uint16_t control_count;
    uint16_t *generation;
    uint8_t *used;
    uint16_t *free_slots; /* NULL selects first-free scan */
    p2p_packet_free_fifo_v1 fifo[2]; /* indexed by pool class */
} p2p_packet_pool_v1;

/* Internal checkout only, not an SDK ABI or queue entry. The owner is
 * required because two pools may issue identical compact tokens. */
typedef struct p2p_packet_lease_v1 {
    p2p_packet_pool_v1 *owner;
    p2p_packet_ref_v1 ref;
} p2p_packet_lease_v1;

typedef enum p2p_packet_pool_result {
    P2P_PACKET_POOL_OK = 0,
    P2P_PACKET_POOL_INVALID_ARGUMENT,
    P2P_PACKET_POOL_EXHAUSTED,
    P2P_PACKET_POOL_INVALID_RETURN,
    P2P_PACKET_POOL_ALREADY_RELEASED
} p2p_packet_pool_result;

/* Acquire into unused output. Failures leave pool and lease unchanged.
 * Return before pool reset or generation wrap; tokens are pool-local. */
p2p_packet_pool_result p2p_packet_pool_acquire(p2p_packet_pool_v1 *pool,
    p2p_packet_pool_class_v1 class_id, p2p_packet_lease_v1 *lease);
p2p_packet_pool_result p2p_packet_pool_release(p2p_packet_pool_v1 *pool,
    p2p_packet_lease_v1 *lease);

/* The caller owns all storage and bookkeeping arrays for the pool lifetime. */
int p2p_packet_pool_config_valid(const p2p_packet_pool_config_v1 *config);
int p2p_packet_pool_storage_bytes(const p2p_packet_pool_config_v1 *config,
                                  uint32_t *bytes);
int p2p_packet_pool_init_config(p2p_packet_pool_v1 *pool, uint8_t *storage,
                                const p2p_packet_pool_config_v1 *config,
                                uint16_t *generation, uint8_t *used);

/* Optional O(1) path. Supply a dedicated, non-overlapping array of at
 * least data_count + control_count uint16_t entries for the pool lifetime.
 * DATA and CONTROL use disjoint rings; do not modify live metadata. */
int p2p_packet_pool_init_indexed(p2p_packet_pool_v1 *pool, uint8_t *storage,
                                 const p2p_packet_pool_config_v1 *config,
                                 uint16_t *generation, uint8_t *used,
                                 uint16_t *free_slots, uint32_t entry_count);

/* Compatibility shorthand for a data-only fixed pool. */
int p2p_packet_pool_init(p2p_packet_pool_v1 *pool, uint8_t *storage,
                         uint16_t stride, uint16_t count,
                         uint16_t headroom, uint16_t tailroom,
                         uint16_t *generation, uint8_t *used);
int p2p_packet_ref_acquire_class(p2p_packet_pool_v1 *pool,
                                 p2p_packet_pool_class_v1 class_id,
                                 p2p_packet_ref_v1 *ref);
int p2p_packet_ref_acquire(p2p_packet_pool_v1 *pool,
                           p2p_packet_ref_v1 *ref);
int p2p_packet_ref_release(p2p_packet_pool_v1 *pool,
                           p2p_packet_ref_v1 *ref);
int p2p_packet_ref_view(const p2p_packet_pool_v1 *pool,
                        const p2p_packet_ref_v1 *ref,
                        p2p_packet_view_v1 *view);

int p2p_packet_ref_push(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count,
                        uint8_t **space);
int p2p_packet_ref_pull(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count);
int p2p_packet_ref_put(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                       p2p_packet_access access, uint16_t count,
                       uint8_t **space);
int p2p_packet_ref_trim(p2p_packet_pool_v1 *pool, p2p_packet_ref_v1 *ref,
                        p2p_packet_access access, uint16_t count);

#endif
