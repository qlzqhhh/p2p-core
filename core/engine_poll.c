#include "../internal/engine.h"
#include <string.h>

/* Lifecycle transitions own the last slot. STARTED or startup ERROR is
 * always inserted into an empty queue, STOPPED is always the final entry. */
static void append(p2p_t *ctx, const p2p_event_v1 *header, const void *payload)
{
    engine_event *e = &ctx->events[(ctx->head + ctx->count) % ENGINE_EVENTS];
    e->header = *header;
    if (payload && header->payload_bytes)
        memcpy(e->payload, payload, header->payload_bytes);
    ++ctx->count;
}

p2p_rc p2p_engine_publish(p2p_t *ctx, const p2p_event_v1 *header,
                          const void *payload)
{
    if (!ctx || !header || !header->type || header->type == P2P_EV_STARTED ||
        header->type == P2P_EV_STOPPED || (!payload && header->payload_bytes))
        return P2P_INVALID;
    if (header->payload_bytes > ENGINE_PAYLOAD) return P2P_TOO_LARGE;
    if (ctx->state != P2P_RUNNING) return P2P_STATE;
    if (ctx->count >= ENGINE_EVENT_LIMIT) return P2P_AGAIN;
    append(ctx, header, payload);
    return P2P_OK;
}

P2P_API p2p_rc P2P_CALL p2p_next_event_v1(p2p_t *ctx, p2p_event_v1 *out,
                                          void *payload, uint32_t *bytes)
{
    const engine_event *e;
    uint32_t capacity;
    if (!ctx || !out || !bytes || (!payload && *bytes)) return P2P_INVALID;
    if (!ctx->count) return P2P_AGAIN;
    e = &ctx->events[ctx->head];
    capacity = *bytes;
    *out = e->header;
    *bytes = out->payload_bytes;
    if (*bytes > capacity) return P2P_SHORT_BUFFER;
    if (*bytes) memcpy(payload, e->payload, *bytes);
    ctx->head = (ctx->head + 1) % ENGINE_EVENTS;
    --ctx->count;
    return P2P_OK;
}

void p2p_engine_loop_close(p2p_t *ctx)
{
#if P2P_ENGINE_WAIT
    ctx->timers = (reactor_timers){0};
    pal_wait_destroy(ctx->waitset);
    ctx->waitset = NULL;
#else
    (void)ctx;
#endif
}

#if P2P_ENGINE_WAIT
static void transition(p2p_t *ctx)
{
    p2p_event_v1 event = {0};
    if (ctx->state == P2P_STARTING) {
        ctx->waitset = pal_wait_create(ENGINE_WATCHES);
        if (!ctx->waitset) {
            event.type = P2P_EV_ERROR;
            event.status = P2P_NOMEM;
            append(ctx, &event, NULL);
            ctx->state = P2P_STOPPING;
        } else {
            ctx->timers.slots = ctx->deadlines;
            ctx->timers.capacity = ENGINE_TIMERS;
        }
    }
    if (ctx->state == P2P_STOPPING) p2p_engine_loop_close(ctx);
    event.type = p2p_engine_step(ctx);
    event.status = P2P_OK;
    append(ctx, &event, NULL);
}
#endif

P2P_API p2p_rc P2P_CALL p2p_poll(p2p_t *ctx, int32_t timeout_ms)
{
    if (!ctx || timeout_ms < P2P_WAIT_FOREVER) return P2P_INVALID;
#if P2P_ENGINE_WAIT
    pal_event io[ENGINE_WATCHES];
    reactor_timer_event due;
    pal_rc n, i;
    p2p_rc rc;
    if (ctx->state == P2P_STARTING || ctx->state == P2P_STOPPING) {
        transition(ctx);
        return P2P_OK;
    }
    if (ctx->state != P2P_RUNNING) return P2P_STATE;
    /* Even under backpressure, service a deadline before ready handles. */
    n = reactor_timer_wait(&ctx->timers, ctx->waitset, io, ENGINE_WATCHES,
                           ctx->count ? 0 : timeout_ms, &due);
    if (n < 0) return n;
    if (due.id && ctx->expired) {
        rc = ctx->expired(ctx, &due);
        if (rc != P2P_OK) return rc;
    }
    for (i = 0; i < n && ctx->state == P2P_RUNNING && ctx->ready; ++i) {
        rc = ctx->ready(ctx, &io[i]);
        if (rc != P2P_OK) return rc;
    }
    return P2P_OK;
#else
    return P2P_UNSUPPORTED;
#endif
}
