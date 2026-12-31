#ifndef TEST_PROCESS_FRAME_H
#define TEST_PROCESS_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PROCESS_REQUEST = 1, PROCESS_RESPONSE = 2,
    PROCESS_HEADER = 24, PROCESS_PAYLOAD = 1200,
    PROCESS_MAX_FRAME = PROCESS_HEADER + PROCESS_PAYLOAD
};

typedef struct {
    uint64_t association, generation;
    uint32_t sequence;
    uint8_t kind;
    const uint8_t *payload;
    size_t length;
} process_frame;

/* Returns bytes written, or zero without modifying dst. */
size_t process_encode(uint8_t *dst, size_t capacity, const process_frame *frame);
/* Planned TX only: validated frame, PROCESS_HEADER + length bytes available. */
size_t process_write(uint8_t *dst, const process_frame *frame);
/* Format only. Success borrows src; failure leaves out unchanged. */
bool process_decode(const uint8_t *src, size_t bytes, process_frame *out);

/* Local handles never appear on the wire. */
typedef struct {
    uint64_t sid, path, generation;
} process_local;

typedef struct {
    uint64_t association, generation; /* shared wire values */
    process_local local;
} process_binding;

/* For a decoded frame and source-checked binding, return the borrowed local
 * destination only if it still matches the current active selection. */
const process_local *process_resolve(const process_frame *frame,
                                     const process_binding *binding,
                                     const process_local *active);

#endif
