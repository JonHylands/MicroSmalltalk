#define _GNU_SOURCE
#include "web.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_CLIENTS (WEB_POLLS - 1)
#define MAX_HEAD 16384
#define MAX_BODY 200000

typedef struct { int fd; char *buf; size_t n, body, size; bool ready; unsigned long age; } Client;
static Client clients[MAX_CLIENTS];
static int listener = -1, port_number;

bool web_open(int port)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    int yes = 1;
    for (int i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    port_number = port;
    listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listener < 0) return false;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(listener, (struct sockaddr *)&a, sizeof a) == 0 && listen(listener, 16) == 0) return true;
    int error = errno;
    close(listener);
    listener = -1;
    errno = error;
    return false;
}

static void drop(Client *c)
{
    close(c->fd);
    free(c->buf);
    *c = (Client){.fd = -1};
}

int web_polls(struct pollfd polls[WEB_POLLS])
{
    int n = 0;
    if (listener < 0) return 0;
    polls[n++] = (struct pollfd){listener, POLLIN, 0};
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0 && !clients[i].ready) polls[n++] = (struct pollfd){clients[i].fd, POLLIN, 0};
    return n;
}

/* The value of a header, ending at \r; NULL if it is not there. */
static const char *header(const char *head, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = strstr(head, "\r\n"); p && p[2]; p = strstr(p + 2, "\r\n"))
        if (strncasecmp(p + 2, name, n) == 0 && p[2 + n] == ':') return p + 3 + n + strspn(p + 3 + n, " \t");
    return NULL;
}
static bool is_value(const char *value, const char *want)
{
    size_t n = strlen(want);
    return value && strncmp(value, want, n) == 0 && value[n] == '\r';
}

/* Other web sites can make a browser send requests here. Those have another
 * Origin, or, if they play tricks with DNS, another Host. */
static bool from_our_page(const char *head)
{
    static const char *const names[] = {"localhost", "127.0.0.1"};
    const char *host = header(head, "Host"), *origin = header(head, "Origin");
    for (int i = 0; i < 2; i++) {
        char want[60];
        snprintf(want, sizeof want, "http://%s:%d", names[i], port_number);
        if (is_value(host, want + 7)) return !origin || is_value(origin, want);
    }
    return false;
}

static void refuse(Client *c, int status, const char *why)
{
    WebRequest r = {.fd = c->fd};
    web_reply(&r, status, "text/plain", "", why, strlen(why));
}

static void receive(Client *c)
{
    char buf[16384];
    ssize_t got = recv(c->fd, buf, sizeof buf, 0);
    if (got < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (got <= 0) { drop(c); return; }
    c->buf = realloc(c->buf, c->n + (size_t)got + 1);
    if (!c->buf) { fputs("out of memory\n", stderr); exit(1); }
    memcpy(c->buf + c->n, buf, (size_t)got);
    c->n += (size_t)got;
    c->buf[c->n] = 0;
    if (!c->body) {
        char *end = strstr(c->buf, "\r\n\r\n");
        if (!end) {
            if (c->n > MAX_HEAD || memchr(c->buf, 0, c->n)) drop(c);
            return;
        }
        c->body = (size_t)(end + 4 - c->buf);
        end[2] = 0; /* what follows is not a header */
        const char *length = header(c->buf, "Content-Length");
        c->size = length ? strtoul(length, NULL, 10) : 0;
        if (!from_our_page(c->buf)) { refuse(c, 403, "This is only for its own page."); return; }
        if (c->size > MAX_BODY) { refuse(c, 413, "This is too long."); return; }
    }
    c->ready = c->n >= c->body + c->size;
}

void web_receive(void)
{
    static unsigned long age;
    if (listener < 0) return;
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && !clients[i].ready) receive(&clients[i]);
    for (;;) {
        int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) return;
        /* Browsers open connections just in case; the oldest of those has to go. */
        Client *c = NULL;
        for (int i = 0; i < MAX_CLIENTS && !(c && c->fd < 0); i++)
            if (clients[i].fd < 0 || (!clients[i].ready && (!c || clients[i].age < c->age))) c = &clients[i];
        if (!c) { close(fd); continue; }
        if (c->fd >= 0) drop(c);
        *c = (Client){.fd = fd, .age = ++age};
    }
}

bool web_next(WebRequest *r)
{
    Client *c = NULL;
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0 && clients[i].ready && (!c || clients[i].age < c->age)) c = &clients[i];
    if (!c) return false;
    char *line = c->buf, *path = strchr(line, ' ');
    *strstr(line, "\r\n") = 0;
    if (!path) { drop(c); return web_next(r); }
    *path++ = 0;
    path[strcspn(path, " ")] = 0;
    char *query = strchr(path, '?');
    if (query) *query++ = 0;
    c->buf[c->body + c->size] = 0;
    *r = (WebRequest){c->fd, line, path, query ? query : "", c->buf + c->body, c->size};
    return true;
}

static bool send_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t sent = send(fd, s, n, MSG_NOSIGNAL);
        if (sent > 0) {
            s += sent;
            n -= (size_t)sent;
        } else if (sent < 0 && errno == EAGAIN) {
            struct pollfd p = {fd, POLLOUT, 0};
            if (poll(&p, 1, 2000) <= 0) return false;
        } else if (sent == 0 || errno != EINTR) {
            return false;
        }
    }
    return true;
}

void web_reply(const WebRequest *r, int status, const char *type, const char *headers, const char *body, size_t n)
{
    char head[1000];
    int size = snprintf(head, sizeof head,
                        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n"
                        "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n%s\r\n",
                        status, status == 200 ? "OK" : "Error", type, n, headers);
    if (send_all(r->fd, head, (size_t)size) && send_all(r->fd, body, n)) shutdown(r->fd, SHUT_WR);
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd == r->fd) drop(&clients[i]);
}
