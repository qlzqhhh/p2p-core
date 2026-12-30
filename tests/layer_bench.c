/* Test-only POSIX loopback, one outstanding datagram. */
#define _POSIX_C_SOURCE 200809L
#include "loopback_fixture.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <inttypes.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef LAYER_PLAN
#include "plan_fixture.h"
static plan_fixture fixture;
#endif

enum { NATIVE, PAL, VIEW, POOL, REACTOR, ENGINE,
#ifdef LAYER_PLAN
       PLAN,
#endif
       LEVELS };
enum { WARMUP = 1000, COUNT = 30000, ROUNDS = 3 };
static uint64_t latency[COUNT];
static loop_node tx, rx;
static int sender, receiver;
static struct sockaddr_in from, to;

static int endpoint(struct sockaddr_in *a)
{
    socklen_t len = sizeof(*a);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    LOOP_CHECK(fd >= 0 && fcntl(fd, F_SETFL, O_NONBLOCK) == 0);
    *a = (struct sockaddr_in){.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    LOOP_CHECK(!bind(fd, (struct sockaddr *)a, len));
    LOOP_CHECK(!getsockname(fd, (struct sockaddr *)a, &len));
    return fd;
}

static uint64_t now(clockid_t clock)
{
    struct timespec t;
    LOOP_CHECK(!clock_gettime(clock, &t));
    return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}

static int compare(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void view_send(const uint8_t *out, uint16_t bytes)
{
    uint8_t slab[LOOP_STRIDE], *space;
    p2p_packet_view_v1 v = {slab, LOOP_STRIDE, 16, 0, 0};
    const uint8_t *data;
    uint16_t len;
    LOOP_CHECK(p2p_packet_view_put(&v, P2P_PACKET_READ_WRITE, bytes, &space));
    memcpy(space, out, bytes);
    LOOP_CHECK(p2p_packet_view_data(&v, &data, &len) && len == bytes);
    LOOP_CHECK(pal_udp_send(NULL, tx.socket, &rx.addr, data, len) == P2P_OK);
}

/* B3/B4 mirror fixture ready() up to publication; keep lease alive for verification. */
static const uint8_t *receive(unsigned level, uint8_t *in, uint16_t bytes)
{
    uint8_t *space = in;
    const uint8_t *data;
    uint16_t len;
    uint32_t got;
    pal_addr src;
    p2p_packet_view_v1 v = {in, LOOP_STRIDE, 16, 0, 0};
    if (level == REACTOR) {
        pal_event io;
        LOOP_CHECK(pal_wait(rx.ctx->waitset, &io, 1, 0) == 1);
        LOOP_CHECK(io.token == rx.addr.port && io.events == PAL_READ);
    }
    if (level >= POOL) {
        LOOP_CHECK(p2p_packet_pool_acquire(&rx.pool, P2P_PACKET_POOL_DATA,
                                          &rx.pending) == P2P_PACKET_POOL_OK);
        LOOP_CHECK(p2p_packet_ref_put(&rx.pool, &rx.pending.ref, P2P_PACKET_READ_WRITE,
                                      LOOP_MTU, &space));
    } else if (level == VIEW) {
        LOOP_CHECK(p2p_packet_view_put(&v, P2P_PACKET_READ_WRITE, LOOP_MTU, &space));
    }
    LOOP_CHECK(pal_udp_recv(NULL, rx.socket, &src, space, LOOP_MTU, &got) == P2P_OK);
    LOOP_CHECK(got == bytes && src.family == P2P_IP4 && src.port == tx.addr.port &&
               !memcmp(src.ip, tx.addr.ip, 4));
    if (level == PAL) return in;
    if (level == VIEW) {
        LOOP_CHECK(p2p_packet_view_trim(&v, P2P_PACKET_READ_WRITE, LOOP_MTU - got));
    } else {
        LOOP_CHECK(p2p_packet_ref_trim(&rx.pool, &rx.pending.ref, P2P_PACKET_READ_WRITE,
                                       LOOP_MTU - got));
        LOOP_CHECK(p2p_packet_ref_view(&rx.pool, &rx.pending.ref, &v));
    }
    LOOP_CHECK(p2p_packet_view_data(&v, &data, &len) && len == bytes);
    return data;
}

static const uint8_t *transfer(unsigned level, uint8_t *out, uint8_t *in, uint16_t bytes)
{
    if (level == NATIVE) {
        struct sockaddr_in src;
        socklen_t n = sizeof(src);
        LOOP_CHECK(sendto(sender, out, bytes, 0, (struct sockaddr *)&to, sizeof(to)) == bytes);
        LOOP_CHECK(recvfrom(receiver, in, LOOP_MTU + 1, 0, (struct sockaddr *)&src, &n) == bytes);
        LOOP_CHECK(src.sin_family == AF_INET && src.sin_port == from.sin_port &&
                   src.sin_addr.s_addr == from.sin_addr.s_addr);
        return in;
    }
    if (level == PAL) {
        LOOP_CHECK(pal_udp_send(NULL, tx.socket, &rx.addr, out, bytes) == P2P_OK);
    } else if (level == VIEW) {
        view_send(out, bytes);
#ifdef LAYER_PLAN
    } else if (level == PLAN) {
        LOOP_CHECK(plan_send(&fixture, &fixture.plan, out, bytes) == P2P_OK);
#endif
    } else {
        LOOP_CHECK(loop_send(&tx, P2P_PACKET_POOL_DATA, out, bytes) == P2P_OK);
    }
    if (level >= ENGINE) {
        p2p_event_v1 ev;
        uint32_t size = LOOP_MTU;
        LOOP_CHECK(p2p_poll(rx.ctx, 0) == P2P_OK);
        LOOP_CHECK(p2p_next_event_v1(rx.ctx, &ev, in, &size) == P2P_OK);
        LOOP_CHECK(ev.type == P2P_EV_DATA && ev.status == P2P_OK &&
                   size == bytes && ev.payload_bytes == bytes);
        return in;
    }
    return receive(level, in, bytes);
}

static void measure(unsigned level, uint16_t bytes)
{
    uint8_t out[LOOP_MTU], in[LOOP_STRIDE];
    unsigned round, i;
    uint32_t seq = 0;
    if (level == NATIVE) {
        sender = endpoint(&from);
        receiver = endpoint(&to);
    } else {
        loop_start(&tx, &rx);
        loop_start(&rx, &tx);
#ifdef LAYER_PLAN
        if (level == PLAN) plan_start(&fixture, &tx, LOOP_MTU, COUNT);
#endif
    }
    memset(out, 0xa5, bytes);
    for (round = 0; round <= ROUNDS; ++round) {
        const unsigned count = round ? COUNT : WARMUP;
#ifdef LAYER_PLAN
        if (level == PLAN)
            LOOP_CHECK(model_plan_refill(&fixture.model, &fixture.plan) == P2P_OK);
#endif
        uint64_t cpu = now(CLOCK_PROCESS_CPUTIME_ID), wall = now(CLOCK_MONOTONIC);
        for (i = 0; i < count; ++i) {
            const uint8_t *data;
            uint64_t start;
            ++seq;
            memcpy(out, &seq, sizeof(seq));
            start = now(CLOCK_MONOTONIC);
            data = transfer(level, out, in, bytes);
            latency[i] = now(CLOCK_MONOTONIC) - start;
            LOOP_CHECK(!memcmp(data, out, bytes));
            if (level == POOL || level == REACTOR)
                LOOP_CHECK(p2p_packet_pool_release(&rx.pool, &rx.pending) == P2P_PACKET_POOL_OK);
        }
        wall = now(CLOCK_MONOTONIC) - wall;
        cpu = now(CLOCK_PROCESS_CPUTIME_ID) - cpu;
        if (level != NATIVE) {
            loop_check_free(&tx);
            loop_check_free(&rx);
            LOOP_CHECK(!rx.truncated && !rx.retries && !rx.rejected && !rx.ctx->count);
        }
        if (!round) continue;
#ifdef LAYER_PLAN
        if (level == PLAN)
            LOOP_CHECK(model_plan_take(&fixture.model, &fixture.plan, bytes) == P2P_AGAIN);
#endif
        qsort(latency, count, sizeof(*latency), compare);
        printf("B%u %u %u %u %u %u %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
               level, bytes, WARMUP, round, count, i, wall, cpu,
               latency[(count * 50 - 1) / 100], latency[(count * 99 - 1) / 100], latency[count - 1]);
    }
    if (level == NATIVE) {
        LOOP_CHECK(!close(sender) && !close(receiver));
    } else {
        loop_stop(&tx);
        loop_stop(&rx);
        loop_expect(&tx, P2P_EV_STOPPED, NULL, 0);
        loop_expect(&rx, P2P_EV_STOPPED, NULL, 0);
        p2p_destroy(tx.ctx);
        p2p_destroy(rx.ctx);
    }
}

int main(void)
{
    const uint16_t sizes[] = {64, 128, 256, 512, 1024, LOOP_MTU};
    unsigned i, level;
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
        for (level = 0; level < LEVELS; ++level) measure(level, sizes[i]);
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
