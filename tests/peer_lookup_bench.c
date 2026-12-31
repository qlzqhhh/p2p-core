#define _POSIX_C_SOURCE 200809L
#include "peer_table.h"
#include "engine.h"
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

#define N 2000000u

static uint64_t now_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

int main(void)
{
    static p2p_t engine;
    static peer_table table;
    uint32_t ev;
    unsigned count, round, i;
    volatile uintptr_t sink = 0;
    engine.state = P2P_RUNNING;
    table.session.engine = &engine;
    for (count = 1; count <= MODEL_PEERS; count *= 2) {
        for (i = 0; i < count; ++i) {
            p2p_sid sid;
            model_path path;
            if (model_open(&table.session.model, P2P_DIRECT_ONLY, &sid) != P2P_OK ||
                model_authorize(&table.session.model, sid, true, true) != P2P_OK ||
                model_add(&table.session.model, sid, P2P_DIRECT, &path) != P2P_OK ||
                model_select(&table.session.model, sid, &path, &ev) != P2P_OK ||
                model_plan_bind(&table.session.model, sid, 1200, UINT16_MAX,
                                &table.peers[i].plan) != P2P_OK) return 2;
            table.peers[i].association = i + 1;
            table.count++;
        }
        for (round = 0; round < 3; ++round) {
            uint64_t start, elapsed;
            uintptr_t sum = 0;
            for (i = 0; i < N / 10; ++i) {
                data_peer *p = peer_find(&table, (i % count) + 1);
                if (model_plan_refill(&table.session.model, &p->plan) != P2P_OK ||
                    model_plan_take(&table.session.model, &p->plan, 64) != P2P_OK) return 3;
                sum += p->association;
            }
            start = now_ns();
            for (i = 0; i < N; ++i) {
                data_peer *p = peer_find(&table, (i % count) + 1);
                if (model_plan_refill(&table.session.model, &p->plan) != P2P_OK ||
                    model_plan_take(&table.session.model, &p->plan, 64) != P2P_OK) return 3;
                sum += p->association;
            }
            sink = sum;
            elapsed = now_ns() - start;
            printf("peers=%u round=%u lookup+plan_refill+take_ns/op=%.2f\n",
                   count, round + 1, (double)elapsed / N);
        }
        for (i = 0; i < count; ++i)
            if (model_close(&table.session.model, table.peers[i].plan.sid, &ev) != P2P_OK) return 5;
        table.count = 0;
        for (i = 0; i < count; ++i) table.peers[i] = (data_peer){0};
    }
    printf("sink=%" PRIuPTR "\n", sink);
    return sink ? 0 : 1;
}
