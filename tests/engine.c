#include "engine.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

static unsigned attempts, released;
static int fail_alloc;
void *__real_calloc(size_t count, size_t size);
void __real_free(void *ptr);

void *__wrap_calloc(size_t count, size_t size)
{
    CHECK(count == 1 && size == sizeof(p2p_t));
    ++attempts;
    return fail_alloc ? NULL : __real_calloc(count, size);
}

void __wrap_free(void *ptr)
{
    if (ptr)
        ++released;
    __real_free(ptr);
}

static void expect(p2p_t *ctx, uint32_t expected)
{
    uint32_t state = 0;
    CHECK(p2p_state(ctx, &state) == P2P_OK && state == expected);
}

int main(void)
{
    uint32_t state = 99;
    p2p_t *a, *b, *bad;
    unsigned i;
    CHECK(p2p_create(P2P_ABI_V1, NULL) == P2P_INVALID);
    CHECK(p2p_state(NULL, &state) == P2P_INVALID && state == 99);
    CHECK(p2p_start(NULL) == P2P_INVALID && p2p_stop(NULL) == P2P_INVALID);
    p2p_destroy(NULL);
    CHECK(p2p_create(P2P_ABI_V1, &a) == P2P_OK && a);
    CHECK(p2p_state(a, NULL) == P2P_INVALID);
    bad = a;
    CHECK(p2p_create(0, &bad) == P2P_ABI_MISMATCH && !bad);
    bad = a;
    CHECK(p2p_create(0x20000u, &bad) == P2P_ABI_MISMATCH && !bad);
    bad = a;
    CHECK(p2p_create(P2P_ABI_V1 + 1, &bad) == P2P_ABI_MISMATCH && !bad);
    CHECK(attempts == 1);
    fail_alloc = 1;
    bad = a;
    CHECK(p2p_create(P2P_ABI_V1, &bad) == P2P_NOMEM && !bad);
    fail_alloc = 0;
    CHECK(p2p_create(P2P_ABI_V1, &b) == P2P_OK && b && b != a);
    CHECK(p2p_stop(a) == P2P_STATE && !p2p_engine_step(a));
    expect(a, P2P_NEW);
    CHECK(p2p_start(a) == P2P_OK && p2p_start(a) == P2P_STATE);
    expect(a, P2P_STARTING);
    expect(b, P2P_NEW);
    CHECK(p2p_engine_step(a) == P2P_EV_STARTED && !p2p_engine_step(a));
    CHECK(p2p_start(a) == P2P_STATE);
    CHECK(p2p_start(b) == P2P_OK && p2p_stop(b) == P2P_OK);
    expect(b, P2P_STOPPING);
    CHECK(p2p_engine_step(b) == P2P_EV_STOPPED && !p2p_engine_step(b));
    p2p_destroy(b);
    expect(a, P2P_RUNNING);
    CHECK(p2p_stop(a) == P2P_OK && p2p_stop(a) == P2P_OK);
    CHECK(p2p_start(a) == P2P_STATE);
    expect(a, P2P_STOPPING);
    CHECK(p2p_engine_step(a) == P2P_EV_STOPPED);
    CHECK(p2p_stop(a) == P2P_OK && !p2p_engine_step(a));
    CHECK(p2p_start(a) == P2P_STATE);
    expect(a, P2P_STOPPED);
    p2p_destroy(a);
    CHECK(attempts == 3 && released == 2);

    /* Forced teardown at each nonterminal state. */
    for (i = 0; i < 256; ++i) {
        CHECK(p2p_create(P2P_ABI_V1, &a) == P2P_OK);
        if (i % 4 >= 1) CHECK(p2p_start(a) == P2P_OK);
        if (i % 4 >= 2) CHECK(p2p_engine_step(a) == P2P_EV_STARTED);
        if (i % 4 == 3) CHECK(p2p_stop(a) == P2P_OK);
        p2p_destroy(a);
    }
    CHECK(attempts == 259 && released == 258);
    printf("PASS Engine: ABI, allocation failure, transitions, cancellation, isolation, teardown; %zu bytes per instance\n", sizeof(p2p_t));
    return 0;
}
