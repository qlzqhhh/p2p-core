/*
 * P2P Core V1.3 layout check.
 * This is an internal layout experiment, not a public SDK ABI and not wire format.
 */
#include <stdint.h>
#include <stddef.h>
#include <limits.h>

#include "../buffer/packet_ref_internal.h"

#define P2P_LAYOUT_ASSERT(name, expression) \
    typedef char p2p_layout_assert_##name[(expression) ? 1 : -1]

P2P_LAYOUT_ASSERT(octet_is_8_bits, CHAR_BIT == 8);
P2P_LAYOUT_ASSERT(view_base_is_first, offsetof(p2p_packet_view_v1, base) == 0);
P2P_LAYOUT_ASSERT(view_capacity_after_pointer,
                  offsetof(p2p_packet_view_v1, capacity) == sizeof(void *));
P2P_LAYOUT_ASSERT(view_tail_is_8_bytes,
                  sizeof(p2p_packet_view_v1) == sizeof(void *) + 8);
P2P_LAYOUT_ASSERT(ref_is_pointer_width_independent,
                  sizeof(p2p_packet_ref_v1) == 8);
P2P_LAYOUT_ASSERT(ref_token_is_first, offsetof(p2p_packet_ref_v1, token) == 0);
P2P_LAYOUT_ASSERT(ref_offset_after_token,
                  offsetof(p2p_packet_ref_v1, offset) == 4);
