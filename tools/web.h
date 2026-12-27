/* A very small web server, for the browser on this computer only. Host only. */
#ifndef MST_WEB_H
#define MST_WEB_H

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>

#define WEB_POLLS 17

typedef struct {
    int fd;
    const char *method, *path; /* the path without its query, */
    const char *query;         /* which is here, or "" */
    const char *body;          /* with a 0 after it */
    size_t size;
} WebRequest;

bool web_open(int port); /* false: see errno */
/* What poll() should watch; answers how many. Afterwards, give them to web_receive. */
int web_polls(struct pollfd polls[WEB_POLLS]);
void web_receive(void);
bool web_next(WebRequest *r); /* false: no complete request is waiting */
/* headers: more of them, each with \r\n, or "". This finishes the request. */
void web_reply(const WebRequest *r, int status, const char *type, const char *headers, const char *body, size_t n);

#endif
