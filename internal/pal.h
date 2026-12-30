#ifndef P2P_PAL_H
#define P2P_PAL_H

/* Private PAL declarations. OS headers and concrete socket logic stay in a backend. */
#include "../pal/types.h"

/* POSIX UDP: e may be NULL. Unregister before close; never reuse a closed handle. */
pal_rc pal_open(pal_env *e, uint32_t family, uint32_t transport, pal_socket *out);
pal_rc pal_bind(pal_env *e, pal_socket s, const pal_addr *addr);
pal_rc pal_local(pal_env *e, pal_socket s, pal_addr *addr);
pal_rc pal_close(pal_env *e, pal_socket s);
pal_rc pal_set_int(pal_env *e, pal_socket s, uint32_t key, uint32_t value);
pal_rc pal_get_int(pal_env *e, pal_socket s, uint32_t key, uint32_t *value);
/* One datagram per call; NULL buffer only for zero bytes. No retained buffers.
 * Only OK publishes src and data. On error *n is zero; PAL_TRUNCATED consumes
 * the datagram, and the caller must ignore any bytes copied into buf. */
pal_rc pal_udp_send(pal_env *e, pal_socket s, const pal_addr *dst, const void *buf, uint32_t len);
pal_rc pal_udp_recv(pal_env *e, pal_socket s, pal_addr *src, void *buf, uint32_t cap, uint32_t *n);

#endif
