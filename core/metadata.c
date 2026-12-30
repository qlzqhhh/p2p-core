#include "p2p.h"

P2P_API uint32_t P2P_CALL p2p_abi_version(void)
{
    return P2P_ABI_V1;
}

P2P_API const char * P2P_CALL p2p_strerror(p2p_rc code)
{
    switch (code) {
    case P2P_OK: return "P2P_OK";
    case P2P_AGAIN: return "P2P_AGAIN";
    case P2P_INVALID: return "P2P_INVALID";
    case P2P_NOMEM: return "P2P_NOMEM";
    case P2P_UNSUPPORTED: return "P2P_UNSUPPORTED";
    case P2P_STATE: return "P2P_STATE";
    case P2P_TIMEOUT: return "P2P_TIMEOUT";
    case P2P_NOT_FOUND: return "P2P_NOT_FOUND";
    case P2P_AUTH: return "P2P_AUTH";
    case P2P_DENIED: return "P2P_DENIED";
    case P2P_NO_PATH: return "P2P_NO_PATH";
    case P2P_TOO_LARGE: return "P2P_TOO_LARGE";
    case P2P_SHORT_BUFFER: return "P2P_SHORT_BUFFER";
    case P2P_IO: return "P2P_IO";
    case P2P_ABI_MISMATCH: return "P2P_ABI_MISMATCH";
    case P2P_CLOSED: return "P2P_CLOSED";
    case P2P_LIMIT: return "P2P_LIMIT";
    case P2P_CANCELLED: return "P2P_CANCELLED";
    case P2P_PROTOCOL: return "P2P_PROTOCOL";
    default: return "P2P_UNKNOWN";
    }
}
