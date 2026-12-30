#include "../../internal/pal.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

static pal_rc socket_error(int err)
{
    if (err == EAGAIN || err == EWOULDBLOCK) return P2P_AGAIN;
    switch (err) {
    case EINTR: return PAL_INTR;
    case EADDRINUSE: return PAL_ADDR_IN_USE;
    case ENETDOWN: case ENETUNREACH: case EHOSTUNREACH:
    case ECONNREFUSED: return PAL_UNREACHABLE;
    case ECONNRESET: case ENETRESET: return PAL_RESET;
    case EBADF: case ENOTSOCK: return P2P_CLOSED;
    case EMSGSIZE: return P2P_TOO_LARGE;
    case EACCES: case EPERM: return P2P_DENIED;
    case EINVAL: case EDESTADDRREQ: case EADDRNOTAVAIL: return P2P_INVALID;
    case ENOBUFS: case ENOMEM: return P2P_NOMEM;
    case EMFILE: case ENFILE: return P2P_LIMIT;
    case ETIMEDOUT: return P2P_TIMEOUT;
    case EAFNOSUPPORT: case EPROTONOSUPPORT: case ENOPROTOOPT:
    case EOPNOTSUPP: return P2P_UNSUPPORTED;
    default: return P2P_IO;
    }
}

/* Reject out-of-range handles before narrowing. Descriptor zero is valid. */
static int descriptor(pal_socket s)
{
    return s <= INT_MAX ? (int)s : -1;
}

typedef union {
    struct sockaddr sa;
    struct sockaddr_in v4;
    struct sockaddr_in6 v6;
} native_addr;

static socklen_t encode(const pal_addr *a, native_addr *dst)
{
    if (!a || a->reserved) return 0;
    memset(dst, 0, sizeof(*dst));
    if (a->family == P2P_IP4) {
        dst->v4.sin_family = AF_INET;
        dst->v4.sin_port = htons(a->port);
        memcpy(&dst->v4.sin_addr, a->ip, 4);
        return sizeof(dst->v4);
    }
    if (a->family == P2P_IP6) {
        dst->v6.sin6_family = AF_INET6;
        dst->v6.sin6_port = htons(a->port);
        dst->v6.sin6_scope_id = a->scope_id;
        memcpy(&dst->v6.sin6_addr, a->ip, 16);
        return sizeof(dst->v6);
    }
    return 0;
}

static pal_rc decode(const native_addr *src, socklen_t size, pal_addr *a)
{
    pal_addr result = {0};
    if (size >= sizeof(src->v4) && src->sa.sa_family == AF_INET) {
        result.family = P2P_IP4;
        result.port = ntohs(src->v4.sin_port);
        memcpy(result.ip, &src->v4.sin_addr, 4);
    } else if (size >= sizeof(src->v6) && src->sa.sa_family == AF_INET6) {
        result.family = P2P_IP6;
        result.port = ntohs(src->v6.sin6_port);
        result.scope_id = src->v6.sin6_scope_id;
        memcpy(result.ip, &src->v6.sin6_addr, 16);
    } else return P2P_IO;
    *a = result;
    return P2P_OK;
}

pal_rc pal_open(pal_env *e, uint32_t family, uint32_t transport, pal_socket *out)
{
    int domain, fd;
    (void)e;
    if (!out) return P2P_INVALID;
    *out = PAL_INVALID_SOCKET;
    if (transport != P2P_UDP) return P2P_UNSUPPORTED;
    if (family == P2P_IP4) domain = AF_INET;
    else if (family == P2P_IP6) domain = AF_INET6;
    else return P2P_INVALID;
#if defined(SOCK_NONBLOCK) && defined(SOCK_CLOEXEC)
    fd = socket(domain, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
#else
    fd = socket(domain, SOCK_DGRAM, IPPROTO_UDP);
    if (fd >= 0) {
        int flags = fcntl(fd, F_GETFL);
        if (flags < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 ||
            fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            int saved = errno;
            close(fd);
            errno = saved;
            return socket_error(saved);
        }
    }
#endif
    if (fd < 0) return socket_error(errno);
    *out = (pal_socket)fd;
    return P2P_OK;
}

pal_rc pal_close(pal_env *e, pal_socket s)
{
    (void)e;
    /* Retrying close after interruption could close a recycled descriptor. */
    return close(descriptor(s)) < 0 ? socket_error(errno) : P2P_OK;
}

pal_rc pal_bind(pal_env *e, pal_socket s, const pal_addr *addr)
{
    native_addr local;
    socklen_t size = encode(addr, &local);
    (void)e;
    if (!size) return P2P_INVALID;
    return bind(descriptor(s), &local.sa, size) < 0 ? socket_error(errno) : P2P_OK;
}

pal_rc pal_local(pal_env *e, pal_socket s, pal_addr *addr)
{
    native_addr local;
    socklen_t size = sizeof(local);
    (void)e;
    if (!addr) return P2P_INVALID;
    if (getsockname(descriptor(s), &local.sa, &size) < 0) return socket_error(errno);
    return decode(&local, size, addr);
}

static int option(uint32_t key, int *level, int *name)
{
    *level = SOL_SOCKET;
    switch (key) {
    case PAL_RXBUF: *name = SO_RCVBUF; break;
    case PAL_TXBUF: *name = SO_SNDBUF; break;
    case PAL_V6ONLY: *level = IPPROTO_IPV6; *name = IPV6_V6ONLY; break;
    default: return 0;
    }
    return 1;
}

pal_rc pal_set_int(pal_env *e, pal_socket s, uint32_t key, uint32_t value)
{
    int level, name, v;
    (void)e;
    if (!option(key, &level, &name)) return P2P_UNSUPPORTED;
    if (value > INT_MAX || (key == PAL_V6ONLY && value > 1)) return P2P_INVALID;
    v = (int)value;
    return setsockopt(descriptor(s), level, name, &v, sizeof(v)) < 0
        ? socket_error(errno) : P2P_OK;
}

pal_rc pal_get_int(pal_env *e, pal_socket s, uint32_t key, uint32_t *value)
{
    int level, name, v;
    socklen_t size = sizeof(v);
    (void)e;
    if (!value) return P2P_INVALID;
    if (!option(key, &level, &name)) return P2P_UNSUPPORTED;
    if (getsockopt(descriptor(s), level, name, &v, &size) < 0) return socket_error(errno);
    *value = (uint32_t)v;
    return P2P_OK;
}

pal_rc pal_udp_send(pal_env *e, pal_socket s, const pal_addr *dst, const void *buf, uint32_t len)
{
    native_addr peer;
    socklen_t size = encode(dst, &peer);
    ssize_t sent;
    (void)e;
    if (!size || !dst->port || (!buf && len)) return P2P_INVALID;
    if (len > (dst->family == P2P_IP4 ? 65507u : 65527u)) return P2P_TOO_LARGE;
    sent = sendto(descriptor(s), buf ? buf : "", len, 0, &peer.sa, size);
    if (sent < 0) return socket_error(errno);
    return (uint32_t)sent == len ? P2P_OK : P2P_IO;
}

pal_rc pal_udp_recv(pal_env *e, pal_socket s, pal_addr *src, void *buf, uint32_t cap, uint32_t *n)
{
    native_addr peer;
    struct msghdr msg = {0};
    struct iovec io;
    unsigned char dummy;
    ssize_t received;
    pal_rc rc;
    (void)e;
    if (!n) return P2P_INVALID;
    *n = 0;
    if (!src || (!buf && cap)) return P2P_INVALID;
    io.iov_base = buf ? buf : &dummy;
    io.iov_len = cap > UINT16_MAX ? UINT16_MAX : cap;
    msg.msg_name = &peer;
    msg.msg_namelen = sizeof(peer);
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    received = recvmsg(descriptor(s), &msg, 0);
    if (received < 0) return socket_error(errno);
    if (msg.msg_flags & MSG_TRUNC) return PAL_TRUNCATED;
    rc = decode(&peer, msg.msg_namelen, src);
    if (rc == P2P_OK) *n = (uint32_t)received;
    return rc;
}
