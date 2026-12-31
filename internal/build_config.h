#ifndef P2P_INTERNAL_BUILD_CONFIG_H
#define P2P_INTERNAL_BUILD_CONFIG_H

#include <stdint.h>

/* Standalone builds retain the original layout. Make sets this for all TUs,
 * independently of module overrides (including Tiny with path enabled). */
#ifndef P2P_BUILD_TINY
#define P2P_BUILD_TINY 0
#endif
#if P2P_BUILD_TINY != 0 && P2P_BUILD_TINY != 1
#error Invalid P2P_BUILD_TINY
#endif
enum {
#if P2P_BUILD_TINY
    ENGINE_EVENTS = 8,
    ENGINE_PAYLOAD = 1200,
    ENGINE_WATCHES = 2,
    ENGINE_TIMERS = 4,
    MODEL_SESSIONS = 2,
    PACKET_DATA_SLOTS = 1,
#else
    ENGINE_EVENTS = 16,
    ENGINE_PAYLOAD = 2048,
    ENGINE_WATCHES = 8,
    ENGINE_TIMERS = 16,
    MODEL_SESSIONS = 8,
    PACKET_DATA_SLOTS = 2,
#endif
    ENGINE_EVENT_LIMIT = ENGINE_EVENTS - 1, /* reserve STOPPED */
    MODEL_PEERS = MODEL_SESSIONS,
    MODEL_PATHS = 2 * MODEL_SESSIONS,
    /* Fixed node storage only; generic caller-owned pools remain configurable. */
    PACKET_CONTROL_SLOTS = 1,
    PACKET_SLOTS = PACKET_DATA_SLOTS + PACKET_CONTROL_SLOTS
};

/* C99 constant-expression checks. Startup failure queues ERROR then STOPPED;
 * head + count must fit before the FIFO modulo operation. */
typedef char p2p_check_event_slots[
    ENGINE_EVENTS >= 2 && ENGINE_EVENTS <= UINT32_MAX / 2u ? 1 : -1];
typedef char p2p_check_payload_bytes[
    ENGINE_PAYLOAD > 0 && ENGINE_PAYLOAD <= UINT32_MAX ? 1 : -1];
typedef char p2p_check_wait_slots[
    ENGINE_WATCHES > 0 && ENGINE_WATCHES <= INT32_MAX ? 1 : -1];
typedef char p2p_check_timer_slots[
    ENGINE_TIMERS > 0 && ENGINE_TIMERS <= UINT32_MAX ? 1 : -1];
typedef char p2p_check_direct_paths[
    MODEL_SESSIONS > 0 && MODEL_PATHS / 2 >= MODEL_SESSIONS ? 1 : -1];
typedef char p2p_check_peer_slots[
    MODEL_PEERS > 0 && MODEL_PEERS <= MODEL_SESSIONS ? 1 : -1];
typedef char p2p_check_packet_slots[
    PACKET_DATA_SLOTS > 0 && PACKET_CONTROL_SLOTS > 0 &&
    PACKET_SLOTS <= UINT16_MAX ? 1 : -1];

#endif
