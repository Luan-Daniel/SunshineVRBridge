/*
 * net.h - thin UDP socket layer over Winsock2 and POSIX sockets.
 * All sockets are non-blocking; svb_net_wait() multiplexes them.
 */
#ifndef SVB_NET_H
#define SVB_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/status.h"

typedef struct svb_addr {
    uint8_t storage[128]; /* struct sockaddr_storage */
    uint32_t len;
} svb_addr;

enum { SVB_ADDR_STR_MAX = 64 };

typedef struct svb_udp {
    intptr_t fd; /* SOCKET on Windows, int elsewhere; -1 when closed */
} svb_udp;

svb_status svb_net_init(void);
void svb_net_cleanup(void);

/* Resolve a numeric or named host (IPv4 or IPv6) and port. */
svb_status svb_addr_resolve(const char *host, uint16_t port, svb_addr *out);
bool svb_addr_equal(const svb_addr *a, const svb_addr *b);
void svb_addr_to_string(const svb_addr *a, char *buf, size_t cap);

/* Bind a UDP socket. host may be "0.0.0.0", "::", "127.0.0.1", etc. */
svb_status svb_udp_open_bound(svb_udp *s, const char *host, uint16_t port);
/* Unbound socket of the same family as dest, for sending only. */
svb_status svb_udp_open_for(svb_udp *s, const svb_addr *dest);
void svb_udp_close(svb_udp *s);

svb_status svb_udp_send(svb_udp *s, const svb_addr *to, const uint8_t *buf, size_t len);
/* SVB_ERR_WOULD_BLOCK when nothing is queued. */
svb_status svb_udp_recv(svb_udp *s, uint8_t *buf, size_t cap, size_t *len, svb_addr *from);

/* Wait until one of the sockets is readable or timeout_ms passes.
 * ready[i] is set for each readable socket. Returns SVB_OK on timeout too. */
svb_status svb_net_wait(svb_udp *const *socks, bool *ready, size_t count, int timeout_ms);

#endif /* SVB_NET_H */
