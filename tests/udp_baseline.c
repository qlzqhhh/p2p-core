/* Standalone POSIX experiment, not part of the SDK. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { MAX_BYTES = 1400, MAX_COUNT = 1000000, WARMUP = 100 };

static unsigned number(const char *s, unsigned limit)
{
    char *end;
    unsigned long n;
    if (*s < '0' || *s > '9') return 0;
    n = strtoul(s, &end, 10);
    return *end || n > limit ? 0 : (unsigned)n;
}

static int endpoint(struct sockaddr_in *addr)
{
    socklen_t len = sizeof *addr;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    memset(addr, 0, sizeof *addr);
    addr->sin_family = AF_INET;
    addr->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0 ||
        bind(fd, (struct sockaddr *)addr, len) ||
        getsockname(fd, (struct sockaddr *)addr, &len)) {
        close(fd);
        return -1;
    }
    return fd;
}

static ssize_t transfer(int fd, unsigned char *buf, size_t len, short event)
{
    struct pollfd p = {fd, event, 0};
    for (;;) {
        ssize_t n = event == POLLIN ? recv(fd, buf, len, 0) : send(fd, buf, len, 0);
        if (n >= 0) return n;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (poll(&p, 1, 1000) != 1 || !(p.revents & event)) return -1;
    }
}

#ifdef UDP_METRICS
/* Experiment only. Reuse storage across rounds; sort outside timing. */
static uint64_t latency[MAX_COUNT];

static int compare_ns(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static unsigned nearest_rank(unsigned count, unsigned percent)
{
    return (count * percent - 1) / 100; /* zero-based; count <= MAX_COUNT */
}

static int64_t elapsed(struct timespec a, struct timespec b)
{
    return (int64_t)(b.tv_sec - a.tv_sec) * 1000000000 + (b.tv_nsec - a.tv_nsec);
}
#endif

/* One datagram in flight. Include payload verification in the timed loop. */
static int measure(int tx, int rx, unsigned bytes, unsigned count)
{
    unsigned char out[MAX_BYTES], in[MAX_BYTES + 1];
    struct timespec start, end;
    double rates[3], tmp;
    unsigned i, round;
    uint32_t seq = 0;
    memset(out, 0xa5, bytes);
    for (round = 0; round <= 3; ++round) {
        unsigned packets = round ? count : WARMUP;
        double seconds;
#ifdef UDP_METRICS
        struct timespec cpu_start, cpu_end, before, after;
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_start)) return -1;
#endif
        if (clock_gettime(CLOCK_MONOTONIC, &start)) return -1;
        for (i = 0; i < packets; ++i) {
            ++seq;
            memcpy(out, &seq, bytes < sizeof seq ? bytes : sizeof seq);
#ifdef UDP_METRICS
            if (clock_gettime(CLOCK_MONOTONIC, &before)) return -1;
#endif
            if (transfer(tx, out, bytes, POLLOUT) != (ssize_t)bytes ||
                transfer(rx, in, bytes + 1, POLLIN) != (ssize_t)bytes) return -1;
#ifdef UDP_METRICS
            if (clock_gettime(CLOCK_MONOTONIC, &after)) return -1;
            latency[i] = elapsed(before, after);
#endif
            if (memcmp(out, in, bytes)) return -1;
        }
        if (clock_gettime(CLOCK_MONOTONIC, &end)) return -1;
        if (!round) continue;
        seconds = (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) * 1e-9;
        if (seconds <= 0) return -1;
        rates[round - 1] = packets / seconds;
#ifdef UDP_METRICS
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_end)) return -1;
        {
            int64_t cpu = elapsed(cpu_start, cpu_end), wall = elapsed(start, end);
            double pps = rates[round - 1];
            if (cpu < 0) return -1;
            qsort(latency, packets, sizeof *latency, compare_ns);
            /* Nearest rank: ceil(0.99 * packets) - 1. */
            if (printf("round=%u received=%u wall_ns=%lld cpu_ns=%lld "
                       "pps=%.6f mbps=%.6f cpu_pct=%.6f cpu_ns_per_packet=%.6f "
                       "p50_ns=%llu p99_ns=%llu max_ns=%llu\n",
                       round, packets, (long long)wall, (long long)cpu,
                       pps, pps * bytes * 8e-6, cpu * 100.0 / wall, (double)cpu / packets,
                       (unsigned long long)latency[nearest_rank(packets, 50)],
                       (unsigned long long)latency[nearest_rank(packets, 99)],
                       (unsigned long long)latency[packets - 1]) < 0) return -1;
        }
#endif
    }
    for (i = 1; i < 3; ++i) {
        unsigned j = i;
        tmp = rates[i];
        while (j && rates[j - 1] > tmp) {
            rates[j] = rates[j - 1];
            --j;
        }
        rates[j] = tmp;
    }
    return printf("bytes=%u rounds=3 sent=%u received=%u median_pps=%.3f "
                  "median_mbps=%.6f min_pps=%.3f max_pps=%.3f\n",
                  bytes, 3 * count, 3 * count, rates[1], rates[1] * bytes * 8e-6,
                  rates[0], rates[2]) < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
    struct sockaddr_in a, b;
    unsigned bytes = argc > 1 ? number(argv[1], MAX_BYTES) : 1200;
    unsigned count = argc > 2 ? number(argv[2], MAX_COUNT) : 10000;
    int tx, rx, status = 1;
#ifdef UDP_REPORT_TEST
    if (nearest_rank(1, 99) != 0 || nearest_rank(100, 50) != 49 ||
        nearest_rank(101, 50) != 50 || nearest_rank(100, 99) != 98 ||
        nearest_rank(101, 99) != 99 || nearest_rank(MAX_COUNT, 99) != 989999)
        return 1;
#endif
    if (argc > 3 || !bytes || !count) {
        fputs("invalid or over limit: udp_baseline [bytes:1..1400 [packets:1..1000000]]\n", stderr);
        return 2;
    }
    tx = endpoint(&a);
    rx = endpoint(&b);
    if (tx >= 0 && rx >= 0 &&
        !connect(tx, (struct sockaddr *)&b, sizeof b) &&
        !connect(rx, (struct sockaddr *)&a, sizeof a) &&
        !measure(tx, rx, bytes, count)) status = 0;
    if (tx >= 0 && close(tx)) status = 1;
    if (rx >= 0 && close(rx)) status = 1;
    if (status) fputs("UDP baseline failed\n", stderr);
    return status;
}
