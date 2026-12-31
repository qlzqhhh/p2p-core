#define _POSIX_C_SOURCE 200809L
#include "process_checks.h"
#include <inttypes.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { WARM = 1000, PAIRS = 10000, ROUNDS = 3 };
typedef struct { unsigned tx, rx; } counts;
typedef struct { counts rounds[ROUNDS + 1]; long voluntary, forced; } result;
static uint64_t rtt[ROUNDS + 1][PAIRS];

static uint64_t now(void)
{
    struct timespec t;
    LOOP_CHECK(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static int compare(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void route(process_node *n, uint16_t port)
{
    LOOP_CHECK(process_node_route(n, association, 1, port) == P2P_OK);
    control(n, P2P_EV_CONNECTED);
}

static counts check(process_node *n, unsigned before, unsigned after)
{
    process_peer *p = &n->table.peers[0];
    LOOP_CHECK(!n->rejected && p->sent == after && p->received == after);
    return (counts){p->sent - before, p->received - before};
}

static void run(unsigned size, bool split)
{
    process_node a = {0}, b = {0};
    uint8_t data[PROCESS_PAYLOAD];
    result client = {0}, server = {0}, *local_stats;
    bool requester, responder;
    uint64_t elapsed[ROUNDS + 1];
    struct rusage start, end;
    unsigned i, round, seq = 0;
    int fd[2], status, channel = -1;
    pid_t pid = -1;
    for (i = 0; i < size; ++i) data[i] = (uint8_t)(i + size);
    if (split) {
        process_node *local;
        uint16_t port;
        LOOP_CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);
        pid = fork();
        LOOP_CHECK(pid >= 0);
        channel = pid ? fd[0] : fd[1];
        close(pid ? fd[1] : fd[0]);
        local = pid ? &a : &b;
        LOOP_CHECK(process_node_start(local) == P2P_OK);
        LOOP_CHECK(write(channel, &local->active.addr.port, sizeof port) == sizeof port);
        LOOP_CHECK(read(channel, &port, sizeof port) == sizeof port);
        route(local, port);
    } else {
        LOOP_CHECK(process_node_start(&a) == P2P_OK && process_node_start(&b) == P2P_OK);
        route(&a, b.active.addr.port);
        route(&b, a.active.addr.port);
    }
    requester = !split || pid > 0;
    responder = !split || pid == 0;
    local_stats = requester ? &client : &server;
    /* No control IPC between warmup and the last response. */
    LOOP_CHECK(getrusage(RUSAGE_SELF, &start) == 0);
    for (round = 0; round <= ROUNDS; ++round) {
        unsigned before = seq, total = round ? PAIRS : WARM;
        uint64_t begin = now();
        for (i = 0; i < total; ++i, ++seq) {
            uint64_t t = requester ? now() : 0;
            if (requester)
                LOOP_CHECK(process_node_send(&a, association, PROCESS_REQUEST,
                                             seq, data, size) == P2P_OK);
            if (responder) receive(&b, PROCESS_REQUEST, seq, data, size);
            if (requester) {
                receive(&a, PROCESS_RESPONSE, seq, data, size);
                rtt[round][i] = now() - t;
            }
        }
        elapsed[round] = now() - begin;
        if (requester) client.rounds[round] = check(&a, before, seq);
        if (responder) server.rounds[round] = check(&b, before, seq);
    }
    LOOP_CHECK(getrusage(RUSAGE_SELF, &end) == 0);
    process_node_finish(&a);
    process_node_finish(&b);
    local_stats->voluntary = end.ru_nvcsw - start.ru_nvcsw;
    local_stats->forced = end.ru_nivcsw - start.ru_nivcsw;
    if (!requester) {
        LOOP_CHECK(write(channel, &server, sizeof server) == sizeof server);
        _exit(0);
    }
    printf("B%d bytes=%u warm=%d requester_switches=%ld/%ld", split ? 8 : 7, size,
           WARM, client.voluntary, client.forced);
    if (split) {
        LOOP_CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
        LOOP_CHECK(read(channel, &server, sizeof server) == sizeof server);
        close(channel);
        printf(" echo_switches=%ld/%ld", server.voluntary, server.forced);
    }
    puts("");
    for (round = 1; round <= ROUNDS; ++round) {
        counts c = client.rounds[round], s = server.rounds[round];
        uint64_t *samples = rtt[round];
        qsort(samples, PAIRS, sizeof *samples, compare);
        printf("B%d bytes=%u round=%u request_tx=%u request_rx=%u echo_tx=%u echo_rx=%u "
               "wall_ns=%" PRIu64 " pairs/s=%.0f p50_ns=%" PRIu64 " p99_ns=%" PRIu64 "\n",
               split ? 8 : 7, size, round, c.tx, s.rx, s.tx, c.rx, elapsed[round],
               c.rx * 1e9 / elapsed[round], samples[PAIRS / 2 - 1],
               samples[PAIRS * 99 / 100 - 1]);
    }
}

int main(void)
{
    const unsigned sizes[] = {64, 512, 1200};
    size_t i;
    for (i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        run(sizes[i], false);
        run(sizes[i], true);
    }
    return 0;
}
