#define _POSIX_C_SOURCE 200809L
#include "../../internal/pal.h"
#include <time.h>

pal_rc pal_monotonic_ms(uint64_t *out)
{
    struct timespec ts;
    if (!out) return P2P_INVALID;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return P2P_IO;
    *out = (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    return P2P_OK;
}
