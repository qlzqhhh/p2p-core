#ifndef P2P_PAL_TYPES_H
#define P2P_PAL_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include "p2p.h"

/* PAL handles are opaque to core and never expose an OS handle type. */
typedef struct pal_env pal_env;
typedef struct pal_waitset pal_waitset;
typedef uintptr_t pal_socket;
#define PAL_INVALID_SOCKET ((pal_socket)~(uintptr_t)0)

typedef p2p_endpoint_v1 pal_addr;
typedef int32_t pal_rc;

enum {
    PAL_INTR = -101,
    PAL_PENDING = -102,
    PAL_UNREACHABLE = -103,
    PAL_ADDR_IN_USE = -104,
    PAL_TRUNCATED = -105,
    PAL_RESET = -106
};

enum {
    PAL_READ = 1,
    PAL_WRITE = 2,
    PAL_ERROR = 4,
    PAL_HUP = 8
};

typedef struct {
    uint64_t token;
    uint32_t events;
    uint32_t reserved;
} pal_event;

enum {
    PAL_RXBUF = 1,
    PAL_TXBUF = 2,
    PAL_V6ONLY = 3,
    PAL_NODELAY = 4,
    PAL_KEEPALIVE = 5
};

typedef struct {
    pal_addr addr;
    uint32_t index;
    uint32_t prefix_bits;
    uint32_t mtu;
    uint32_t flags;
} pal_interface;

#endif
