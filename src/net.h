/* Sockets and radio: what a port with a network provides besides hal.h. The others
 * have no_network.c. Answers that are const char * are NULL, or what is wrong. */
#ifndef MST_NET_H
#define MST_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Sockets, see sockets.c ------------------------------------------------
 * None of these waits. When one could not do its work, ready(ctx, 2 * socket) is
 * called, from anywhere, as soon as there is something to read or to accept, and
 * ready(ctx, 2 * socket + 1) when a connection is made or has room for more. */

#define NET_SOCKETS 16 /* socket numbers are below this */
#define NET_HOST 127   /* the longest name */
#define NET_ADDRESS 40 /* room for an address as text */
typedef enum { NET_TCP, NET_TLS, NET_UDP, NET_LOOKUP, NET_KINDS } NetKind; /* NET_LOOKUP: only the address */
typedef enum { NET_NO_SOCKET, NET_BUSY, NET_OPEN, NET_FAILED } NetState;
typedef void (*NetReady)(void *ctx, uint32_t event);

const char *net_connect(NetKind kind, const char *host, uint16_t port, NetReady ready, void *ctx, uint32_t *socket);
const char *net_listen(uint16_t port, NetReady ready, void *ctx, uint32_t *socket);
/* A UDP socket on this port, 0 for any. group: an address to listen to as well, or NULL */
const char *net_udp(uint16_t port, const char *group, NetReady ready, void *ctx, uint32_t *socket);
NetState net_state(uint32_t socket, const char **error);
bool net_accept(uint32_t listener, uint32_t *socket, const char **error); /* false: nobody is there */
/* How many bytes; 0 at the end of the stream, NET_WAIT, or NET_ERROR */
#define NET_WAIT -1
#define NET_ERROR -2
int32_t net_read(uint32_t socket, void *bytes, size_t n, const char **error);
int32_t net_write(uint32_t socket, const void *bytes, size_t n, const char **error);
/* Datagrams. from has room for NET_ADDRESS; to is an address, not a name. */
int32_t net_receive(uint32_t socket, void *bytes, size_t n, char *from, uint16_t *port, const char **error);
int32_t net_send(uint32_t socket, const void *bytes, size_t n, const char *to, uint16_t port, const char **error);
/* Its own port, and the other end's address and port, "" and 0 if there is none */
bool net_ends(uint32_t socket, uint16_t *port, char *other, uint16_t *other_port);
void net_close(uint32_t socket);

/* For sockets.c, by each port with a network: get it going, */
const char *net_prepare(void);
/* and encryption: make a connection secure, which may wait. */
void *tls_open(int fd, const char *host, const char **error);
int32_t tls_read(void *tls, void *bytes, size_t n, const char **error); /* like net_read */
int32_t tls_write(void *tls, const void *bytes, size_t n, const char **error);
void tls_close(void *tls);

#endif
