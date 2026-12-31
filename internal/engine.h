#ifndef P2P_INTERNAL_ENGINE_H
#define P2P_INTERNAL_ENGINE_H

#include "timer.h"

enum { ENGINE_EVENTS = 16, ENGINE_PAYLOAD = 2048, ENGINE_WATCHES = 8,
       ENGINE_TIMERS = 16 };

typedef struct {
    p2p_event_v1 header;
    unsigned char payload[ENGINE_PAYLOAD];
} engine_event;

struct p2p_engine {
    uint32_t state, head, count;
    engine_event events[ENGINE_EVENTS];
    pal_waitset *waitset;
    reactor_timers timers;
    reactor_timer_event deadlines[ENGINE_TIMERS];
    /* Internal adapters only: bounded nonblocking work, no recursive poll
     * or destroy. Waitset borrows handles; adapter owns and closes them. */
    /* One independent, owner-thread cleanup hook. No reentrancy. */
    void *teardown_arg;
    void (*teardown)(void *);
    void *adapter;
    p2p_rc (*ready)(p2p_t *, const pal_event *);
    p2p_rc (*expired)(p2p_t *, const reactor_timer_event *);
};

/* Copies header->payload_bytes. AGAIN leaves the FIFO unchanged. */
p2p_rc p2p_engine_publish(p2p_t *ctx, const p2p_event_v1 *header,
                          const void *payload);
void p2p_engine_loop_close(p2p_t *ctx);

/* One fixed allocation per instance; publish only fully initialized storage. */
p2p_t *p2p_engine_alloc(void);
void p2p_engine_free(p2p_t *ctx);

/* Owner thread only. Reserve a control event slot before stepping. Returns
 * the event type to publish for this transition, or 0 if nothing changed. */
uint32_t p2p_engine_step(p2p_t *ctx);

#endif
