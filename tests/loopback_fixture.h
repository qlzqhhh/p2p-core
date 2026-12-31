#ifndef TEST_LOOPBACK_FIXTURE_H
#define TEST_LOOPBACK_FIXTURE_H

/* Test executable only. One IPv4 loopback socket and one expected sender
 * per instance. Source filtering is not authentication. Keep nodes stationary. */
#include "engine.h"
#include "packet_ref_internal.h"
#include <stdio.h>
#include <stdlib.h>

#define LOOP_CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d loopback: %s\n", __FILE__, __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

enum { LOOP_DATA = PACKET_DATA_SLOTS, LOOP_SLOTS = PACKET_SLOTS, LOOP_MTU = 1200,
       LOOP_STRIDE = LOOP_MTU + 32 };

typedef char loop_payload_fits_event[LOOP_MTU <= (int)ENGINE_PAYLOAD ? 1 : -1];

typedef struct loop_node {
    p2p_t *ctx;
    pal_socket socket;
    pal_addr addr;
    const struct loop_node *peer;
    p2p_packet_pool_v1 pool;
    uint8_t slab[LOOP_STRIDE * LOOP_SLOTS], used[LOOP_SLOTS];
    uint16_t generation[LOOP_SLOTS], slots[LOOP_SLOTS];
    p2p_packet_lease_v1 pending;
    uint64_t retry;
    unsigned truncated, rejected, retries;
} loop_node;

/* Start consumes STARTED. Stop closes the borrowed socket and releases any
 * pending receive; the caller can drain events through STOPPED before destroy. */
void loop_start(loop_node *node, const loop_node *peer);
void loop_stop(loop_node *node);
p2p_rc loop_send(loop_node *node, p2p_packet_pool_class_v1 kind,
                 const void *data, uint16_t bytes);
void loop_expect(loop_node *node, uint32_t type, const void *data, uint16_t bytes);
void loop_check_free(const loop_node *node);
#endif
