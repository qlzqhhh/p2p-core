#ifndef P2P_INTERNAL_TIMER_H
#define P2P_INTERNAL_TIMER_H
#include "pal.h"

/* Experimental, single-owner, not SDK ABI. Zero-initialize the queue and
 * supply capacity slots lasting until shutdown. Discard queue before close. */
typedef struct {
    uint64_t deadline_ms, id, token;
} reactor_timer_event;

typedef struct {
    reactor_timer_event *slots;
    uint32_t capacity, count;
    uint64_t generation;
} reactor_timers;

/* Absolute monotonic milliseconds. IDs are unique within this queue. */
pal_rc reactor_timer_add(reactor_timers *q, uint64_t deadline_ms,
                         uint64_t token, uint64_t *id);
pal_rc reactor_timer_cancel(reactor_timers *q, uint64_t id);
/* Returns I/O count or error. Separately delivers at most one one-shot
 * event (id zero means none), earliest first, FIFO for equal deadlines. */
pal_rc reactor_timer_wait(reactor_timers *q, pal_waitset *w, pal_event *io,
                          uint32_t cap, int32_t ms, reactor_timer_event *due);
#endif
