#include "../internal/engine.h"
#include <stdlib.h>

p2p_t *p2p_engine_alloc(void)
{
    return calloc(1, sizeof(p2p_t));
}

void p2p_engine_free(p2p_t *ctx)
{
    free(ctx);
}
