#include <assert.h>
#include <stdint.h>
#include "../buffer/packet_view_internal.h"

int main(void)
{
    uint8_t bytes[65535];
    p2p_packet_view_v1 v = { bytes, 65535u, 8u, 4u, 0u };
    p2p_packet_view_v1 bad = { bytes, 65535u, 65534u, 4u, 0u };
    const uint8_t *data;
    uint8_t *space;
    uint16_t length;

    assert(sizeof(p2p_packet_view_v1) == sizeof(void *) + 8u);
    assert(p2p_packet_view_valid(&v));
    assert(p2p_packet_view_headroom(&v) == 8u);
    assert(p2p_packet_view_tailroom(&v) == 65523u);
    assert(p2p_packet_view_data(&v, &data, &length));
    assert(data == bytes + 8 && length == 4u);

    assert(!p2p_packet_view_push(&v, P2P_PACKET_READ_ONLY, 2u, &space));
    assert(v.offset == 8u && v.length == 4u);
    assert(p2p_packet_view_push(&v, P2P_PACKET_READ_WRITE, 2u, &space));
    assert(space == bytes + 6 && v.offset == 6u && v.length == 6u);
    assert(!p2p_packet_view_pull(&v, P2P_PACKET_READ_WRITE, 7u));
    assert(v.offset == 6u && v.length == 6u);
    assert(p2p_packet_view_pull(&v, P2P_PACKET_READ_WRITE, 2u));
    assert(v.offset == 8u && v.length == 4u);
    assert(p2p_packet_view_put(&v, P2P_PACKET_READ_WRITE, 3u, &space));
    assert(space == bytes + 12 && v.length == 7u);
    assert(p2p_packet_view_trim(&v, P2P_PACKET_READ_WRITE, 5u));
    assert(v.length == 2u);
    assert(!p2p_packet_view_put(&v, P2P_PACKET_READ_WRITE, 65535u, &space));
    assert(v.length == 2u);

    assert(!p2p_packet_view_valid(&bad));
    assert(p2p_packet_view_headroom(&bad) == 0u);
    assert(p2p_packet_view_tailroom(&bad) == 0u);
    assert(!p2p_packet_view_data(&bad, &data, &length));
    v.base = 0;
    assert(!p2p_packet_view_valid(&v));
    return 0;
}
