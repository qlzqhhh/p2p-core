#include <assert.h>
#include <stdint.h>
#include "../buffer/packet_ref_internal.h"

/* Run the actual cycle: don't synthesize a wrap by editing a live pool. */
static void generation_cycle(int indexed)
{
    uint8_t storage[16], used[1];
    uint16_t generation[1], slots[1];
    const p2p_packet_pool_config_v1 cfg = {16, 1, 0, 2, 2};
    p2p_packet_pool_v1 pool;
    p2p_packet_lease_v1 lease, bad;
    p2p_packet_view_v1 view;
    uint32_t g;

    if (indexed)
        assert(p2p_packet_pool_init_indexed(&pool, storage, &cfg, generation, used, slots, 1));
    else
        assert(p2p_packet_pool_init(&pool, storage, 16, 1, 2, 2, generation, used));
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL, &lease) ==
           P2P_PACKET_POOL_EXHAUSTED);
    for (g = 1; g <= UINT16_MAX; ++g) {
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA, &lease) ==
               P2P_PACKET_POOL_OK);
        assert(lease.ref.token == ((g << 16) | 1u));
        assert(p2p_packet_ref_view(&pool, &lease.ref, &view));
        assert(p2p_packet_pool_release(&pool, &lease) == P2P_PACKET_POOL_OK);
        assert(!used[0] && generation[0] == (g == UINT16_MAX ? 1u : g + 1u));
    }
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA, &lease) ==
           P2P_PACKET_POOL_OK);
    assert(lease.ref.token == 0x10001u);
    /* Reject generation zero and the immediately preceding generation. */
    for (g = 0; g <= UINT16_MAX; g += UINT16_MAX) {
        bad = lease;
        bad.ref.token = (g << 16) | 1u;
        assert(!p2p_packet_ref_view(&pool, &bad.ref, &view));
        assert(p2p_packet_pool_release(&pool, &bad) == P2P_PACKET_POOL_INVALID_RETURN);
        assert(used[0] && generation[0] == 1u);
    }
    assert(p2p_packet_pool_release(&pool, &lease) == P2P_PACKET_POOL_OK);
    assert(!used[0] && generation[0] == 2u);
    /* No outstanding holders or callbacks when resetting the same arrays. */
    assert(p2p_packet_pool_init(&pool, storage, 16, 1, 2, 2, generation, used));
    assert(!pool.free_slots && !used[0] && generation[0] == 1u);
}

static void indexed_order(void)
{
    const p2p_packet_pool_config_v1 cfg = {8, 3, 2, 0, 0};
    uint8_t storage[40], used[5] = {7};
    uint16_t gen[5] = {9}, slots[6] = {8, 0, 0, 0, 0, 99};
    p2p_packet_pool_v1 pool = {0};
    p2p_packet_ref_v1 d[3], c[2], stale;
    unsigned i;

    assert(!p2p_packet_pool_init_indexed(&pool, storage, &cfg, gen, used, 0, 5));
    assert(!p2p_packet_pool_init_indexed(&pool, storage, &cfg, gen, used, slots, 4));
    assert(!pool.base && used[0] == 7 && gen[0] == 9 && slots[0] == 8);
    assert(p2p_packet_pool_init_indexed(&pool, storage, &cfg, gen, used, slots, 5));
    for (i = 0; i < 3; ++i)
        assert(p2p_packet_ref_acquire(&pool, &d[i]));
    for (i = 0; i < 2; ++i)
        assert(p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_CONTROL, &c[i]));
    stale = d[2];
    assert(p2p_packet_ref_release(&pool, &d[2]));
    assert(!p2p_packet_ref_release(&pool, &stale));
    assert(!p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_CONTROL, &c[0]));
    assert(p2p_packet_ref_release(&pool, &c[1]));
    assert(p2p_packet_ref_release(&pool, &d[0]));
    assert(p2p_packet_ref_release(&pool, &c[0]));
    assert(p2p_packet_ref_release(&pool, &d[1]));
    /* Rotate both rings across multiple wraps, not lowest-slot first. */
    for (i = 0; i < 24; ++i) {
        assert(p2p_packet_ref_acquire(&pool, &d[0]));
        assert((d[0].token & 0xffffu) == (i + 2) % 3 + 1);
        assert(!p2p_packet_ref_release(&pool, &stale));
        assert(p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_CONTROL, &c[0]));
        assert((c[0].token & 0xffffu) == 5 - i % 2);
        assert(p2p_packet_ref_release(&pool, &d[0]));
        assert(p2p_packet_ref_release(&pool, &c[0]));
    }
    assert(slots[5] == 99);
}

static void indexed_max_count(void)
{
    static uint8_t storage[UINT16_MAX], used[UINT16_MAX];
    static uint16_t gen[UINT16_MAX], slots[UINT16_MAX];
    const p2p_packet_pool_config_v1 cfg = {1, 1, UINT16_MAX - 1, 0, 0};
    p2p_packet_pool_v1 pool;
    p2p_packet_ref_v1 ref;
    uint32_t i;
    assert(p2p_packet_pool_init_indexed(&pool, storage, &cfg, gen, used, slots, UINT16_MAX));
    /* head + free count exceeds 16 bits before wrapping. */
    for (i = 0; i < 2u * cfg.control_count; ++i) {
        assert(p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_CONTROL, &ref));
        assert((ref.token & 0xffffu) == 2u + i % cfg.control_count);
        assert(p2p_packet_ref_release(&pool, &ref));
    }
}

static void queued_refs(void)
{
    enum { DATA = 3, COUNT = DATA + 1 };
    const p2p_packet_pool_config_v1 cfg = {16, DATA, 1, 2, 2};
    uint8_t storage[COUNT * 16], used[COUNT], *payload;
    uint16_t generation[COUNT];
    p2p_packet_pool_v1 pool;
    p2p_packet_ref_v1 queue[DATA], stale, replacement;
    p2p_packet_lease_v1 control, extra = {0};
    p2p_packet_view_v1 view;
    unsigned i;

    assert(p2p_packet_pool_init_config(&pool, storage, &cfg, generation, used));
    /* A pool-local FIFO holds the sole release responsibility until drain. */
    for (i = 0; i < DATA; ++i) {
        assert(p2p_packet_ref_acquire(&pool, &queue[i]));
        assert(p2p_packet_ref_put(&pool, &queue[i], P2P_PACKET_READ_WRITE, 1, &payload));
        *payload = (uint8_t)(i + 1);
    }
    for (i = 0; i < 32; ++i) {
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA, &extra) ==
               P2P_PACKET_POOL_EXHAUSTED);
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL, &control) ==
               P2P_PACKET_POOL_OK);
        assert(p2p_packet_ref_put(&pool, &control.ref, P2P_PACKET_READ_WRITE, 1, &payload));
        *payload = 0xff;
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL, &extra) ==
               P2P_PACKET_POOL_EXHAUSTED);
        assert(p2p_packet_pool_release(&pool, &control) == P2P_PACKET_POOL_OK);
        assert(p2p_packet_pool_release(&pool, &control) == P2P_PACKET_POOL_ALREADY_RELEASED);
    }
    assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL, &control) ==
           P2P_PACKET_POOL_OK);
    for (i = 0; i < DATA; ++i) {
        assert(p2p_packet_ref_view(&pool, &queue[i], &view));
        assert(view.length == 1 && view.base[view.offset] == i + 1);
        stale = queue[i];
        assert(p2p_packet_ref_release(&pool, &queue[i]));
        assert(!p2p_packet_ref_release(&pool, &queue[i]));
        assert(p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_CONTROL, &extra) ==
               P2P_PACKET_POOL_EXHAUSTED); /* cannot borrow free DATA */
        assert(p2p_packet_ref_acquire(&pool, &replacement));
        assert(!p2p_packet_ref_view(&pool, &stale, &view));
        assert(!p2p_packet_ref_release(&pool, &stale));
        assert(p2p_packet_ref_release(&pool, &replacement));
    }
    assert(p2p_packet_pool_release(&pool, &control) == P2P_PACKET_POOL_OK);
    for (i = 0; i < COUNT; ++i)
        assert(!used[i]);
}

int main(void)
{
    uint8_t storage[64];
    uint16_t generation[4];
    uint8_t used[4];
    p2p_packet_pool_v1 pool;
    p2p_packet_pool_config_v1 config;
    p2p_packet_ref_v1 data[2];
    p2p_packet_ref_v1 control;
    uint32_t bytes;
    uint8_t before[4];

    generation_cycle(0);
    generation_cycle(1);
    indexed_order();
    indexed_max_count();
    queued_refs();
    config.stride = 16u;
    config.data_count = 2u;
    config.control_count = 2u;
    config.headroom = 4u;
    config.tailroom = 4u;
    assert(p2p_packet_pool_config_valid(&config));
    assert(p2p_packet_pool_storage_bytes(&config, &bytes));
    assert(bytes == sizeof(storage));
    assert(p2p_packet_pool_init_config(&pool, storage, &config,
                                       generation, used));
    assert(pool.base == storage && pool.stride == 16u);
    assert(pool.count == 4u && pool.control_count == 2u);
    assert(pool.headroom == 4u && pool.tailroom == 4u);
    assert(generation[0] == 1u && generation[3] == 1u);
    assert(used[0] == 0u && used[3] == 0u);

    assert(p2p_packet_ref_acquire(&pool, &data[0]));
    assert(p2p_packet_ref_acquire(&pool, &data[1]));
    assert(!p2p_packet_ref_acquire(&pool, &control));
    assert(p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_CONTROL,
                                        &control));
    assert(!p2p_packet_ref_acquire_class(&pool, P2P_PACKET_POOL_DATA,
                                         &control));
    assert(p2p_packet_ref_release(&pool, &data[0]));
    assert(p2p_packet_ref_release(&pool, &data[1]));
    assert(p2p_packet_ref_release(&pool, &control));

    config.data_count = 0u;
    assert(!p2p_packet_pool_config_valid(&config));
    config.data_count = 2u;
    config.stride = 7u;
    config.headroom = 4u;
    config.tailroom = 4u;
    assert(!p2p_packet_pool_config_valid(&config));
    config.stride = 16u;
    config.control_count = 0u;
    assert(p2p_packet_pool_config_valid(&config));
    assert(p2p_packet_pool_storage_bytes(&config, &bytes));
    assert(bytes == 32u);
    assert(p2p_packet_pool_init_config(0, storage, &config,
                                       generation, used) == 0);
    assert(p2p_packet_pool_storage_bytes(&config, 0) == 0);

    before[0] = used[0];
    before[1] = used[1];
    before[2] = used[2];
    before[3] = used[3];
    assert(!p2p_packet_ref_acquire_class(&pool, (p2p_packet_pool_class_v1)2,
                                         &control));
    assert(used[0] == before[0] && used[1] == before[1] &&
           used[2] == before[2] && used[3] == before[3]);
    return 0;
}
