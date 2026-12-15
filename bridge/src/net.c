#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "net.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET svb_sock_t;
typedef int svb_socklen_t;
#define SVB_INVALID_SOCK INVALID_SOCKET
#define svb_close_sock closesocket
static bool would_block(void)
{
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAECONNRESET; /* ICMP port unreachable */
}
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int svb_sock_t;
typedef socklen_t svb_socklen_t;
#define SVB_INVALID_SOCK (-1)
#define svb_close_sock close
static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNREFUSED;
}
#endif

_Static_assert(sizeof(struct sockaddr_storage) <= sizeof(((svb_addr *)0)->storage),
               "svb_addr too small");

static svb_sock_t sock_of(const svb_udp *s)
{
    return (svb_sock_t)s->fd;
}

svb_status svb_net_init(void)
{
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return SVB_ERR_IO;
    }
#endif
    return SVB_OK;
}

void svb_net_cleanup(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

svb_status svb_addr_resolve(const char *host, uint16_t port, svb_addr *out)
{
    if (!host || !out) {
        return SVB_ERR_INVALID_ARG;
    }
    char port_str[8];
    snprintf(port_str, sizeof port_str, "%u", (unsigned)port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_PASSIVE;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        return SVB_ERR_CONFIG;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->storage, res->ai_addr, res->ai_addrlen);
    out->len = (uint32_t)res->ai_addrlen;
    freeaddrinfo(res);
    return SVB_OK;
}

bool svb_addr_equal(const svb_addr *a, const svb_addr *b)
{
    return a->len == b->len && memcmp(a->storage, b->storage, a->len) == 0;
}

void svb_addr_to_string(const svb_addr *a, char *buf, size_t cap)
{
    char host[48] = "?";
    char serv[8] = "?";
    if (getnameinfo((const struct sockaddr *)a->storage, (svb_socklen_t)a->len, host, sizeof host,
                    serv, sizeof serv, NI_NUMERICHOST | NI_NUMERICSERV) != 0) {
        snprintf(buf, cap, "<unknown>");
        return;
    }
    const bool v6 = ((const struct sockaddr *)a->storage)->sa_family == AF_INET6;
    snprintf(buf, cap, v6 ? "[%s]:%s" : "%s:%s", host, serv);
}

static svb_status set_nonblocking(svb_sock_t fd)
{
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(fd, (long)FIONBIO, &on) == 0 ? SVB_OK : SVB_ERR_IO; /* macro is unsigned */
#else
    const int flags = fcntl(fd, F_GETFL, 0);
    return (flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0) ? SVB_OK : SVB_ERR_IO;
#endif
}

static svb_status open_family(svb_udp *s, int family)
{
    const svb_sock_t fd = socket(family, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == SVB_INVALID_SOCK) {
        s->fd = -1;
        return SVB_ERR_IO;
    }
    s->fd = (intptr_t)fd;
    if (set_nonblocking(fd) != SVB_OK) {
        svb_udp_close(s);
        return SVB_ERR_IO;
    }
    return SVB_OK;
}

svb_status svb_udp_open_bound(svb_udp *s, const char *host, uint16_t port)
{
    svb_addr local;
    svb_status st = svb_addr_resolve(host, port, &local);
    if (st != SVB_OK) {
        return st;
    }
    const int family = ((const struct sockaddr *)local.storage)->sa_family;
    st = open_family(s, family);
    if (st != SVB_OK) {
        return st;
    }
    if (family == AF_INET6) {
        int off = 0; /* accept IPv4-mapped addresses too */
        (void)setsockopt(sock_of(s), IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&off, sizeof off);
    }
    if (bind(sock_of(s), (const struct sockaddr *)local.storage, (svb_socklen_t)local.len) != 0) {
        svb_udp_close(s);
        return SVB_ERR_IO;
    }
    return SVB_OK;
}

svb_status svb_udp_open_for(svb_udp *s, const svb_addr *dest)
{
    return open_family(s, ((const struct sockaddr *)dest->storage)->sa_family);
}

void svb_udp_close(svb_udp *s)
{
    if (s->fd != -1) {
        svb_close_sock(sock_of(s));
        s->fd = -1;
    }
}

svb_status svb_udp_send(svb_udp *s, const svb_addr *to, const uint8_t *buf, size_t len)
{
#ifdef _WIN32
    const int n = sendto(sock_of(s), (const char *)buf, (int)len, 0,
                         (const struct sockaddr *)to->storage, (int)to->len);
    return (n >= 0 && (size_t)n == len) ? SVB_OK : SVB_ERR_IO;
#else
    const ssize_t n =
        sendto(sock_of(s), buf, len, 0, (const struct sockaddr *)to->storage, (socklen_t)to->len);
    return (n >= 0 && (size_t)n == len) ? SVB_OK : SVB_ERR_IO;
#endif
}

svb_status svb_udp_recv(svb_udp *s, uint8_t *buf, size_t cap, size_t *len, svb_addr *from)
{
    memset(from, 0, sizeof *from);
    svb_socklen_t alen = (svb_socklen_t)sizeof(struct sockaddr_storage);
#ifdef _WIN32
    const int n =
        recvfrom(sock_of(s), (char *)buf, (int)cap, 0, (struct sockaddr *)from->storage, &alen);
#else
    const ssize_t n = recvfrom(sock_of(s), buf, cap, 0, (struct sockaddr *)from->storage, &alen);
#endif
    if (n < 0) {
        return would_block() ? SVB_ERR_WOULD_BLOCK : SVB_ERR_IO;
    }
    from->len = (uint32_t)alen;
    *len = (size_t)n;
    return SVB_OK;
}

svb_status svb_net_wait(svb_udp *const *socks, bool *ready, size_t count, int timeout_ms)
{
    fd_set rd;
    FD_ZERO(&rd);
#ifndef _WIN32
    int maxfd = -1;
#endif
    for (size_t i = 0; i < count; i++) {
        ready[i] = false;
        if (socks[i] && socks[i]->fd != -1) {
            FD_SET(sock_of(socks[i]), &rd);
#ifndef _WIN32
            if (sock_of(socks[i]) > maxfd) {
                maxfd = sock_of(socks[i]);
            }
#endif
        }
    }
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (long)(timeout_ms % 1000) * 1000L;
#ifdef _WIN32
    const int n = select(0, &rd, NULL, NULL, &tv);
#else
    const int n = select(maxfd + 1, &rd, NULL, NULL, &tv);
    if (n < 0 && errno == EINTR) {
        return SVB_OK;
    }
#endif
    if (n < 0) {
        return SVB_ERR_IO;
    }
    for (size_t i = 0; i < count; i++) {
        if (socks[i] && socks[i]->fd != -1) {
            ready[i] = FD_ISSET(sock_of(socks[i]), &rd) != 0;
        }
    }
    return SVB_OK;
}
