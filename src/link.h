/* The live link: how mstlink on the PC talks to a running VM, through the
 * same serial line as the prompt. A packet is
 *
 *     01 'm' 's' 't'  sequence  operation  length (4)  data  checksum (4)
 *
 * with integers little-endian, and the checksum covering everything between
 * the magic and itself. Everything else on the line is ordinary text. The PC
 * asks, the VM answers with the same sequence number and LINK_OK, or with
 * LINK_ERROR and a message. Every request can safely be repeated, so what gets
 * lost is just sent again. */
#ifndef MST_LINK_H
#define MST_LINK_H

#include "vm.h"

#define LINK_PROTOCOL "1"

/* Requests. Strings in the data end with a 0 byte, `side` is "i" for
 * instance or "c" for class methods, numbers are in decimal. */
enum {
    LINK_INFO = 'I',   /* -> protocol, version, checksums of firmware and bundle, a number
                        * that changes with the methods typed (0: none), ms since boot */
    LINK_LIST = 'L',   /* class -> superclass, variables, then per method: side, origin, hash, selector */
    LINK_CLASS = 'C',  /* class, superclass, variables: define or change */
    LINK_GLOBAL = 'G', /* name: define unless it exists */
    LINK_METHOD = 'M', /* class, side, line number, source */
    LINK_REMOVE = 'R', /* class, side, selector */
    LINK_TYPED = 'T',  /* -> per method typed at the prompt: class, side, selector, source */
    LINK_OK = 'k', LINK_ERROR = 'e'
};
/* Where a method came from */
enum { ORIGIN_FIRMWARE = 'f', ORIGIN_BUNDLE = 'b', ORIGIN_LINK = 'l', ORIGIN_TYPED = 't' };

typedef struct {
    uint8_t *buf; /* set these two; the rest starts out as 0 */
    uint32_t cap;
    uint32_t pos, size, last_ms;
    uint8_t head[10], seq, op;
    bool ready;   /* a packet is waiting in buf; other packets are dropped */
} Link;

/* Take a received byte. Answers how many bytes turned out to be ordinary
 * text, and puts those into text. Sets link->ready after a whole packet. */
uint32_t link_feed(Link *link, uint8_t byte, uint32_t now_ms, uint8_t text[4]);
bool link_ready(const Link *link);
void link_done(Link *link); /* finished with the packet; ready for another */
void link_send(Sink sink, void *ctx, uint8_t seq, uint8_t op, const void *data, uint32_t n);

/* If a request is waiting, carry it out and send the answer. Call this from
 * the VM's own thread: at the prompt with running false, and from vm->serve with
 * running true. */
void link_serve(VM *vm, Link *link, bool running, Sink sink, void *ctx);

#endif
