#ifndef P2P_PAL_H
#define P2P_PAL_H

/* Private PAL declarations. OS headers and concrete socket logic stay in a backend. */
#include "../pal/types.h"

pal_rc pal_open(pal_env *e, uint32_t family, uint32_t transport, pal_socket *out);
pal_rc pal_bind(pal_env *e, pal_socket s, const pal_addr *addr);
pal_rc pal_local(pal_env *e, pal_socket s, pal_addr *addr);
pal_rc pal_close(pal_env *e, pal_socket s);
pal_rc pal_set_int(pal_env *e, pal_socket s, uint32_t key, uint32_t value);
pal_rc pal_get_int(pal_env *e, pal_socket s, uint32_t key, uint32_t *value);
pal_rc pal_udp_send(pal_env *e, pal_socket s, const pal_addr *dst, const void *buf, uint32_t len);
pal_rc pal_udp_recv(pal_env *e, pal_socket s, pal_addr *src, void *buf, uint32_t cap, uint32_t *n);

/* Internal readiness wait. Token values are caller-owned opaque identifiers. */
pal_waitset *pal_wait_create(uint32_t capacity);
pal_rc pal_watch_add(pal_waitset *w, pal_socket s, uint32_t events, uint64_t token);
pal_rc pal_watch_mod(pal_waitset *w, pal_socket s, uint32_t events, uint64_t token);
pal_rc pal_watch_del(pal_waitset *w, pal_socket s);
pal_rc pal_monotonic_ms(uint64_t *out);
/* Single attempt for callers managing an absolute deadline. */
pal_rc pal_wait_once(pal_waitset *w, pal_event *events, uint32_t capacity, int32_t timeout_ms);
pal_rc pal_wait(pal_waitset *w, pal_event *events, uint32_t capacity, int32_t timeout_ms);
void pal_wait_destroy(pal_waitset *w);

#endif
