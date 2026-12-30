#include <assert.h>
#include <stdint.h>
#include "../buffer/packet_ref_internal.h"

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
