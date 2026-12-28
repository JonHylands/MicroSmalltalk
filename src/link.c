#include "hal.h"
#include "link.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Packets ------------------------------------------------------------ */

static const uint8_t magic[4] = {1, 'm', 's', 't'};

static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> i * 8); }
static uint32_t check_more(uint32_t h, const uint8_t *p, uint32_t n)
{
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

/* The receiver may be another thread, or on another core. */
bool link_ready(const Link *l) { return __atomic_load_n(&l->ready, __ATOMIC_ACQUIRE); }
void link_done(Link *l) { __atomic_store_n(&l->ready, false, __ATOMIC_RELEASE); }

uint32_t link_feed(Link *l, uint8_t c, uint32_t now_ms, uint8_t text[4])
{
    if (l->pos >= 4 && now_ms - l->last_ms > 1000) l->pos = 0; /* the rest never came */
    l->last_ms = now_ms;
    if (l->pos < 4) {
        if (c == magic[l->pos]) {
            l->pos++;
            return 0;
        }
        /* It only looked like a packet. */
        uint32_t n = l->pos;
        memcpy(text, magic, n);
        l->pos = c == magic[0];
        if (!l->pos) text[n++] = c;
        return n;
    }
    uint32_t at = l->pos++ - 4;
    if (at < 6) {
        l->head[at] = c;
        if (at == 5) {
            l->size = get32(l->head + 2);
            if (l->size > 1u << 20) l->pos = 0; /* nonsense */
        }
        return 0;
    }
    at -= 6;
    /* What comes too early is skipped, and not answered. */
    if (at < l->size) {
        if (l->size <= l->cap && !link_ready(l)) l->buf[at] = c;
        return 0;
    }
    l->head[6 + at - l->size] = c;
    if (at - l->size < 3) return 0;
    l->pos = 0;
    if (link_ready(l)) return 0;
    if (l->size > l->cap) l->head[1] = LINK_TOO_LONG;
    else if (check_more(check_more(2166136261u, l->head, 6), l->buf, l->size) != get32(l->head + 6)) return 0;
    l->seq = l->head[0];
    l->op = l->head[1];
    __atomic_store_n(&l->ready, true, __ATOMIC_RELEASE);
    return 0;
}

void link_send(Sink sink, void *ctx, uint8_t seq, uint8_t op, const void *data, uint32_t n)
{
    uint8_t head[10], sum[4];
    memcpy(head, magic, 4);
    head[4] = seq;
    head[5] = op;
    put32(head + 6, n);
    put32(sum, check_more(check_more(2166136261u, head + 4, 6), data, n));
    sink(ctx, (const char *)head, sizeof head);
    if (n) sink(ctx, data, n);
    sink(ctx, (const char *)sum, sizeof sum);
}

/* ---- Requests ----------------------------------------------------------- */

const char *next_string(VM *vm, Request *r)
{
    const uint8_t *s = r->in, *zero = memchr(s, 0, (size_t)(r->end - s));
    if (!zero) vm_error(vm, "bad request");
    r->in = zero + 1;
    return (const char *)s;
}

void add(Request *r, const void *data, size_t n)
{
    if (r->n + n > r->cap) {
        size_t cap = (r->n + n) * 2 + 256;
        char *p = realloc(r->out, cap);
        if (!p) { r->full = true; return; }
        r->out = p;
        r->cap = cap;
    }
    memcpy(r->out + r->n, data, n);
    r->n += n;
}
void add_string(Request *r, const char *s) { add(r, s, strlen(s) + 1); }
void add_oop(Request *r, const VM *vm, oop o) { add(r, om_bytes(vm, o), om_size(vm, o)); add(r, "", 1); }

static char origin(const VM *vm, oop m)
{
    if (om_permanent(vm, m >> 2)) return in_firmware(vm, m) ? ORIGIN_FIRMWARE : ORIGIN_BUNDLE;
    return method_typed(vm, m) ? ORIGIN_TYPED : ORIGIN_LINK;
}

static oop read_class(VM *vm, Request *r)
{
    oop cls = find_class(vm, next_string(vm, r));
    return *next_string(vm, r) == 'c' ? class_of(vm, cls) : cls;
}

static void list_class(VM *vm, Request *r)
{
    oop cls = find_class(vm, next_string(vm, r)), super = om_get(vm, cls, CLASS_SUPER), vars = om_get(vm, cls, CLASS_INSTVARS);
    if (super != OOP_NIL) add_oop(r, vm, om_get(vm, super, CLASS_NAME));
    else add_string(r, "nil");
    for (uint32_t i = 0; vars != OOP_NIL && i < om_size(vm, vars); i++) {
        if (i) add(r, " ", 1);
        add(r, om_bytes(vm, om_get(vm, vars, i)), om_size(vm, om_get(vm, vars, i)));
    }
    add_string(r, "");
    for (int side = 0; side < 2; side++) {
        oop dict = om_get(vm, side ? class_of(vm, cls) : cls, CLASS_METHODS);
        if (dict == OOP_NIL) continue;
        for (uint32_t i = 1; i < om_size(vm, dict); i += 2) {
            oop sel = om_get(vm, dict, i), m = om_get(vm, dict, i + 1);
            if (sel == OOP_NIL) continue;
            char hash[16], from[2] = {origin(vm, m)};
            snprintf(hash, sizeof hash, "%08x", (unsigned)method_hash(vm, m));
            add_string(r, side ? "c" : "i");
            add_string(r, from);
            add_string(r, hash);
            add_oop(r, vm, sel);
        }
    }
}

/* The methods that were typed at the prompt and are still in use. Answers a
 * number that changes when they do. */
static uint32_t typed_methods(VM *vm, Request *r)
{
    uint32_t sum = 0;
    for (oop m = om_next(vm, OOP_NONE); m != OOP_NONE; m = om_next(vm, m)) {
        if (om_format(vm, m) != FMT_METHOD || !method_typed(vm, m)) continue;
        oop cls = om_get(vm, m, METHOD_CLASS), sel = om_get(vm, m, METHOD_SELECTOR);
        oop dict = om_get(vm, cls, CLASS_METHODS);
        if (dict == OOP_NIL || idict_get(vm, dict, sel) != m) continue;
        sum += method_hash(vm, m) | 1u;
        if (!r) continue;
        bool meta = class_of(vm, cls) == vm->cls[C_Metaclass];
        add_oop(r, vm, om_get(vm, meta ? om_get(vm, cls, META_THIS_CLASS) : cls, CLASS_NAME));
        add_string(r, meta ? "c" : "i");
        add_oop(r, vm, sel);
        add_oop(r, vm, om_get(vm, m, METHOD_SOURCE));
    }
    return sum;
}

/* ---- Files --------------------------------------------------------------- */

static void list_board_files(Request *r)
{
    Setting s;
    char size[16];
    for (uint32_t i = 0; file_at(i, &s); i++) {
        add(r, s.name, s.name_size);
        add(r, "", 1);
        snprintf(size, sizeof size, "%u", (unsigned)s.value_size);
        add_string(r, size);
    }
}

static uint32_t next_number(VM *vm, Request *r, int base) { return (uint32_t)strtoul(next_string(vm, r), NULL, base); }

static void read_board_file(VM *vm, Request *r)
{
    const char *name = next_string(vm, r);
    uint32_t at = next_number(vm, r, 10), count = next_number(vm, r, 10);
    Setting s;
    char text[16];
    if (!file_get(name, strlen(name), &s)) vm_error(vm, "there is no file %.63s", name);
    snprintf(text, sizeof text, "%u", (unsigned)s.value_size);
    add_string(r, text);
    snprintf(text, sizeof text, "%08x", at ? 0 : (unsigned)hash_bytes(s.value, s.value_size));
    add_string(r, at ? "" : text);
    if (at > s.value_size) at = s.value_size;
    add(r, s.value + at, count < s.value_size - at ? count : s.value_size - at);
}

static void write_board_file(VM *vm, Request *r)
{
    char what = *next_string(vm, r);
    const char *name = next_string(vm, r), *error;
    uint32_t size = next_number(vm, r, 10), hash = next_number(vm, r, 16), handle = next_number(vm, r, 10), at = next_number(vm, r, 10);
    Setting s;
    if (what != 'w' && file_get(name, strlen(name), &s) && s.value_size == size && hash_bytes(s.value, size) == hash) {
        if (what == 'b') add_string(r, "");
        return; /* it is like that already, perhaps because this is a repetition */
    }
    if (what == 'b') {
        char text[16];
        error = file_begin(name, strlen(name), NULL, size, &handle);
        snprintf(text, sizeof text, "%u", (unsigned)handle);
        if (!error) add_string(r, text);
    } else if (what == 'w') {
        error = file_piece(handle, at, r->in, (size_t)(r->end - r->in));
    } else {
        bool arrived = file_unfinished(handle, &s) && s.value_size == size && hash_bytes(s.value, size) == hash;
        error = arrived ? file_finish(handle) : "the file did not arrive completely";
    }
    if (error) vm_error(vm, "%s", error);
}

const char *vm_machine = "Linux";

static void carry_out(VM *vm, void *ctx)
{
    Request *r = ctx;
    char text[80];
    switch (r->op) {
    case LINK_INFO:
        add_string(r, LINK_PROTOCOL);
        add_string(r, MST_VERSION);
        for (uint32_t i = 0; i < MAX_LAYERS; i++) {
            snprintf(text, sizeof text, "%08x", i < vm->nlayers ? (unsigned)vm->layers[i]->checksum : 0);
            add_string(r, text);
        }
        snprintf(text, sizeof text, "%u", (unsigned)typed_methods(vm, NULL)); /* 0 if there are none */
        add_string(r, text);
        snprintf(text, sizeof text, "%u", (unsigned)(hal_microseconds() / 1000));
        add_string(r, text);
        add_string(r, vm_machine);
        break;
    case LINK_LIST: list_class(vm, r); break;
    case LINK_CLASS: {
        const char *name = next_string(vm, r), *super = next_string(vm, r), *vars = next_string(vm, r);
        oop s = strcmp(super, "nil") == 0 ? OOP_NIL : find_class(vm, super);
        if (s == OOP_NIL) vm_error(vm, "a class needs a superclass");
        /* Classes are always reachable, but a new name is not. */
        oop symbol = intern_z(vm, name);
        push(vm, symbol);
        new_class(vm, symbol, s, vars, (uint32_t)strlen(vars));
        break;
    }
    case LINK_GLOBAL: {
        oop name = intern_z(vm, next_string(vm, r));
        if (idict_get(vm, vm->globals, name) == OOP_NONE) define_global(vm, name, OOP_NIL);
        break;
    }
    case LINK_METHOD: {
        oop cls = read_class(vm, r);
        int line = atoi(next_string(vm, r));
        const char *src = next_string(vm, r);
        vm->line_offset = line > 0 ? line - 1 : 0;
        compile_method(vm, cls, src, strlen(src));
        break;
    }
    case LINK_REMOVE: {
        oop cls = read_class(vm, r);
        remove_method(vm, cls, intern_z(vm, next_string(vm, r)));
        break;
    }
    case LINK_TYPED: typed_methods(vm, r); break;
    case LINK_FILES: list_board_files(r); break;
    case LINK_FILE_READ: read_board_file(vm, r); break;
    case LINK_FILE_WRITE: write_board_file(vm, r); break;
    case LINK_FILE_REMOVE: {
        const char *name = next_string(vm, r), *error = file_remove(name, strlen(name));
        if (error) vm_error(vm, "%s", error);
        break;
    }
    case LINK_TOO_LONG: vm_error(vm, "this is too long for the board's memory");
    default: if (!debug_request(vm, r)) vm_error(vm, "unknown request; are the board and mstlink the same version?");
    }
}

void link_serve(VM *vm, Link *l, bool running, Sink sink, void *ctx)
{
    vm->request = false;
    if (!link_ready(l)) return;
    Request r = {.in = l->buf, .end = l->buf + (l->op == LINK_TOO_LONG ? 0 : l->size), .op = l->op};
    if (!running) vm->sp = vm->nframes = 0; /* left over from an error */
    vm->from_link = true;
    bool ok = vm_inside(vm, carry_out, &r);
    vm->line_offset = 0;
    vm->from_link = false;
    const char *error = r.full ? "no memory for the answer" : vm->error;
    ok = ok && !r.full;
    link_send(sink, ctx, l->seq, ok ? LINK_OK : LINK_ERROR, ok ? r.out : error, (uint32_t)(ok ? r.n : strlen(error)));
    free(r.out);
    link_done(l);
}
