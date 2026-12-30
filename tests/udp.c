#include "pal.h"
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "UDP check failed at line %d: %s\n", __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static void ready(pal_socket s)
{
    struct pollfd p = {(int)s, POLLIN, 0};
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLIN));
}

static void loopback(uint8_t family)
{
    pal_socket a, b;
    pal_addr local = {0}, from, dst, sender;
    uint32_t n = 99, value;
    char buf[4];
    int flags;
    pal_rc rc = pal_open(NULL, family, P2P_UDP, &a);
    if (family == P2P_IP6 && rc == P2P_UNSUPPORTED) {
        puts("SKIP IPv6: unsupported");
        return;
    }
    CHECK(rc == P2P_OK);
    flags = fcntl((int)a, F_GETFL);
    CHECK(flags >= 0 && (flags & O_NONBLOCK));
    flags = fcntl((int)a, F_GETFD);
    CHECK(flags >= 0 && (flags & FD_CLOEXEC));
    CHECK(pal_set_int(NULL, a, PAL_RXBUF, 16384) == P2P_OK);
    CHECK(pal_get_int(NULL, a, PAL_RXBUF, &value) == P2P_OK && value > 0);
    CHECK(pal_set_int(NULL, a, PAL_TXBUF, 16384) == P2P_OK);
    CHECK(pal_get_int(NULL, a, PAL_TXBUF, &value) == P2P_OK && value > 0);
    CHECK(pal_set_int(NULL, a, PAL_NODELAY, 1) == P2P_UNSUPPORTED);
    CHECK(pal_set_int(NULL, a, PAL_RXBUF, UINT32_MAX) == P2P_INVALID);
    local.family = family;
    if (family == P2P_IP4) {
        local.ip[0] = 127;
        local.ip[3] = 1;
    } else {
        local.ip[15] = 1;
        CHECK(pal_set_int(NULL, a, PAL_V6ONLY, 1) == P2P_OK);
        CHECK(pal_get_int(NULL, a, PAL_V6ONLY, &value) == P2P_OK && value == 1);
    }
    CHECK(pal_bind(NULL, a, &local) == P2P_OK);
    CHECK(pal_local(NULL, a, &dst) == P2P_OK && dst.port != 0);
    CHECK(dst.family == family && !memcmp(dst.ip, local.ip, 16));
    CHECK(pal_open(NULL, family, P2P_UDP, &b) == P2P_OK);
    CHECK(pal_bind(NULL, b, &dst) == PAL_ADDR_IN_USE);
    CHECK(pal_bind(NULL, b, &local) == P2P_OK);
    CHECK(pal_local(NULL, b, &sender) == P2P_OK && sender.port != 0);
    CHECK(pal_udp_recv(NULL, a, &from, buf, sizeof(buf), &n) == P2P_AGAIN && n == 0);
    CHECK(pal_udp_send(NULL, b, &dst, NULL, 1) == P2P_INVALID);
    CHECK(pal_udp_send(NULL, b, &dst, buf, UINT32_MAX) == P2P_TOO_LARGE);
    CHECK(pal_udp_recv(NULL, a, &from, NULL, 1, &n) == P2P_INVALID);
    CHECK(pal_udp_send(NULL, b, &dst, "oversize", 8) == P2P_OK);
    CHECK(pal_udp_send(NULL, b, &dst, "a\0bc", 4) == P2P_OK);
    ready(a);
    from = local;
    CHECK(pal_udp_recv(NULL, a, &from, buf, 4, &n) == PAL_TRUNCATED);
    CHECK(!n && !from.port);
    ready(a);
    CHECK(pal_udp_recv(NULL, a, &from, buf, 4, &n) == P2P_OK);
    CHECK(n == 4 && !memcmp(buf, "a\0bc", 4));
    CHECK(!memcmp(&from, &sender, sizeof(from)));
    CHECK(pal_udp_send(NULL, a, &from, NULL, 0) == P2P_OK);
    ready(b);
    CHECK(pal_udp_recv(NULL, b, &from, NULL, 0, &n) == P2P_OK && !n);
    CHECK(pal_udp_send(NULL, a, &sender, "x", 1) == P2P_OK);
    ready(b);
    CHECK(pal_udp_recv(NULL, b, &from, NULL, 0, &n) == PAL_TRUNCATED && !n);
    CHECK(pal_udp_recv(NULL, b, &from, buf, 4, &n) == P2P_AGAIN && !n);
    CHECK(pal_close(NULL, a) == P2P_OK);
    CHECK(pal_local(NULL, a, &from) == P2P_CLOSED);
    CHECK(pal_close(NULL, b) == P2P_OK);
    printf("PASS IPv%u UDP loopback, flags, options, bind conflict, AGAIN, truncation, empty datagram, close\n", (unsigned)family);
}

int main(void)
{
    pal_socket s = 0;
    CHECK(pal_open(NULL, P2P_IP4, P2P_TCP, &s) == P2P_UNSUPPORTED);
    CHECK(s == PAL_INVALID_SOCKET);
    CHECK(pal_open(NULL, 0, P2P_UDP, &s) == P2P_INVALID);
    CHECK(pal_close(NULL, PAL_INVALID_SOCKET) == P2P_CLOSED);
    loopback(P2P_IP4);
    loopback(P2P_IP6);
    close(STDIN_FILENO);
    CHECK(pal_open(NULL, P2P_IP4, P2P_UDP, &s) == P2P_OK && s == 0);
    CHECK(pal_close(NULL, s) == P2P_OK);
    puts("PASS invalid inputs and descriptor zero");
    return 0;
}
