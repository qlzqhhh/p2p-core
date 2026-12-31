#include "process_frame.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t vector[] = {
    1, 1, 0, 2, 0x81, 2, 3, 4, 5, 6, 7, 8,
    9, 10, 11, 12, 13, 14, 15, 16, 0xff, 18, 19, 20, 0, 255
};

static void reject_decode(const uint8_t *src, size_t n);
static void reject_encode(const process_frame *f, size_t capacity);

static void boundaries(void)
{
    uint8_t buf[PROCESS_MAX_FRAME + 1] = {0};
    process_frame f = { .association = UINT64_C(0x8102030405060708),
        .generation = UINT64_C(0x090a0b0c0d0e0f10), .sequence = 0xff121314,
        .kind = PROCESS_REQUEST, .payload = vector + PROCESS_HEADER, .length = 2 };
    process_frame got = {0};
    size_t i;
    reject_encode(&f, sizeof vector - 1);
    assert(process_encode(buf, sizeof vector, &f) == sizeof vector);
    assert(!memcmp(buf, vector, sizeof vector));
    assert(process_decode(buf, sizeof vector, &got));
    assert(got.association == f.association && got.generation == f.generation &&
           got.sequence == f.sequence && got.kind == f.kind && got.length == 2);
    for (i = 0; i < sizeof vector; ++i) reject_decode(buf, i);
    reject_decode(buf, sizeof vector + 1);
    buf[0] = 2;
    reject_decode(buf, sizeof vector);
    buf[0] = 1;
    buf[1] = 3;
    reject_decode(buf, sizeof vector);
    buf[1] = 1;
    buf[2] = 4;
    buf[3] = 0xb1; /* 1201, even with a matching datagram length */
    reject_decode(buf, sizeof buf);
    f.length = PROCESS_PAYLOAD + 1;
    assert(!process_encode(buf, sizeof buf, &f));
    f.length = 0;
    f.association = 0;
    assert(!process_encode(buf, sizeof buf, &f));
    f.association = 1;
    f.generation = 0;
    assert(!process_encode(buf, sizeof buf, &f));
}

static void reject_decode(const uint8_t *src, size_t n)
{
    process_frame out = { 7, 8, 9, PROCESS_RESPONSE, vector, 1 };
    uint8_t before[sizeof out];
    memcpy(before, &out, sizeof out);
    assert(!process_decode(src, n, &out));
    assert(!memcmp(before, &out, sizeof out));
}

static void reject_encode(const process_frame *f, size_t capacity)
{
    uint8_t dst[PROCESS_MAX_FRAME + 1], before[sizeof dst];
    memset(dst, 0xa5, sizeof dst);
    memcpy(before, dst, sizeof dst);
    assert(!process_encode(dst, capacity, f));
    assert(!memcmp(before, dst, sizeof dst));
}

static void response_vector(void)
{
    static const uint8_t empty[] = {
        1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
        0xfe, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0
    };
    uint8_t buf[sizeof empty];
    process_frame f = { 1, UINT64_C(0xfe02030405060708), 0, PROCESS_RESPONSE, NULL, 0 };
    process_frame got;
    assert(process_encode(buf, sizeof buf, &f) == sizeof empty);
    assert(!memcmp(buf, empty, sizeof empty));
    assert(process_decode(empty, sizeof empty, &got));
    assert(got.kind == PROCESS_RESPONSE && !got.length && !got.sequence &&
           got.association == 1 && got.generation == f.generation);
    assert(!process_decode(empty, sizeof empty, NULL));
    reject_decode(NULL, sizeof empty);
    memset(buf + 4, 0, 8);
    reject_decode(buf, sizeof buf);
    memcpy(buf, empty, sizeof buf);
    memset(buf + 12, 0, 8);
    reject_decode(buf, sizeof buf);
    assert(!process_encode(NULL, sizeof buf, &f));
    reject_encode(NULL, sizeof buf);
    f.kind = 0;
    reject_encode(&f, sizeof buf);
    f.kind = PROCESS_RESPONSE;
    f.length = 1;
    reject_encode(&f, PROCESS_MAX_FRAME);
    f.payload = vector;
    f.length = SIZE_MAX;
    reject_encode(&f, PROCESS_MAX_FRAME);
}

static void exchange(process_binding a, process_binding b, const uint8_t *data, size_t len)
{
    uint8_t buf[PROCESS_MAX_FRAME];
    process_frame request = { a.association, a.generation, 42, PROCESS_REQUEST, data, len };
    process_frame f;
    process_local active = b.local;
    const process_local *dest;
    size_t n = process_encode(buf, sizeof buf, &request);
    assert(n == PROCESS_HEADER + len);
    assert(process_decode(buf, n, &f) && f.kind == PROCESS_REQUEST);
    dest = process_resolve(&f, &b, &active);
    assert(dest && dest->sid == b.local.sid && dest->path == b.local.path &&
           dest->generation == b.local.generation && dest->generation != f.generation);
    assert(f.payload == buf + PROCESS_HEADER && f.length == len);
    assert(!len || !memcmp(data, f.payload, len));
    ++active.sid;
    assert(!process_resolve(&f, &b, &active));
    active = b.local;
    ++active.path;
    assert(!process_resolve(&f, &b, &active));
    active = b.local;
    ++active.generation; /* same path selected again, stale local binding */
    assert(!process_resolve(&f, &b, &active));
    f.kind = PROCESS_RESPONSE;
    assert(process_encode(buf, n, &f) == n);
    assert(process_decode(buf, n, &f) && f.kind == PROCESS_RESPONSE);
    dest = process_resolve(&f, &a, &a.local);
    assert(dest && dest->sid == a.local.sid && dest->path == a.local.path &&
           dest->generation == a.local.generation);
    assert(f.sequence == request.sequence && f.length == len);
    assert(!len || !memcmp(data, f.payload, len));
    ++a.generation;
    assert(!process_resolve(&f, &a, &a.local));
    ++b.association;
    assert(!process_resolve(&f, &b, &b.local));
}

int main(void)
{
    process_binding a = { 71, 2, { 11, 12, 13 } }, b = { 71, 2, { 21, 22, 23 } };
    uint8_t data[PROCESS_PAYLOAD];
    size_t i;
    for (i = 0; i < sizeof data; ++i) data[i] = (uint8_t)i;
    boundaries();
    response_vector();
    exchange(a, b, NULL, 0);
    exchange(b, a, data, sizeof data);
    puts("process-frame: PASS");
    return 0;
}
