#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include "../buffer/packet_ref_internal.h"

static void assert_empty(const p2p_packet_ref_v1 *ref)
{
    assert(ref->offset == 4u && ref->length == 0u);
}

int main(void)
{
    uint8_t storage[32];
    uint16_t generations[2];
    uint8_t used[2];
    p2p_packet_pool_v1 pool;
    p2p_packet_ref_v1 first, second, third, bad, before;
    p2p_packet_view_v1 view;
    uint8_t *space;
    uint32_t old_token;

    assert(sizeof(p2p_packet_ref_v1) == 8u);
    assert(offsetof(p2p_packet_ref_v1, token) == 0u);
    assert(offsetof(p2p_packet_ref_v1, offset) == 4u);
    assert(offsetof(p2p_packet_ref_v1, length) == 6u);

    assert(!p2p_packet_pool_init(0, storage, 16u, 2u, 4u, 4u,
                                 generations, used));
    assert(!p2p_packet_pool_init(&pool, 0, 16u, 2u, 4u, 4u,
                                 generations, used));
    assert(!p2p_packet_pool_init(&pool, storage, 0u, 2u, 4u, 4u,
                                 generations, used));
    assert(!p2p_packet_pool_init(&pool, storage, 16u, 0u, 4u, 4u,
                                 generations, used));
    assert(!p2p_packet_pool_init(&pool, storage, 16u, 2u, 9u, 8u,
                                 generations, used));
    assert(!p2p_packet_pool_init(&pool, storage, 16u, 2u, 4u, 4u,
                                 0, used));
    assert(!p2p_packet_pool_init(&pool, storage, 16u, 2u, 4u, 4u,
                                 generations, 0));

    assert(p2p_packet_pool_init(&pool, storage, 16u, 2u, 4u, 4u,
                                generations, used));
    assert(!p2p_packet_ref_acquire(0, &first));
    assert(!p2p_packet_ref_acquire(&pool, 0));
    assert(!p2p_packet_ref_view(0, &first, &view));
    assert(!p2p_packet_ref_view(&pool, 0, &view));
    assert(!p2p_packet_ref_release(0, &first));
    assert(!p2p_packet_ref_release(&pool, 0));
    assert(!p2p_packet_ref_push(0, &first, P2P_PACKET_READ_WRITE, 0u,
                                &space));
    assert(!p2p_packet_ref_push(&pool, 0, P2P_PACKET_READ_WRITE, 0u,
                                &space));
    assert(!p2p_packet_ref_pull(0, &first, P2P_PACKET_READ_WRITE, 0u));
    assert(!p2p_packet_ref_pull(&pool, 0, P2P_PACKET_READ_WRITE, 0u));
    assert(!p2p_packet_ref_put(0, &first, P2P_PACKET_READ_WRITE, 0u,
                               &space));
    assert(!p2p_packet_ref_put(&pool, 0, P2P_PACKET_READ_WRITE, 0u,
                               &space));
    assert(!p2p_packet_ref_trim(0, &first, P2P_PACKET_READ_WRITE, 0u));
    assert(!p2p_packet_ref_trim(&pool, 0, P2P_PACKET_READ_WRITE, 0u));
    assert(p2p_packet_ref_acquire(&pool, &first));
    assert_empty(&first);
    assert(p2p_packet_ref_view(&pool, &first, &view));
    assert(view.base == storage && view.capacity == 16u);
    assert(view.offset == 4u && view.length == 0u);

    /* Empty packets accept zero-length operations without changing layout. */
    assert(p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 0u,
                               &space));
    assert(space == storage + 4 && first.offset == 4u && first.length == 0u);
    assert(p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_WRITE, 0u));
    assert(p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 0u,
                              &space));
    assert(space == storage + 4 && first.offset == 4u && first.length == 0u);
    assert(p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_WRITE, 0u));
    assert_empty(&first);

    /* Read-only and invalid access never mutate, including zero counts. */
    before = first;
    assert(!p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_ONLY, 0u,
                                &space));
    assert(!p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_ONLY, 0u));
    assert(!p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_ONLY, 0u,
                               &space));
    assert(!p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_ONLY, 0u));
    assert(!p2p_packet_ref_push(&pool, &first, (p2p_packet_access)2, 0u,
                                &space));
    assert(!p2p_packet_ref_pull(&pool, &first, (p2p_packet_access)2, 0u));
    assert(!p2p_packet_ref_put(&pool, &first, (p2p_packet_access)2, 0u,
                               &space));
    assert(!p2p_packet_ref_trim(&pool, &first, (p2p_packet_access)2, 0u));
    assert(first.token == before.token && first.offset == before.offset &&
           first.length == before.length);

    /* Exact front and back limits, then one-byte overrun. */
    assert(p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 4u,
                               &space));
    assert(space == storage && first.offset == 0u && first.length == 4u);
    before = first;
    assert(!p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 1u,
                                &space));
    assert(first.offset == before.offset && first.length == before.length);
    assert(p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_WRITE, 4u));
    assert_empty(&first);

    assert(p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 12u,
                              &space));
    assert(space == storage + 4 && first.offset == 4u && first.length == 12u);
    before = first;
    assert(!p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 1u,
                               &space));
    assert(first.offset == before.offset && first.length == before.length);
    assert(p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_WRITE, 12u));
    assert_empty(&first);
    before = first;
    assert(!p2p_packet_ref_pull(&pool, &first, P2P_PACKET_READ_WRITE, 1u));
    assert(!p2p_packet_ref_trim(&pool, &first, P2P_PACKET_READ_WRITE, 1u));
    assert(first.offset == before.offset && first.length == before.length);

    /* Null output pointers are illegal and preserve the reference. */
    assert(!p2p_packet_ref_push(&pool, &first, P2P_PACKET_READ_WRITE, 0u, 0));
    assert(!p2p_packet_ref_put(&pool, &first, P2P_PACKET_READ_WRITE, 0u, 0));
    assert_empty(&first);

    /* Pool exhaustion does not change the live reference. */
    old_token = first.token;
    assert(p2p_packet_ref_acquire(&pool, &second));
    assert(p2p_packet_ref_acquire(&pool, &third) == 0);
    assert(first.token == old_token && used[0] == 1u && used[1] == 1u);

    /* Invalid token, generation, and offset/length are rejected unchanged. */
    before = first;
    bad = first;
    bad.token = 0u;
    assert(!p2p_packet_ref_view(&pool, &bad, &view));
    bad = first;
    bad.token = 0xffffffffu;
    assert(!p2p_packet_ref_view(&pool, &bad, &view));
    bad = first;
    bad.offset = 16u;
    bad.length = 1u;
    assert(!p2p_packet_ref_view(&pool, &bad, &view));
    bad = first;
    bad.offset = 65535u;
    bad.length = 1u;
    assert(!p2p_packet_ref_pull(&pool, &bad, P2P_PACKET_READ_WRITE, 0u));
    assert(first.token == before.token && first.offset == before.offset &&
           first.length == before.length);
    assert(!p2p_packet_ref_view(&pool, &first, 0));
    assert(!p2p_packet_ref_release(0, &first));

    old_token = first.token;
    bad = first;
    assert(p2p_packet_ref_release(&pool, &first));
    assert(first.token == 0u && first.offset == 0u && first.length == 0u);
    assert(!p2p_packet_ref_view(&pool, &bad, &view));
    assert(!p2p_packet_ref_release(&pool, &bad));
    assert(p2p_packet_ref_acquire(&pool, &first));
    assert(first.token != old_token);
    assert(!p2p_packet_ref_release(&pool, &bad));

    assert(p2p_packet_ref_release(&pool, &first));
    assert(p2p_packet_ref_release(&pool, &second));
    assert(!p2p_packet_ref_release(&pool, &second));
    return 0;
}
