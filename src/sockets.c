/* Sockets that do not make the VM wait, for all systems with BSD sockets and
 * POSIX threads: Linux and ESP-IDF.
 *
 * One thread, the watcher, waits for everything that the VM wants to know about.
 * Making a connection takes several steps that wait, so each has a thread of its
 * own until it is there. Only the watcher closes what it may be waiting for. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_pthread.h"
#endif

#define PATIENCE 15 /* seconds to make a connection */
#define CONNECT_STACK (10 * 1024) /* encryption needs most of it */
#define WATCHER_STACK (4 * 1024)

typedef enum { FREE, CONNECTING, GIVEN_UP, OPEN, FAILED, ENDING } State; /* GIVEN_UP: closed while connecting */
static struct Socket {
    State state;
    NetKind kind;
    bool listens, wants_read, wants_write;
    int fd; /* or -1 */
    void *tls;
    const char *error;
    NetReady ready;
    void *ctx;
    char host[NET_HOST + 1];
    uint16_t port;
} sockets[NET_SOCKETS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; /* for all of these */
static int bell = -1; /* a UDP socket that sends to itself, to stop the watcher waiting */
static struct sockaddr_in bell_address;

static void ring(void) { (void)!sendto(bell, "", 1, MSG_DONTWAIT, (struct sockaddr *)&bell_address, sizeof bell_address); }
static void no_waiting(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

static const char *reason(int error)
{
    switch (error) {
    case ECONNREFUSED: return "the other side refuses the connection";
    case ECONNRESET: case EPIPE: case ENOTCONN: case ECONNABORTED: return "the connection was lost";
    case ETIMEDOUT: return "the other side does not answer";
    case EHOSTUNREACH: case ENETUNREACH: return "there is no way to this address; is the network connected?";
    case EADDRINUSE: return "this port is in use already";
    case EACCES: return "this port, or this address, is not allowed";
    case EMSGSIZE: return "this is too long for one packet";
    case ENFILE: case EMFILE: case ENOMEM: case ENOBUFS: return "there is no memory for another connection";
    default: return "the network does not do this";
    }
}
static bool would_wait(int error) { return error == EAGAIN || error == EWOULDBLOCK || error == EINPROGRESS || error == EINTR; }

/* ---- The watcher ---------------------------------------------------------- */

static void *watch(void *arg)
{
    (void)arg;
    for (;;) {
        fd_set readable, writable;
        int highest = bell;
        FD_ZERO(&readable);
        FD_ZERO(&writable);
        FD_SET(bell, &readable);
        pthread_mutex_lock(&lock);
        for (int i = 0; i < NET_SOCKETS; i++) {
            struct Socket *s = &sockets[i];
            if (s->state == ENDING) {
                if (s->fd >= 0) close(s->fd);
                s->state = FREE;
            }
            if (s->state != OPEN) continue;
            if (s->wants_read) FD_SET(s->fd, &readable);
            if (s->wants_write) FD_SET(s->fd, &writable);
            if ((s->wants_read || s->wants_write) && s->fd > highest) highest = s->fd;
        }
        pthread_mutex_unlock(&lock);
        if (select(highest + 1, &readable, &writable, NULL, NULL) < 0) continue;
        char nothing[8];
        if (FD_ISSET(bell, &readable)) while (recv(bell, nothing, sizeof nothing, MSG_DONTWAIT) > 0) {}
        pthread_mutex_lock(&lock);
        for (int i = 0; i < NET_SOCKETS; i++) {
            struct Socket *s = &sockets[i];
            if (s->state != OPEN) continue;
            if (s->wants_read && FD_ISSET(s->fd, &readable)) {
                s->wants_read = false;
                s->ready(s->ctx, 2 * (uint32_t)i);
            }
            if (s->wants_write && FD_ISSET(s->fd, &writable)) {
                s->wants_write = false;
                s->ready(s->ctx, 2 * (uint32_t)i + 1);
            }
        }
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

static bool start_thread(void *(*run)(void *), void *arg, size_t stack)
{
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
#ifdef ESP_PLATFORM
    /* The fast memory is for those who need it. */
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    if (heap_caps_get_total_size(MALLOC_CAP_SPIRAM)) cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    esp_pthread_set_cfg(&cfg);
    pthread_attr_setstacksize(&attr, stack);
#else
    (void)stack;
#endif
    int error = pthread_create(&thread, &attr, run, arg);
    pthread_attr_destroy(&attr);
    return !error;
}

static const char *get_going(void)
{
    static bool going;
    if (going) return NULL;
    const char *error = net_prepare();
    if (error) return error;
    if (bell < 0) {
        socklen_t size = sizeof bell_address;
        bell_address = (struct sockaddr_in){.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        bell = socket(AF_INET, SOCK_DGRAM, 0);
        if (bell < 0) return reason(errno);
        if (bind(bell, (struct sockaddr *)&bell_address, sizeof bell_address) || getsockname(bell, (struct sockaddr *)&bell_address, &size)) {
            close(bell);
            bell = -1;
            return "the network does not start";
        }
    }
    if (!start_thread(watch, NULL, WATCHER_STACK)) return "there is no memory for the network";
    going = true;
    return NULL;
}

/* A place for one more, with the lock held. NULL: *error says why. */
static struct Socket *new_socket(NetKind kind, int fd, NetReady ready, void *ctx, uint32_t *number, const char **error)
{
    for (uint32_t i = 0; i < NET_SOCKETS; i++) {
        if (sockets[i].state != FREE) continue;
        sockets[i] = (struct Socket){.state = OPEN, .kind = kind, .fd = fd, .ready = ready, .ctx = ctx};
        *number = i;
        return &sockets[i];
    }
    *error = "no more than 16 sockets can be open; close some";
    return NULL;
}

/* The socket, with the lock held, or NULL and without */
static struct Socket *hold(uint32_t n, const char **error)
{
    if (n < NET_SOCKETS) {
        pthread_mutex_lock(&lock);
        if (sockets[n].state == OPEN) return &sockets[n];
        *error = sockets[n].state == FAILED ? sockets[n].error : sockets[n].state == CONNECTING ? "this is not connected yet" : "this socket is closed";
        pthread_mutex_unlock(&lock);
    } else *error = "there is no such socket";
    return NULL;
}
static int32_t let_go(int32_t answer) { pthread_mutex_unlock(&lock); return answer; }
static int32_t want(struct Socket *s, bool write)
{
    if (write) s->wants_write = true;
    else s->wants_read = true;
    ring();
    return let_go(NET_WAIT);
}

/* ---- Making connections --------------------------------------------------- */

static const char *connect_to(const struct addrinfo *a, int *fd)
{
    *fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (*fd < 0) return reason(errno);
    no_waiting(*fd);
    if (!connect(*fd, a->ai_addr, a->ai_addrlen)) return NULL;
    int error = errno;
    if (would_wait(error)) {
        fd_set writable;
        struct timeval patience = {.tv_sec = PATIENCE};
        socklen_t size = sizeof error;
        FD_ZERO(&writable);
        FD_SET(*fd, &writable);
        if (select(*fd + 1, NULL, &writable, NULL, &patience) <= 0) error = ETIMEDOUT;
        else if (getsockopt(*fd, SOL_SOCKET, SO_ERROR, &error, &size)) error = errno;
    }
    if (!error) return NULL;
    close(*fd);
    *fd = -1;
    return reason(error == ECONNRESET ? ECONNREFUSED : error); /* lwIP says it like this */
}

static void *connector(void *arg)
{
    struct Socket *s = arg;
    char name[NET_HOST + 1], port[8];
    /* While it is connecting nobody else changes these. */
    memcpy(name, s->host, sizeof name);
    snprintf(port, sizeof port, "%u", s->port);
    NetKind kind = s->kind;
    struct addrinfo wanted = {.ai_family = AF_INET, .ai_socktype = kind == NET_UDP ? SOCK_DGRAM : SOCK_STREAM}, *found = NULL;
    const char *error = NULL;
    void *tls = NULL;
    int fd = -1;
    char address[NET_ADDRESS] = "";
    if (getaddrinfo(name, port, &wanted, &found) || !found) error = "there is no host of this name, or no network";
    else inet_ntop(AF_INET, &((struct sockaddr_in *)found->ai_addr)->sin_addr, address, sizeof address);
    if (!error && kind != NET_LOOKUP) {
        for (const struct addrinfo *a = found; a; a = a->ai_next)
            if (!(error = connect_to(a, &fd))) break;
    }
    if (found) freeaddrinfo(found);
    if (!error && fd >= 0 && kind != NET_UDP) {
        int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    }
    if (!error && kind == NET_TLS) tls = tls_open(fd, name, &error);

    pthread_mutex_lock(&lock);
    if (error || s->state == GIVEN_UP) {
        if (tls) tls_close(tls);
        if (fd >= 0) close(fd);
        fd = -1;
        tls = NULL;
    }
    s->fd = fd;
    s->tls = tls;
    s->error = error;
    memcpy(s->host, address, sizeof address);
    s->state = s->state == GIVEN_UP ? FREE : error ? FAILED : OPEN;
    if (s->state != FREE) s->ready(s->ctx, 2 * (uint32_t)(s - sockets) + 1);
    pthread_mutex_unlock(&lock);
    return NULL;
}

const char *net_connect(NetKind kind, const char *host, uint16_t port, NetReady ready, void *ctx, uint32_t *number)
{
    const char *error = get_going();
    if (error) return error;
    if (strlen(host) > NET_HOST) return "this name is too long";
    pthread_mutex_lock(&lock);
    struct Socket *s = new_socket(kind, -1, ready, ctx, number, &error);
    if (s) {
        s->state = CONNECTING;
        s->port = port;
        strcpy(s->host, host);
        if (!start_thread(connector, s, CONNECT_STACK)) {
            s->state = FREE;
            error = "there is no memory for another connection";
        }
    }
    pthread_mutex_unlock(&lock);
    return error;
}

static const char *open_port(NetKind kind, uint16_t port, const char *group, NetReady ready, void *ctx, uint32_t *number)
{
    const char *error = get_going();
    int on = 1;
    struct sockaddr_in here = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    struct ip_mreq member = {.imr_interface.s_addr = htonl(INADDR_ANY)};
    if (error) return error;
    if (group && !inet_aton(group, &member.imr_multiaddr)) return "this is not an address";
    int fd = socket(AF_INET, kind == NET_UDP ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (fd < 0) return reason(errno);
    no_waiting(fd);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (kind == NET_UDP) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    if (bind(fd, (struct sockaddr *)&here, sizeof here) || (kind == NET_TCP && listen(fd, 10)) ||
        (group && setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &member, sizeof member))) {
        error = reason(errno);
        close(fd);
        return error;
    }
    pthread_mutex_lock(&lock);
    struct Socket *s = new_socket(kind, fd, ready, ctx, number, &error);
    if (s) s->listens = kind == NET_TCP;
    pthread_mutex_unlock(&lock);
    if (!s) close(fd);
    return error;
}
const char *net_listen(uint16_t port, NetReady ready, void *ctx, uint32_t *number) { return open_port(NET_TCP, port, NULL, ready, ctx, number); }
const char *net_udp(uint16_t port, const char *group, NetReady ready, void *ctx, uint32_t *number) { return open_port(NET_UDP, port, group, ready, ctx, number); }

bool net_accept(uint32_t listener, uint32_t *number, const char **error)
{
    *error = NULL;
    struct Socket *s = hold(listener, error);
    if (!s) return false;
    if (!s->listens) { *error = "this socket does not wait for connections"; return let_go(false); }
    int fd = accept(s->fd, NULL, NULL), on = 1;
    if (fd < 0) {
        if (would_wait(errno) || errno == ECONNABORTED) want(s, false);
        else { *error = reason(errno); let_go(0); }
        return false;
    }
    no_waiting(fd);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    bool good = new_socket(NET_TCP, fd, s->ready, s->ctx, number, error) != NULL;
    let_go(0);
    if (!good) close(fd);
    return good;
}

/* ---- Using them ------------------------------------------------------------ */

NetState net_state(uint32_t n, const char **error)
{
    NetState state = NET_NO_SOCKET;
    *error = NULL;
    if (n >= NET_SOCKETS) return state;
    pthread_mutex_lock(&lock);
    if (sockets[n].state == CONNECTING) state = NET_BUSY;
    if (sockets[n].state == OPEN) state = NET_OPEN;
    if (sockets[n].state == FAILED) {
        state = NET_FAILED;
        *error = sockets[n].error;
    }
    pthread_mutex_unlock(&lock);
    return state;
}

int32_t net_read(uint32_t n, void *bytes, size_t size, const char **error)
{
    struct Socket *s = hold(n, error);
    if (!s) return NET_ERROR;
    if (s->fd < 0 || s->listens) { *error = "nothing can be read from this socket"; return let_go(NET_ERROR); }
    if (s->tls) {
        int32_t got = tls_read(s->tls, bytes, size, error);
        return got == NET_WAIT ? want(s, false) : let_go(got);
    }
    ssize_t got = recv(s->fd, bytes, size, 0);
    if (got >= 0) return let_go((int32_t)got);
    if (would_wait(errno)) return want(s, false);
    *error = reason(errno);
    return let_go(NET_ERROR);
}

int32_t net_write(uint32_t n, const void *bytes, size_t size, const char **error)
{
    struct Socket *s = hold(n, error);
    if (!s) return NET_ERROR;
    if (s->fd < 0 || s->listens) { *error = "nothing can be sent to this socket"; return let_go(NET_ERROR); }
    if (s->tls) {
        int32_t sent = tls_write(s->tls, bytes, size, error);
        return sent == NET_WAIT ? want(s, true) : let_go(sent);
    }
    ssize_t sent = send(s->fd, bytes, size, MSG_NOSIGNAL);
    if (sent >= 0) return let_go((int32_t)sent);
    if (would_wait(errno)) return want(s, true);
    *error = reason(errno);
    return let_go(NET_ERROR);
}

int32_t net_receive(uint32_t n, void *bytes, size_t size, char *from, uint16_t *port, const char **error)
{
    struct sockaddr_in other = {0};
    socklen_t length = sizeof other;
    struct Socket *s = hold(n, error);
    if (!s) return NET_ERROR;
    if (s->kind != NET_UDP) { *error = "this is not a UDP socket"; return let_go(NET_ERROR); }
    ssize_t got = recvfrom(s->fd, bytes, size, 0, (struct sockaddr *)&other, &length);
    if (got < 0) {
        if (would_wait(errno)) return want(s, false);
        *error = reason(errno);
        return let_go(NET_ERROR);
    }
    inet_ntop(AF_INET, &other.sin_addr, from, NET_ADDRESS);
    *port = ntohs(other.sin_port);
    return let_go((int32_t)got);
}

int32_t net_send(uint32_t n, const void *bytes, size_t size, const char *to, uint16_t port, const char **error)
{
    struct sockaddr_in other = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (!inet_aton(to, &other.sin_addr)) { *error = "this is not an address, such as 192.168.1.20"; return NET_ERROR; }
    struct Socket *s = hold(n, error);
    if (!s) return NET_ERROR;
    if (s->kind != NET_UDP) { *error = "this is not a UDP socket"; return let_go(NET_ERROR); }
    ssize_t sent = sendto(s->fd, bytes, size, MSG_NOSIGNAL, (struct sockaddr *)&other, sizeof other);
    if (sent >= 0) return let_go((int32_t)sent);
    if (would_wait(errno)) return want(s, true);
    *error = reason(errno);
    return let_go(NET_ERROR);
}

bool net_ends(uint32_t n, uint16_t *port, char *other, uint16_t *other_port)
{
    const char *error;
    struct sockaddr_in a = {0};
    socklen_t size = sizeof a;
    struct Socket *s = hold(n, &error);
    if (!s) return false;
    *port = *other_port = 0;
    other[0] = 0;
    if (s->fd < 0) memcpy(other, s->host, NET_ADDRESS); /* only its address was wanted */
    if (s->fd >= 0 && !getsockname(s->fd, (struct sockaddr *)&a, &size)) *port = ntohs(a.sin_port);
    size = sizeof a;
    if (s->fd >= 0 && !s->listens && !getpeername(s->fd, (struct sockaddr *)&a, &size)) {
        inet_ntop(AF_INET, &a.sin_addr, other, NET_ADDRESS);
        *other_port = ntohs(a.sin_port);
    }
    let_go(0);
    return true;
}

void net_close(uint32_t n)
{
    if (n >= NET_SOCKETS) return;
    pthread_mutex_lock(&lock);
    struct Socket *s = &sockets[n];
    if (s->state == CONNECTING) s->state = GIVEN_UP;
    else if (s->state == FAILED) s->state = FREE;
    else if (s->state == OPEN) {
        if (s->tls) tls_close(s->tls);
        s->tls = NULL;
        s->state = ENDING;
        ring();
    }
    pthread_mutex_unlock(&lock);
}
