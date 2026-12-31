#include "process_frame.h"
#include <string.h>

enum { VERSION = 1 };

static void put_be(uint8_t *p, unsigned n, uint64_t value)
{
    while (n) {
        p[--n] = (uint8_t)value;
        value >>= 8;
    }
}

static uint64_t get_be(const uint8_t *p, unsigned n)
{
    uint64_t value = 0;
    while (n--) value = (value << 8) | *p++;
    return value;
}

static bool valid(const process_frame *f)
{
    return (f->kind == PROCESS_REQUEST || f->kind == PROCESS_RESPONSE) &&
           f->association && f->generation && f->length <= PROCESS_PAYLOAD;
}

size_t process_encode(uint8_t *dst, size_t capacity, const process_frame *f)
{
    if (!dst || !f || !valid(f) || (!f->payload && f->length) ||
        capacity < PROCESS_HEADER + f->length) return 0;

    return process_write(dst, f);
}

size_t process_write(uint8_t *dst, const process_frame *f)
{
    if (f->length) memmove(dst + PROCESS_HEADER, f->payload, f->length);
    dst[0] = VERSION;
    dst[1] = f->kind;
    put_be(dst + 2, 2, f->length);
    put_be(dst + 4, 8, f->association);
    put_be(dst + 12, 8, f->generation);
    put_be(dst + 20, 4, f->sequence);
    return PROCESS_HEADER + f->length;
}

bool process_decode(const uint8_t *src, size_t bytes, process_frame *out)
{
    process_frame f;
    if (!src || !out || bytes < PROCESS_HEADER || src[0] != VERSION) return false;
    f.kind = src[1];
    f.length = (size_t)get_be(src + 2, 2);
    f.association = get_be(src + 4, 8);
    f.generation = get_be(src + 12, 8);
    f.sequence = (uint32_t)get_be(src + 20, 4);
    if (!valid(&f) || bytes != PROCESS_HEADER + f.length) return false;
    f.payload = src + PROCESS_HEADER;
    *out = f;
    return true;
}

const process_local *process_resolve(const process_frame *frame,
                                     const process_binding *binding,
                                     const process_local *active)
{
    if (!frame || !binding || !active || !valid(frame) ||
        frame->association != binding->association ||
        frame->generation != binding->generation ||
        !active->sid || !active->path || !active->generation ||
        active->sid != binding->local.sid || active->path != binding->local.path ||
        active->generation != binding->local.generation) return NULL;
    return &binding->local;
}
