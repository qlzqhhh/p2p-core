#include <assert.h>
#include <stdint.h>
#include "../buffer/packet_ref_internal.h"

int main(void)
{
    uint8_t storage[32];
    uint16_t generations[2];
    uint8_t used[2];
    p2p_packet_pool_v1 pool;
    p2p_packet_ref_v1 first, second, stale;
    p2p_packet_view_v1 view;
    uint8_t *space;
    uint32_t old_token;

    assert(sizeof(p2p_packet_ref_v1) == 8u);
    assert(p2p_packet_pool_init(&pool, storage, 16u, 2u, 4u, 4u,
                                generations, used));
    assert(p2p_packet_ref_acquire(&pool, &first));
    assert(first.offset == 4u && first.length == 0u);
    assert(p2p_packet_ref_acquire(&pool, &second));
    assert(!p2p_packet_ref_acquire(&pool, &stale));

    assert(p2p_packet_ref_view(&pool, &first, &view));
    assert(view.base == storage && view.capacity == 16u);
    assert(view.offset == 4u && view.length == 0u);
    assert(!p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 1u,
                               0));
    assert(first.offset == 4u && first.length == 0u);
    assert(!p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_ONLY, 1u,
                               &space));
    assert(first.offset == 4u && first.length == 0u);
    assert(p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 5u,
                              &space));
    assert(space == storage + 4u && first.length == 5u);
    assert(!p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 5u,
                                &space));
    assert(first.offset == 4u && first.length == 5u);
    assert(p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 2u,
                               &space));
    assert(space == storage + 2u && first.offset == 2u && first.length == 7u);
    assert(!p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_WRITE, 8u));
    assert(first.offset == 2u && first.length == 7u);
    assert(p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_WRITE, 2u));
    assert(first.offset == 4u && first.length == 5u);
    assert(p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_WRITE, 5u));
    assert(first.length == 0u);
    assert(!p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_WRITE, 1u));

    old_token = first.token;
    stale = first;
    stale.offset = 15u;
    stale.length = 2u;
    assert(!p2p_packet_ref_view(&pool, &stale, &view));
    assert(first.token == old_token && first.offset == 4u && first.length == 0u);
    stale = first;
    assert(p2p_packet_ref_release(0, &stale) == 0);

    old_token = first.token;
    stale = first;
    assert(p2p_packet_ref_release(&pool, &first));
    assert(first.token == 0u);
    assert(!p2p_packet_ref_view(&pool, &stale, &view));
    assert(p2p_packet_ref_acquire(&pool, &first));
    assert(first.token != old_token);
    assert(!p2p_packet_ref_release(&pool, &stale));
    assert(used[0] == 1u);

    assert(p2p_packet_ref_release(&pool, &first));
    assert(p2p_packet_ref_release(&pool, &second));
    assert(!p2p_packet_ref_release(&pool, &second));
    return 0;
}
