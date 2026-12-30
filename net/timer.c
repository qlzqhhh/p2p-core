#include "../internal/timer.h"
#include <string.h>

static int valid(const reactor_timers *q)
{
    return q && q->slots && q->capacity && q->count <= q->capacity;
}

/* Descending deadlines keep the oldest minimum at the end. */
pal_rc reactor_timer_add(reactor_timers *q, uint64_t deadline_ms,
                         uint64_t token, uint64_t *id)
{
    uint32_t i;
    if (!valid(q) || !id) return P2P_INVALID;
    if (q->count == q->capacity || q->generation == UINT64_MAX) return P2P_LIMIT;
    i = q->count++;
    while (i && q->slots[i-1].deadline_ms <= deadline_ms) {
        q->slots[i] = q->slots[i-1];
        --i;
    }
    *id = ++q->generation;
    q->slots[i] = (reactor_timer_event){deadline_ms, *id, token};
    return P2P_OK;
}

pal_rc reactor_timer_cancel(reactor_timers *q, uint64_t id)
{
    uint32_t i;
    if (!valid(q) || !id) return P2P_INVALID;
    for (i = 0; i < q->count; ++i) {
        if (q->slots[i].id != id) continue;
        --q->count;
        memmove(q->slots+i, q->slots+i+1, (q->count-i)*sizeof(*q->slots));
        return P2P_OK;
    }
    return P2P_NOT_FOUND;
}

pal_rc reactor_timer_wait(reactor_timers *q, pal_waitset *w, pal_event *io,
                          uint32_t cap, int32_t ms, reactor_timer_event *due)
{
    uint64_t start, now, elapsed, left;
    const reactor_timer_event *next;
    int32_t wait;
    pal_rc rc;
    if (!valid(q) || !w || !io || !cap || !due || ms < -1) return P2P_INVALID;
    *due = (reactor_timer_event){0};
    next = q->count ? &q->slots[q->count-1] : NULL;
    if (pal_monotonic_ms(&start)) return P2P_IO;
    now = start;
    for (;;) {
        elapsed = now - start;
        wait = ms;
        if (ms >= 0) wait = elapsed >= (uint64_t)ms ? 0 : ms - (int32_t)elapsed;
        if (next) {
            left = next->deadline_ms > now ? next->deadline_ms - now : 0;
            if (left > INT32_MAX) left = INT32_MAX;
            if (wait < 0 || left < (uint64_t)wait) wait = (int32_t)left;
        }
        rc = pal_wait_once(w, io, cap, wait);
        if (rc < 0 && rc != PAL_INTR) return rc;
        if (pal_monotonic_ms(&now)) return P2P_IO;
        if (next && next->deadline_ms <= now) {
            *due = *next;
            --q->count;
            return rc == PAL_INTR ? 0 : rc;
        }
        if (rc > 0) return rc;
        if (ms >= 0 && now - start >= (uint64_t)ms) return 0;
        /* Retry interruptions and long deadlines against the original budget. */
    }
}
