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
                        * that changes with the methods typed (0: none), ms since boot, what it runs on */
    LINK_LIST = 'L',   /* class -> superclass, variables, then per method: side, origin, hash, selector */
    LINK_CLASS = 'C',  /* class, superclass, variables: define or change */
    LINK_GLOBAL = 'G', /* name: define unless it exists */
    LINK_METHOD = 'M', /* class, side, line number, source */
    LINK_REMOVE = 'R', /* class, side, selector */
    LINK_TYPED = 'T',  /* -> per method typed at the prompt: class, side, selector, source */
    /* For the debugger, see debug.c. A handle is a number that stands for an
     * object; the VM keeps those alive that it has told about. "" instead of one:
     * a number or character, which its text describes completely. */
    LINK_PROCESSES = 'P', /* seconds -> per process: handle, name, priority, state, stops, error. Until these are
                           * over, or 'P' comes again, errors and halt suspend processes. 0: goodbye */
    LINK_STACK = 'S',     /* process -> number of frames, then for up to 60, newest first: number, m or b (block),
                           * class, selector ("" for typed code) */
    LINK_FRAME = 'F',     /* process, frame -> source, start and end of the current statement in it ("" if unknown),
                           * then self and the variables: name, handle, text */
    LINK_OBJECT = 'O',    /* handle, first, count -> class, text, number of parts, then those: name, handle, text */
    LINK_ACTION = 'A',    /* process, stops (see P), action, frame: s suspend, r resume, t terminate, i step into, v over,
                           * o out of, b restart frame. Ignored if stops has changed */
    LINK_EVALUATE = 'E',  /* new number, process or "", frame, code: start this -> process */
    LINK_RESULT = 'V',    /* that number -> running, or done, handle, text; or error, text */
    LINK_FORGET = 'H',    /* all handles */
    /* For files, see lib/File.st. Hashes are those of hash_bytes, in hexadecimal. */
    LINK_FILES = 'D',       /* -> per file: name, size */
    LINK_FILE_READ = 'Y',   /* name, position from 0, count -> size, hash of all ("" unless position is 0), then the bytes */
    LINK_FILE_WRITE = 'W',  /* what, name, size, hash, handle, position, then bytes. what: b begin -> handle, or ""
                             * if the file is like that already; w write these bytes; f finish: now it counts */
    LINK_FILE_REMOVE = 'X', /* name, which need not be there */
    LINK_TOO_LONG = 0,    /* never sent: this was one, but larger than cap */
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

/* Between link.c and debug.c */
typedef struct {
    const uint8_t *in, *end;
    uint8_t op;
    char *out;
    size_t n, cap;
    bool full; /* no memory for the answer */
} Request;
const char *next_string(VM *vm, Request *r);
void add(Request *r, const void *data, size_t n);
void add_string(Request *r, const char *s);
void add_oop(Request *r, const VM *vm, oop o); /* a String or Symbol */
bool debug_request(VM *vm, Request *r); /* false: it is not one of these */

#endif
