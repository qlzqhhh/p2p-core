#include <assert.h>
#include <stdio.h>
#include "packet_ref_internal.h"

static void checkout(int indexed)
{
    p2p_packet_pool_config_v1 cfg = {16, 1, 1, 4, 2};
    p2p_packet_pool_v1 a, b;
    uint8_t storage[48], used[3];
    uint16_t gen[3], slots[2];
    p2p_packet_lease_v1 data, control, other, stale, bad = {0};

    if (indexed)
        assert(p2p_packet_pool_init_indexed(&a, storage, &cfg, gen, used, slots, 2));
    else
        assert(p2p_packet_pool_init_config(&a, storage, &cfg, gen, used));
    assert(p2p_packet_pool_init(&b, storage + 32, 16, 1, 4, 2, gen + 2, used + 2));
    assert(p2p_packet_pool_release(&a, &bad) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(p2p_packet_pool_release(&a, NULL) == P2P_PACKET_POOL_INVALID_ARGUMENT);
    assert(p2p_packet_pool_acquire(NULL, P2P_PACKET_POOL_DATA, &bad) == P2P_PACKET_POOL_INVALID_ARGUMENT);
    assert(p2p_packet_pool_acquire(&a, (p2p_packet_pool_class_v1)2, &bad) == P2P_PACKET_POOL_INVALID_ARGUMENT);
    assert(p2p_packet_pool_acquire(&a, P2P_PACKET_POOL_DATA, &data) == P2P_PACKET_POOL_OK);
    assert(data.owner == &a && data.ref.offset == 4 && !data.ref.length);
    assert(p2p_packet_pool_acquire(&b, P2P_PACKET_POOL_DATA, &other) == P2P_PACKET_POOL_OK);
    assert(data.ref.token == other.ref.token);
    assert(p2p_packet_pool_release(&a, &other) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(p2p_packet_pool_release(&b, &data) == P2P_PACKET_POOL_INVALID_RETURN);
    bad = other;
    assert(p2p_packet_pool_acquire(&a, P2P_PACKET_POOL_DATA, &bad) == P2P_PACKET_POOL_EXHAUSTED);
    assert(bad.owner == &b && bad.ref.token == other.ref.token && bad.ref.offset == 4 && !bad.ref.length);
    assert(p2p_packet_pool_acquire(&a, P2P_PACKET_POOL_CONTROL, &control) == P2P_PACKET_POOL_OK);
    assert(p2p_packet_pool_acquire(&a, P2P_PACKET_POOL_CONTROL, &bad) == P2P_PACKET_POOL_EXHAUSTED);
    assert(p2p_packet_pool_acquire(&b, P2P_PACKET_POOL_CONTROL, &bad) == P2P_PACKET_POOL_EXHAUSTED);
    bad = data;
    bad.ref.length = UINT16_MAX;
    assert(p2p_packet_pool_release(&a, &bad) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(bad.ref.length == UINT16_MAX && bad.ref.token == data.ref.token);
    bad = data;
    bad.ref.token = 0x10003u;
    assert(p2p_packet_pool_release(&a, &bad) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(used[0] && used[1] && used[2] && gen[0] == 1);
    stale = data;
    assert(p2p_packet_pool_release(&a, &data) == P2P_PACKET_POOL_OK);
    assert(!data.ref.token && !data.ref.offset && !data.ref.length);
    assert(p2p_packet_pool_release(&a, &data) == P2P_PACKET_POOL_ALREADY_RELEASED);
    assert(p2p_packet_pool_release(&a, &stale) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(!used[0] && gen[0] == 2);
    assert(p2p_packet_pool_acquire(&a, P2P_PACKET_POOL_DATA, &data) == P2P_PACKET_POOL_OK);
    assert(data.ref.token != stale.ref.token);
    assert(p2p_packet_pool_release(&a, &stale) == P2P_PACKET_POOL_INVALID_RETURN);
    assert(used[0] && gen[0] == 2);
    assert(p2p_packet_pool_release(&a, &data) == P2P_PACKET_POOL_OK);
    assert(p2p_packet_pool_release(&a, &control) == P2P_PACKET_POOL_OK);
    assert(p2p_packet_pool_release(&b, &other) == P2P_PACKET_POOL_OK);
    assert(!used[0] && !used[1] && !used[2]);
    if (indexed)
        assert(a.fifo[P2P_PACKET_POOL_DATA].count == 1 &&
               a.fifo[P2P_PACKET_POOL_CONTROL].count == 1);
}

int main(void)
{
    checkout(0);
    checkout(1);
    puts("PASS packet checkout: exhaustion, reservations, duplicate, foreign, malformed and stale returns, reuse");
    return 0;
}
