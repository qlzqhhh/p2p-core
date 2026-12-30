#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include "../buffer/packet_ref_internal.h"

static unsigned malloc_calls;
static int allocation_forbidden;

void *__real_malloc(size_t size);

void *__wrap_malloc(size_t size)
{
    ++malloc_calls;
    if (allocation_forbidden)
        return NULL;
    return __real_malloc(size);
}

static void lifecycle(int indexed)
{
    enum { DATA_COUNT = 3, CONTROL_COUNT = 2, COUNT = 5, STRIDE = 32 };
    uint8_t storage[COUNT * STRIDE];
    uint16_t generation[COUNT], free_slots[COUNT];
    uint8_t used[COUNT];
    p2p_packet_pool_config_v1 config = {
        STRIDE, DATA_COUNT, CONTROL_COUNT, 8u, 4u
    };
    p2p_packet_pool_v1 pool;
    p2p_packet_lease_v1 leases[COUNT];
    p2p_packet_lease_v1 sentinel;
    p2p_packet_ref_v1 stale;
    p2p_packet_view_v1 view;

    unsigned i;
    unsigned j;

    assert(p2p_packet_pool_config_valid(&config));
    allocation_forbidden = 1;
    unsigned before = malloc_calls;
    if (indexed)
        assert(p2p_packet_pool_init_indexed(&pool, storage, &config, generation, used,
                                            free_slots, COUNT));
    else
        assert(p2p_packet_pool_init_config(&pool, storage, &config,
                                           generation, used));
    assert(malloc_calls == before);

    /* The data and control reservations are independently bounded. */
    for (i = 0; i < DATA_COUNT; ++i) {
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA,
                                       &leases[i]) == P2P_PACKET_POOL_OK);
        assert(leases[i].owner == &pool);
        for (j = 0; j < i; ++j)
            assert(leases[i].ref.token != leases[j].ref.token);
    }
    sentinel.owner = &pool;
    sentinel.ref.token = 0xabcdef01u;
    sentinel.ref.offset = 17u;
    sentinel.ref.length = 3u;
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA,
                                   &sentinel) == P2P_PACKET_POOL_EXHAUSTED);
    assert(sentinel.ref.token == 0xabcdef01u && sentinel.ref.offset == 17u &&
           sentinel.ref.length == 3u);

    for (i = DATA_COUNT; i < COUNT; ++i)
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL,
                                       &leases[i]) == P2P_PACKET_POOL_OK);
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL,
                                   &sentinel) == P2P_PACKET_POOL_EXHAUSTED);
    assert(malloc_calls == before);

    /* Interleaved ownership remains unique at the documented pool boundary. */
    for (i = 0; i < COUNT; ++i) {
        for (j = i + 1; j < COUNT; ++j)
            assert(leases[i].ref.token != leases[j].ref.token);
    }
    stale = leases[1].ref;
    assert(p2p_packet_pool_release(&pool, &leases[1]) == P2P_PACKET_POOL_OK);
    assert(p2p_packet_pool_release(&pool, &leases[1]) ==
           P2P_PACKET_POOL_ALREADY_RELEASED);
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA,
                                   &leases[1]) == P2P_PACKET_POOL_OK);
    assert(leases[1].ref.token != stale.token);
    assert(p2p_packet_ref_view(&pool, &stale, &view) == 0);
    assert(malloc_calls == before);

    for (i = 0; i < COUNT; ++i)
        assert(p2p_packet_pool_release(&pool, &leases[i]) ==
               P2P_PACKET_POOL_OK);
    assert(malloc_calls == before);
    for (i = 0; i < COUNT; ++i)
        assert(used[i] == 0u);

    /* Repeated lifecycle cycles reuse fixed slots without allocation. */
    for (i = 0; i < 16u; ++i) {
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA,
                                       &leases[0]) == P2P_PACKET_POOL_OK);
        assert(p2p_packet_pool_release(&pool, &leases[0]) ==
               P2P_PACKET_POOL_OK);
    }
    assert(malloc_calls == before);
    allocation_forbidden = 0;
}

int main(void)
{
    lifecycle(0);
    lifecycle(1);
    puts("PASS phase 3.3 pool: scan and FIFO exhaustion, bounded interleaving, lifecycle and no allocation");
    return 0;
}
