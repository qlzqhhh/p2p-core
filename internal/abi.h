#ifndef P2P_INTERNAL_ABI_H
#define P2P_INTERNAL_ABI_H
#include "p2p.h"

/* SDK only: same major, library supplies at least the required minor. */
static inline p2p_rc p2p_check_abi(uint32_t required, uint32_t provided)
{
    uint32_t major = required >> 16;
    if (!major || major != (provided >> 16) || required > provided)
        return P2P_ABI_MISMATCH;
    return P2P_OK;
}
#endif
