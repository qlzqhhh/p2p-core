#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) {     fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static unsigned live, fail_at;
void *__real_calloc(size_t, size_t);
void __real_free(void *);
void *__wrap_calloc(size_t n, size_t size)
{
    void *ptr;
    if (fail_at && !--fail_at) return NULL;
    ptr = __real_calloc(n, size);
    if (ptr) ++live;
    return ptr;
}
void __wrap_free(void *ptr)
{
    if (ptr) --live;
    __real_free(ptr);
}

#if P2P_ENGINE_WAIT
static void expect(p2p_t *ctx, uint32_t type, p2p_rc status)
{
    p2p_event_v1 e;
    uint32_t bytes = 0;
    CHECK(p2p_next_event_v1(ctx, &e, NULL, &bytes) == P2P_OK);
    CHECK(e.type == type && e.status == status && !bytes && !e.payload_bytes);
}

static void fifo(p2p_t *a)
{
    p2p_event_v1 e = {0}, out;
    unsigned char data[ENGINE_PAYLOAD] = {0}, buf[ENGINE_PAYLOAD];
    uint32_t n, i;
    e.type = P2P_EV_DATA;
    e.session = 99;
    e.payload_bytes = sizeof(data) + 1;
    CHECK(p2p_engine_publish(a, &e, data) == P2P_TOO_LARGE);
    e.payload_bytes--;
    CHECK(p2p_engine_publish(a, &e, NULL) == P2P_INVALID);
    for (i = 0; i < ENGINE_EVENTS - 1; ++i) {
        memset(data, (int)i, sizeof data);
        e.channel = i;
        CHECK(p2p_engine_publish(a, &e, data) == P2P_OK);
    }
    CHECK(p2p_engine_publish(a, &e, data) == P2P_AGAIN);
    CHECK(p2p_poll(a, -1) == P2P_OK);
    n = 0;
    CHECK(p2p_next_event_v1(a, &out, NULL, &n) == P2P_SHORT_BUFFER);
    CHECK(n == sizeof buf && out.session == 99 && !out.channel);
    CHECK(p2p_next_event_v1(a, &out, NULL, &n) == P2P_INVALID);
    memset(buf, 42, sizeof buf);
    --n;
    CHECK(p2p_next_event_v1(a, &out, buf, &n) == P2P_SHORT_BUFFER);
    CHECK(n == sizeof buf && !out.channel && buf[0] == 42);
    CHECK(p2p_stop(a) == P2P_OK && p2p_stop(a) == P2P_OK);
    CHECK(p2p_poll(a, -1) == P2P_OK && a->state == P2P_STOPPED);
    CHECK(!a->waitset && !a->timers.count && p2p_stop(a) == P2P_OK);
    CHECK(p2p_engine_publish(a, &e, data) == P2P_STATE);
    for (i = 0; i < ENGINE_EVENTS - 1; ++i) {
        CHECK(p2p_next_event_v1(a, &out, buf, &n) == P2P_OK);
        CHECK(out.channel == i && out.type == P2P_EV_DATA && n == sizeof buf);
        memset(data, (int)i, sizeof data);
        CHECK(!memcmp(data, buf, n));
    }
    expect(a, P2P_EV_STOPPED, P2P_OK);
    CHECK(p2p_poll(a, 0) == P2P_STATE);
    CHECK(p2p_next_event_v1(a, &out, buf, &n) == P2P_AGAIN);
}

static void session_reserve(p2p_t *ctx)
{
    p2p_event_v1 e = {0}, out;
    uint32_t i, head, n = 0;
    e.type = P2P_EV_WRITABLE;
    for (i = 0; i < ENGINE_EVENTS - 2; ++i) {
        e.session = i + 1;
        CHECK(p2p_engine_publish(ctx, &e, NULL) == P2P_OK);
    }
    e.session = 99;
    e.type = P2P_EV_CONNECTED;
    CHECK(p2p_engine_publish(ctx, &e, NULL) == P2P_OK);
    head = ctx->head;
    e.type = P2P_EV_CLOSED;
    CHECK(p2p_engine_publish(ctx, &e, NULL) == P2P_AGAIN);
    CHECK(ctx->head == head && ctx->count == ENGINE_EVENTS - 1);

    /* Free one ordinary slot, retry across ring wrap, keep STOPPED reserved. */
    CHECK(p2p_next_event_v1(ctx, &out, NULL, &n) == P2P_OK);
    CHECK(out.type == P2P_EV_WRITABLE && out.session == 1);
    CHECK(p2p_engine_publish(ctx, &e, NULL) == P2P_OK);
    CHECK(ctx->count == ENGINE_EVENTS - 1);
    CHECK(p2p_stop(ctx) == P2P_OK && p2p_poll(ctx, 0) == P2P_OK);
    CHECK(ctx->count == ENGINE_EVENTS);
    for (i = 1; i < ENGINE_EVENTS - 2; ++i) {
        CHECK(p2p_next_event_v1(ctx, &out, NULL, &n) == P2P_OK);
        CHECK(out.type == P2P_EV_WRITABLE && out.session == i + 1);
    }
    CHECK(p2p_next_event_v1(ctx, &out, NULL, &n) == P2P_OK);
    CHECK(out.type == P2P_EV_CONNECTED && out.session == 99);
    CHECK(p2p_next_event_v1(ctx, &out, NULL, &n) == P2P_OK);
    CHECK(out.type == P2P_EV_CLOSED && out.session == 99);
    expect(ctx, P2P_EV_STOPPED, P2P_OK);
    CHECK(p2p_next_event_v1(ctx, &out, NULL, &n) == P2P_AGAIN);
}

static uint64_t now(void)
{
    uint64_t t;
    CHECK(pal_monotonic_ms(&t) == P2P_OK);
    return t;
}

static p2p_rc expired(p2p_t *ctx, const reactor_timer_event *due)
{
    unsigned *counter = ctx->adapter;
    CHECK(due->token == 11 && due->deadline_ms <= now());
    ++*counter;
    return P2P_OK;
}

static p2p_rc ready(p2p_t *ctx, const pal_event *ev)
{
    p2p_event_v1 e = {0};
    CHECK(ev->token == 22 && (ev->events & PAL_READ));
    CHECK(*(unsigned *)ctx->adapter == 2);
    e.type = P2P_EV_WRITABLE;
    return p2p_engine_publish(ctx, &e, NULL);
}

static void capacity(p2p_t *ctx)
{
    uint64_t ids[ENGINE_TIMERS], extra = 0;
    int fds[ENGINE_WATCHES + 1][2];
    unsigned i;
    CHECK(ctx->timers.capacity == ENGINE_TIMERS);
    for (i = 0; i < ENGINE_TIMERS; ++i)
        CHECK(reactor_timer_add(&ctx->timers, UINT64_MAX, i, &ids[i]) == P2P_OK);
    CHECK(reactor_timer_add(&ctx->timers, 0, 0, &extra) == P2P_LIMIT && !extra);
    for (i = 0; i < ENGINE_TIMERS; ++i)
        CHECK(reactor_timer_cancel(&ctx->timers, ids[i]) == P2P_OK);
    for (i = 0; i <= ENGINE_WATCHES; ++i) {
        CHECK(pipe(fds[i]) == 0);
        CHECK(pal_watch_add(ctx->waitset, fds[i][0], PAL_READ, i + 1) ==
              (i == ENGINE_WATCHES ? P2P_LIMIT : P2P_OK));
    }
    CHECK(pal_watch_del(ctx->waitset, fds[0][0]) == P2P_OK);
    CHECK(pal_watch_add(ctx->waitset, fds[ENGINE_WATCHES][0], PAL_READ, 1) == P2P_OK);
    for (i = 0; i <= ENGINE_WATCHES; ++i) {
        if (i) CHECK(pal_watch_del(ctx->waitset, fds[i][0]) == P2P_OK);
        CHECK(close(fds[i][0]) == 0 && close(fds[i][1]) == 0);
    }
}

static void waits(p2p_t *ctx)
{
    unsigned count = 0;
    int fds[2];
    uint64_t id, start = now();
    CHECK(p2p_poll(ctx, 0) == P2P_OK);
    CHECK(p2p_poll(ctx, 20) == P2P_OK && now() - start >= 20);
    ctx->adapter = &count;
    ctx->expired = expired;
    start = now();
    CHECK(reactor_timer_add(&ctx->timers, start + 15, 11, &id) == P2P_OK);
    CHECK(p2p_poll(ctx, 2000) == P2P_OK && count == 1 && now() - start < 1500);
    CHECK(pipe(fds) == 0 && write(fds[1], "x", 1) == 1);
    CHECK(pal_watch_add(ctx->waitset, fds[0], PAL_READ, 22) == P2P_OK);
    ctx->ready = ready;
    CHECK(reactor_timer_add(&ctx->timers, now(), 11, &id) == P2P_OK);
    CHECK(p2p_poll(ctx, -1) == P2P_OK && count == 2);
    CHECK(pal_watch_del(ctx->waitset, fds[0]) == P2P_OK);
    CHECK(close(fds[0]) == 0 && close(fds[1]) == 0);
    CHECK(reactor_timer_add(&ctx->timers, now(), 11, &id) == P2P_OK);
    CHECK(p2p_poll(ctx, -1) == P2P_OK && count == 3);
    expect(ctx, P2P_EV_WRITABLE, P2P_OK);
    CHECK(reactor_timer_add(&ctx->timers, now()+10, 11, &id) == P2P_OK);
    CHECK(p2p_poll(ctx, -1) == P2P_OK && count == 4);
    ctx->adapter = NULL;
    ctx->ready = NULL;
    ctx->expired = NULL;
    CHECK(reactor_timer_add(&ctx->timers, UINT64_MAX, 0, &id) == P2P_OK);
}
#endif

int main(void)
{
    p2p_t *a;
    p2p_event_v1 out;
    uint32_t n = 0;
    alarm(8);
    CHECK(p2p_create(P2P_ABI_V1, &a) == P2P_OK);
    CHECK(p2p_poll(NULL, 0) == P2P_INVALID && p2p_poll(a, -2) == P2P_INVALID);
    CHECK(p2p_next_event_v1(NULL, &out, NULL, &n) == P2P_INVALID);
    CHECK(p2p_next_event_v1(a, NULL, NULL, &n) == P2P_INVALID);
    CHECK(p2p_next_event_v1(a, &out, NULL, NULL) == P2P_INVALID);
    CHECK(p2p_next_event_v1(a, &out, NULL, &n) == P2P_AGAIN);
#if P2P_ENGINE_WAIT
    p2p_t *b;
    unsigned i;
    CHECK(p2p_poll(a, 0) == P2P_STATE);
    CHECK(p2p_create(P2P_ABI_V1, &b) == P2P_OK);
    CHECK(p2p_start(a) == P2P_OK && p2p_start(b) == P2P_OK);
    CHECK(p2p_poll(a, -1) == P2P_OK && a->state == P2P_RUNNING);
    CHECK(p2p_next_event_v1(b, &out, NULL, &n) == P2P_AGAIN);
    CHECK(p2p_poll(b, 0) == P2P_OK && b->waitset != a->waitset);
    expect(a, P2P_EV_STARTED, P2P_OK);
    capacity(a);
    waits(a);
    fifo(a);
    p2p_destroy(a);
    expect(b, P2P_EV_STARTED, P2P_OK);
    session_reserve(b);
    p2p_destroy(b);
    CHECK(!live);
    for (i = 0; i <= 4; ++i) {
        CHECK(p2p_create(P2P_ABI_V1, &a) == P2P_OK);
        CHECK(p2p_start(a) == P2P_OK);
        if (!i) CHECK(p2p_stop(a) == P2P_OK);
        fail_at = i;
        CHECK(p2p_poll(a, -1) == P2P_OK);
        if (i) expect(a, P2P_EV_ERROR, P2P_NOMEM);
        expect(a, P2P_EV_STOPPED, P2P_OK);
        CHECK(p2p_next_event_v1(a, &out, NULL, &n) == P2P_AGAIN);
        p2p_destroy(a);
        CHECK(!live);
    }
    puts("PASS Engine poll: FIFO, backpressure, deadlines, readiness, isolation, terminal reserve, teardown");
#else
    CHECK(p2p_start(a) == P2P_OK && p2p_poll(a, 0) == P2P_UNSUPPORTED);
    p2p_destroy(a);
    CHECK(!live);
    puts("PASS Engine poll: unsupported without backend");
#endif
    return 0;
}
