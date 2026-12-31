#ifndef TEST_PROCESS_CHECKS_H
#define TEST_PROCESS_CHECKS_H

#include "process_node.h"
#include "loopback_fixture.h"
#include <string.h>

static const uint64_t association = UINT64_C(0x123456789abcd);

static void control_peer(process_node *n, uint64_t id, uint32_t type)
{
    p2p_event_v1 event;
    uint32_t bytes = 0;
    LOOP_CHECK(process_node_next(n, &event, NULL, NULL, &bytes) == P2P_OK);
    LOOP_CHECK(event.type == type && event.status == P2P_OK && !bytes);
    if (type != P2P_EV_STOPPED) {
        process_peer *p = process_node_peer(n, id);
        LOOP_CHECK(p && event.session == p->plan.sid && event.path == p->plan.path.id);
    }
}

static void control(process_node *n, uint32_t type)
{
    control_peer(n, association, type);
}

static void receive_peer(process_node *n, uint64_t id, uint8_t kind, uint32_t seq,
                         const uint8_t *expected, uint32_t size)
{
    process_peer *p = process_node_peer(n, id);
    uint8_t buf[PROCESS_PAYLOAD];
    uint32_t bytes = sizeof buf;
    p2p_event_v1 e;
    process_meta meta;
    LOOP_CHECK(p2p_poll(n->ctx, 1000) == P2P_OK);
    LOOP_CHECK(process_node_next(n, &e, &meta, buf, &bytes) == P2P_OK);
    LOOP_CHECK(e.type == P2P_EV_DATA && e.status == P2P_OK);
    LOOP_CHECK(p && e.session == p->plan.sid && e.path == p->plan.path.id);
    LOOP_CHECK(meta.association == id && meta.generation == p->binding.generation);
    LOOP_CHECK(meta.sequence == seq && meta.kind == kind);
    LOOP_CHECK(bytes == size && e.payload_bytes == size && !memcmp(buf, expected, size));
    LOOP_CHECK(process_node_next(n, &e, NULL, buf, &bytes) == P2P_AGAIN);
    if (kind == PROCESS_REQUEST)
        LOOP_CHECK(process_node_send(n, id, PROCESS_RESPONSE, meta.sequence,
                                     buf, bytes) == P2P_OK);
}

static void receive(process_node *n, uint8_t kind, uint32_t seq,
                    const uint8_t *expected, uint32_t size)
{
    receive_peer(n, association, kind, seq, expected, size);
}

#endif
