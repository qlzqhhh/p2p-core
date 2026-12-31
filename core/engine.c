#include "../internal/abi.h"
#include "../internal/engine.h"
#include <stddef.h>

P2P_API p2p_rc P2P_CALL p2p_create(uint32_t abi, p2p_t **out)
{
    p2p_t *ctx;
    p2p_rc rc;
    if (!out)
        return P2P_INVALID;
    *out = NULL;
    rc = p2p_check_abi(abi, p2p_abi_version());
    if (rc != P2P_OK)
        return rc;
    ctx = p2p_engine_alloc();
    if (!ctx)
        return P2P_NOMEM;
    ctx->state = P2P_NEW;
    *out = ctx;
    return P2P_OK;
}

P2P_API p2p_rc P2P_CALL p2p_state(p2p_t *ctx, uint32_t *state)
{
    if (!ctx || !state)
        return P2P_INVALID;
    *state = ctx->state;
    return P2P_OK;
}

P2P_API p2p_rc P2P_CALL p2p_start(p2p_t *ctx)
{
    if (!ctx)
        return P2P_INVALID;
    if (ctx->state != P2P_NEW)
        return P2P_STATE;
    ctx->state = P2P_STARTING;
    return P2P_OK;
}

P2P_API p2p_rc P2P_CALL p2p_stop(p2p_t *ctx)
{
    if (!ctx)
        return P2P_INVALID;
    switch (ctx->state) {
    case P2P_STARTING: /* Cancel startup without reporting STARTED. */
    case P2P_RUNNING:
        ctx->state = P2P_STOPPING;
        return P2P_OK;
    case P2P_STOPPING:
    case P2P_STOPPED:
        return P2P_OK;
    default:
        return P2P_STATE;
    }
}

static void teardown(p2p_t *ctx)
{
    void (*cleanup)(void *) = ctx->teardown;
    void *arg = ctx->teardown_arg;
    ctx->teardown = NULL;
    ctx->teardown_arg = NULL;
    if (cleanup) cleanup(arg);
}

uint32_t p2p_engine_step(p2p_t *ctx)
{
    switch (ctx->state) {
    case P2P_STARTING:
        ctx->state = P2P_RUNNING;
        return P2P_EV_STARTED;
    case P2P_STOPPING:
        ctx->state = P2P_STOPPED;
        teardown(ctx);
        return P2P_EV_STOPPED;
    default:
        return 0;
    }
}

P2P_API void P2P_CALL p2p_destroy(p2p_t *ctx)
{
    if (ctx) {
        teardown(ctx);
        p2p_engine_loop_close(ctx);
        p2p_engine_free(ctx);
    }
}
