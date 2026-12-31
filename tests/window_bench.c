#define _POSIX_C_SOURCE 200809L
#include "process_node.h"
#include "loopback_fixture.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MAX_WINDOW = 16, RUN_NS = 500000000, TIMEOUT_NS = 1000000000,
       MAX_SAMPLES = 300000 };
static uint64_t latency[MAX_SAMPLES];
static unsigned latency_count;
typedef struct {
    process_node echo;
    unsigned sent, echoed, done, pending;
    uint64_t started[MAX_WINDOW];
} stream;

typedef struct {
    process_node hub;
    stream peers[MODEL_PEERS];
    uint8_t data[PROCESS_PAYLOAD];
    unsigned size, tx_again, rx_again, refills;
} bench;

static int compare_latency(const void *a, const void *z)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)z;
    return (x > y) - (x < y);
}

static uint64_t now(void)
{
    struct timespec t;
    LOOP_CHECK(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static void route(process_node *n, unsigned id, uint16_t port)
{
    p2p_event_v1 e;
    uint32_t bytes = 0;
    LOOP_CHECK(process_node_route(n, id, 1, port) == P2P_OK);
    LOOP_CHECK(process_node_next(n, &e, NULL, NULL, &bytes) == P2P_OK);
    LOOP_CHECK(e.type == P2P_EV_CONNECTED && e.status == P2P_OK);
}

/* On AGAIN retain the same sequence, yield to the other nodes and retry. */
static bool send_frame(bench *b, process_node *n, unsigned id, uint8_t kind, unsigned seq)
{
    p2p_rc rc = process_node_send(n, id, kind, seq, b->data, b->size);
    if (rc == P2P_AGAIN) {
        active_data_plan *p = &process_node_peer(n, id)->plan;
        session_model *m = &n->table.session.model;
        ++b->tx_again;
        if (!m->plans[p->slot].remaining) {
            LOOP_CHECK(model_plan_refill(m, p) == P2P_OK);
            ++b->refills;
        }
        return false;
    }
    LOOP_CHECK(rc == P2P_OK);
    return true;
}

static bool read_frame(bench *b, process_node *n, uint8_t kind, process_meta *meta)
{
    uint8_t buf[PROCESS_PAYLOAD];
    uint32_t bytes = sizeof buf;
    p2p_event_v1 e;
    process_peer *p;
    p2p_rc rc = p2p_poll(n->ctx, 0);
    if (rc == P2P_AGAIN) ++b->rx_again;
    else LOOP_CHECK(rc == P2P_OK);
    LOOP_CHECK(!n->rejected);
    rc = process_node_next(n, &e, meta, buf, &bytes);
    if (rc == P2P_AGAIN) return false;
    LOOP_CHECK(rc == P2P_OK && e.type == P2P_EV_DATA && e.status == P2P_OK);
    p = process_node_peer(n, meta->association);
    LOOP_CHECK(p && e.session == p->plan.sid && e.path == p->plan.path.id);
    LOOP_CHECK(meta->generation == 1 && meta->kind == kind);
    LOOP_CHECK(bytes == b->size && e.payload_bytes == bytes && !memcmp(buf, b->data, bytes));
    return true;
}

static void run(unsigned count, unsigned window, unsigned size)
{
    bench b = {0};
    latency_count = 0;
    bool primed = false;
    unsigned i, outstanding = 0, peak = 0, total = 0;
    uint64_t start, elapsed, last_progress;
    double squares = 0;
    b.size = size;
    for (i = 0; i < size; ++i) b.data[i] = (uint8_t)(i + size);
    LOOP_CHECK(process_node_start(&b.hub) == P2P_OK);
    for (i = 0; i < count; ++i) {
        process_node *echo = &b.peers[i].echo;
        LOOP_CHECK(process_node_start(echo) == P2P_OK);
        route(&b.hub, i + 1, echo->active.addr.port);
        route(echo, i + 1, b.hub.active.addr.port);
    }
    start = last_progress = now();
    for (i = 0;; i = (i + 1) % count) {
        /* Prime all streams. Subsequently refill the previous turn's stream
         * before serving the next one, even when window == 1. */
        unsigned fill = primed ? (i + count - 1) % count : i;
        stream *s = &b.peers[fill];
        process_meta m;
        uint64_t t = now();
        if (t - start >= RUN_NS && !outstanding) break;
        if (t - last_progress >= TIMEOUT_NS || (s->sent > s->done &&
            t - s->started[s->done % window] >= TIMEOUT_NS)) {
            fprintf(stderr, "timeout peers=%u window=%u bytes=%u peer=%u sent=%u done=%u\n",
                    count, window, size, fill + 1, s->sent, s->done);
            exit(EXIT_FAILURE);
        }
        while (t - start < RUN_NS && s->sent - s->done < window) {
            if (!send_frame(&b, &b.hub, fill + 1, PROCESS_REQUEST, s->sent + 1)) break;
            s->started[s->sent++ % window] = t;
            if (++outstanding > peak) peak = outstanding;
        }
        if (i + 1 == count) primed = true;
        if (!primed) continue;
        s = &b.peers[i];
        if (!s->pending && read_frame(&b, &s->echo, PROCESS_REQUEST, &m)) {
            LOOP_CHECK(m.association == i + 1 && m.sequence == s->echoed + 1 && m.sequence <= s->sent);
            s->pending = m.sequence;
        }
        if (s->pending && send_frame(&b, &s->echo, i + 1, PROCESS_RESPONSE, s->pending)) {
            ++s->echoed;
            s->pending = 0;
        }
        if (read_frame(&b, &b.hub, PROCESS_RESPONSE, &m)) {
            /* Different peers may interleave; within one peer require strict FIFO. */
            LOOP_CHECK(m.association && m.association <= count);
            s = &b.peers[m.association - 1];
            LOOP_CHECK(m.sequence == s->done + 1 && m.sequence <= s->echoed);
            last_progress = now();
            LOOP_CHECK(last_progress - s->started[s->done % window] < TIMEOUT_NS);
            if (latency_count < MAX_SAMPLES)
                latency[latency_count++] = last_progress - s->started[s->done % window];
            ++s->done;
            --outstanding;
        }
    }
    elapsed = now() - start;
    qsort(latency, latency_count, sizeof latency[0], compare_latency);
    LOOP_CHECK(peak == count * window);
    for (i = 0; i < count; ++i) {
        stream *s = &b.peers[i];
        process_peer *a = process_node_peer(&b.hub, i + 1), *z = process_node_peer(&s->echo, i + 1);
        process_meta m;
        LOOP_CHECK(!read_frame(&b, &s->echo, PROCESS_REQUEST, &m));
        LOOP_CHECK(!read_frame(&b, &b.hub, PROCESS_RESPONSE, &m));
        LOOP_CHECK(s->done && s->done == s->sent && s->done == s->echoed && !s->pending);
        LOOP_CHECK(a->sent == s->done && a->received == s->done);
        LOOP_CHECK(z->sent == s->done && z->received == s->done);
        total += s->done;
        squares += (double)s->done * s->done;
        process_node_finish(&s->echo);
    }
    LOOP_CHECK(latency_count == total && latency_count > 0);
    process_node_finish(&b.hub);
    printf("peers=%u window_per_peer=%u bytes=%u peak=%u pairs=%u wall_ns=%" PRIu64
           " pairs/s=%.0f jain=%.9f p50_ns=%" PRIu64 " p99_ns=%" PRIu64
           " tx_again=%u rx_again=%u refills=%u timeouts=0 per_peer=",
           count, window, size, peak, total, elapsed, total * 1e9 / elapsed,
           (double)total * total / (count * squares), latency[latency_count / 2 - 1],
           latency[latency_count * 99 / 100 - 1], b.tx_again, b.rx_again, b.refills);
    for (i = 0; i < count; ++i) printf("%s%u", i ? "," : "", b.peers[i].done);
    puts("");
}

int main(void)
{
    unsigned count, i;
    const unsigned sizes[] = {64, 1200};
    puts("IPv4 loopback single-process single-thread requester_sockets=1 echo_sockets=peers");
    for (count = 1; count <= MODEL_PEERS; count *= 2)
        for (i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
            run(count, 1, sizes[i]);
            run(count, MAX_WINDOW, sizes[i]);
        }
    return 0;
}
