#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "packet_ref_internal.h"

enum { DATA = 1000, CONTROL = 8, COUNT = DATA + CONTROL, STRIDE = 2048,
       WARMUP = 10000, ITERATIONS = 100000, ROUNDS = 7 };

static uint64_t now_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static void pairs(p2p_packet_pool_v1 *pool, unsigned n)
{
    p2p_packet_lease_v1 lease;
    while (n--) {
        if (p2p_packet_pool_acquire(pool, P2P_PACKET_POOL_DATA, &lease) != P2P_PACKET_POOL_OK ||
            p2p_packet_pool_release(pool, &lease) != P2P_PACKET_POOL_OK) {
            fputs("unexpected pool result\n", stderr);
            exit(EXIT_FAILURE);
        }
    }
}

static int compare(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static int measure(unsigned held, int indexed)
{
    static uint8_t storage[COUNT * STRIDE];
    uint8_t used[COUNT];
    uint16_t generation[COUNT], free_slots[COUNT];
    p2p_packet_lease_v1 leases[DATA];
    p2p_packet_pool_v1 pool;
    const p2p_packet_pool_config_v1 config = {STRIDE, DATA, CONTROL, 64, 32};
    uint64_t samples[ROUNDS], start;
    unsigned i;

    if (indexed) {
        if (!p2p_packet_pool_init_indexed(&pool, storage, &config, generation, used,
                                          free_slots, COUNT))
            return 0;
    } else if (!p2p_packet_pool_init_config(&pool, storage, &config, generation, used))
        return 0;
    for (i = 0; i < held; ++i)
        if (p2p_packet_pool_acquire(&pool, P2P_PACKET_POOL_DATA, &leases[i]) != P2P_PACKET_POOL_OK)
            return 0;
    pairs(&pool, WARMUP);
    for (i = 0; i < ROUNDS; ++i) {
        start = now_ns();
        pairs(&pool, ITERATIONS);
        samples[i] = now_ns() - start;
    }
    for (i = 0; i < held; ++i)
        if (p2p_packet_pool_release(&pool, &leases[i]) != P2P_PACKET_POOL_OK)
            return 0;
    for (i = 0; i < COUNT; ++i)
        if (used[i])
            return 0;
    if (indexed && (pool.fifo[P2P_PACKET_POOL_DATA].count != DATA ||
                    pool.fifo[P2P_PACKET_POOL_CONTROL].count != CONTROL))
        return 0;
    qsort(samples, ROUNDS, sizeof(samples[0]), compare);
    printf("%s %u %.1f %.2f %.2f %.2f\n", indexed ? "fifo" : "scan", held, 100.0 * held / DATA,
           (double)samples[0] / ITERATIONS, (double)samples[ROUNDS / 2] / ITERATIONS,
           (double)samples[ROUNDS - 1] / ITERATIONS);
    return 1;
}

int main(void)
{
    const unsigned levels[] = {0, DATA / 2, DATA * 9 / 10, DATA - 1};
    unsigned i;
    printf("DATA=%d CONTROL=%d stride=%d warmup=%d pairs/round=%d rounds=%d clock=MONOTONIC\n",
           DATA, CONTROL, STRIDE, WARMUP, ITERATIONS, ROUNDS);
    printf("pool_bytes=%zu fifo_array_bytes=%zu\n", sizeof(p2p_packet_pool_v1),
           COUNT * sizeof(uint16_t));
    puts("mode held occupancy_pct min_ns/pair median_ns/pair max_ns/pair");
    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i)
        if (!measure(levels[i], 0) || !measure(levels[i], 1)) {
            fprintf(stderr, "setup or cleanup failed at held=%u\n", levels[i]);
            return EXIT_FAILURE;
        }
    return 0;
}
