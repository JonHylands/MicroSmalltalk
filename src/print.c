/* printString in C. Never allocates while printing. Once there are blocks
 * and streams this moves to Smalltalk as printOn:. */
#include "vm.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Arrays can contain themselves, so both nesting and total length are
 * capped. Longer output ends in "...". */
#define MAX_DEPTH 4
#define MAX_PRINT 4096

typedef struct { const VM *vm; Sink sink; void *ctx; uint32_t left; } Printer;

static void put(Printer *p, const char *s, size_t n)
{
    if (p->left == 0) return;
    bool cut = n >= p->left;
    if (cut) n = p->left;
    p->sink(p->ctx, s, n);
    p->left -= (uint32_t)n;
    if (cut) p->sink(p->ctx, "...", 3);
}

static void print_at(Printer *p, oop o, int depth);
static void puts_to(Printer *p, const char *s) { put(p, s, strlen(s)); }

void class_name(const VM *vm, oop cls, char *buf, size_t size)
{
    bool meta = class_of(vm, cls) == vm->cls[C_Metaclass];
    if (meta) cls = om_get(vm, cls, META_THIS_CLASS);
    oop name = om_get(vm, cls, CLASS_NAME);
    snprintf(buf, size, "%.*s%s", (int)om_size(vm, name), (const char *)om_bytes(vm, name), meta ? " class" : "");
}

static void print_quoted(Printer *p, oop o)
{
    const VM *vm = p->vm;
    const char *s = (const char *)om_bytes(vm, o);
    put(p, "'", 1);
    for (uint32_t i = 0; i < om_size(vm, o) && p->left; i++) {
        put(p, s + i, 1);
        if (s[i] == '\'') put(p, "'", 1);
    }
    put(p, "'", 1);
}

/* Can this symbol be written after # without quotes? */
static bool plain_symbol(const uint8_t *s, uint32_t n)
{
    if (n == 0) return false;
    if (isalpha(s[0]) || s[0] == '_') {
        bool colons = memchr(s, ':', n) != NULL;
        if (colons && s[n - 1] != ':') return false;
        for (uint32_t i = 1; i < n; i++) {
            if (s[i - 1] == ':' && !(isalpha(s[i]) || s[i] == '_')) return false;
            if (!isalnum(s[i]) && s[i] != '_' && s[i] != ':') return false;
        }
        return true;
    }
    if (n == 1 && s[0] == '|') return true;
    for (uint32_t i = 0; i < n; i++)
        if (!s[i] || !strchr("+-*/\\~<>=@%&?,", s[i])) return false;
    return true;
}

/* How many entries this Dictionary has, or -1 if it is not in order. */
static int32_t dictionary_count(const VM *vm, oop o)
{
    if (om_size(vm, o) <= DICTIONARY_COUNT) return -1;
    oop keys = om_get(vm, o, DICTIONARY_KEYS), values = om_get(vm, o, DICTIONARY_VALUES), count = om_get(vm, o, DICTIONARY_COUNT);
    if (!is_obj(keys) || !is_obj(values) || !is_int(count)) return -1;
    if (class_of(vm, keys) != vm->cls[C_Array] || class_of(vm, values) != vm->cls[C_Array]) return -1;
    int32_t n = oop_int(count);
    return n < 0 || (uint32_t)n > om_size(vm, keys) || (uint32_t)n > om_size(vm, values) ? -1 : n;
}

static void print_at(Printer *p, oop o, int depth)
{
    const VM *vm = p->vm;
    char buf[80];
    if (is_int(o)) {
        snprintf(buf, sizeof buf, "%ld", (long)oop_int(o));
        puts_to(p, buf);
        return;
    }
    if (is_float(o)) {
        float_print(o, buf);
        puts_to(p, buf);
        return;
    }
    if (is_char(o)) {
        uint32_t c = oop_char(o);
        if (c > 32 && c < 127) snprintf(buf, sizeof buf, "$%c", (char)c);
        else snprintf(buf, sizeof buf, "%lu asCharacter", (unsigned long)c);
        puts_to(p, buf);
        return;
    }
    if (o == OOP_NIL) { puts_to(p, "nil"); return; }
    if (o == OOP_TRUE) { puts_to(p, "true"); return; }
    if (o == OOP_FALSE) { puts_to(p, "false"); return; }

    oop cls = class_of(vm, o);
    if (cls == vm->cls[C_String]) {
        print_quoted(p, o);
    } else if (cls == vm->cls[C_Symbol]) {
        put(p, "#", 1);
        if (plain_symbol(om_bytes(vm, o), om_size(vm, o)))
            put(p, (const char *)om_bytes(vm, o), om_size(vm, o));
        else
            print_quoted(p, o);
    } else if (cls == vm->cls[C_Array]) {
        if (depth >= MAX_DEPTH) { puts_to(p, "(...)"); return; }
        put(p, "(", 1);
        for (uint32_t i = 0; i < om_size(vm, o) && p->left; i++) {
            if (i) put(p, " ", 1);
            print_at(p, om_get(vm, o, i), depth + 1);
        }
        put(p, ")", 1);
    } else if (cls == vm->cls[C_Dictionary] && dictionary_count(vm, o) >= 0) {
        if (depth >= MAX_DEPTH) { puts_to(p, "a Dictionary(...)"); return; }
        oop keys = om_get(vm, o, DICTIONARY_KEYS), values = om_get(vm, o, DICTIONARY_VALUES);
        puts_to(p, "a Dictionary(");
        for (int32_t i = 0; i < dictionary_count(vm, o) && p->left; i++) {
            if (i) put(p, " ", 1);
            print_at(p, om_get(vm, keys, (uint32_t)i), depth + 1);
            puts_to(p, "->");
            print_at(p, om_get(vm, values, (uint32_t)i), depth + 1);
        }
        put(p, ")", 1);
    } else if (cls == vm->cls[C_ByteArray]) {
        puts_to(p, "#[");
        for (uint32_t i = 0; i < om_size(vm, o) && p->left; i++) {
            snprintf(buf, sizeof buf, i ? " %u" : "%u", om_bytes(vm, o)[i]);
            puts_to(p, buf);
        }
        put(p, "]", 1);
    } else if (is_class(vm, o)) {
        class_name(vm, o, buf, sizeof buf);
        puts_to(p, buf);
    } else if (cls == vm->cls[C_CompiledMethod] && om_get(vm, o, METHOD_CLASS) != OOP_NIL) {
        oop sel = om_get(vm, o, METHOD_SELECTOR);
        class_name(vm, om_get(vm, o, METHOD_CLASS), buf, sizeof buf);
        puts_to(p, buf);
        puts_to(p, ">>#");
        put(p, (const char *)om_bytes(vm, sel), om_size(vm, sel));
    } else if (cls == vm->cls[C_Process]) {
        oop name = om_get(vm, o, PROCESS_NAME);
        puts_to(p, "a Process (");
        if (is_obj(name) && om_format(vm, name) == FMT_BYTES) {
            put(p, (const char *)om_bytes(vm, name), om_size(vm, name));
            puts_to(p, ", ");
        }
        snprintf(buf, sizeof buf, "%ld, %s)", (long)oop_int(om_get(vm, o, PROCESS_PRIORITY)), process_state(vm, o));
        puts_to(p, buf);
    } else {
        class_name(vm, cls, buf, sizeof buf);
        puts_to(p, strchr("AEIOU", buf[0]) ? "an " : "a ");
        puts_to(p, buf);
    }
}

void print_oop(const VM *vm, oop o, Sink sink, void *ctx)
{
    Printer p = {vm, sink, ctx, MAX_PRINT};
    print_at(&p, o, 0);
}

typedef struct { uint8_t *out; uint32_t n; } Buffer;

static void buffer_sink(void *ctx, const char *s, size_t n)
{
    Buffer *b = ctx;
    if (b->out) memcpy(b->out + b->n, s, n);
    b->n += (uint32_t)n;
}

/* Print twice: once to measure, once to fill the new string. */
oop print_string(VM *vm, oop o)
{
    Buffer b = {NULL, 0};
    print_oop(vm, o, buffer_sink, &b);
    oop r = om_alloc(vm, vm->cls[C_String], FMT_BYTES, b.n);
    b = (Buffer){om_bytes(vm, r), 0};
    print_oop(vm, o, buffer_sink, &b);
    return r;
}

typedef struct { char *buf; uint32_t n; } Text;
static void text_sink(void *ctx, const char *s, size_t n)
{
    Text *t = ctx;
    memcpy(t->buf + t->n, s, n);
    t->n += (uint32_t)n;
    t->buf[t->n] = 0;
}
void print_brief(const VM *vm, oop o, char *buf, uint32_t size)
{
    Text t = {buf, 0};
    buf[0] = 0;
    print_at(&(Printer){vm, text_sink, &t, size - 4}, o, 0); /* leaves room for ... */
}

/* ---- After a crash -------------------------------------------------------- */

typedef bool (*Readable)(const void *p, size_t n);

/* The header of an object, or NULL if this cannot be one of at least that many bytes. */
static const ObjHeader *found(const VM *vm, oop o, uint32_t bytes, Readable readable)
{
    if (!is_obj(o) || o >> 2 >= vm->ot_size || !readable(&vm->ot[o >> 2], sizeof vm->ot[0])) return NULL;
    const uint8_t *p = vm->ot[o >> 2];
    if ((uintptr_t)p & 3 || !readable(p, sizeof(ObjHeader) + bytes)) return NULL;
    return (const ObjHeader *)(const void *)p;
}
static oop field(const VM *vm, oop o, uint32_t i, Readable readable)
{
    const ObjHeader *h = found(vm, o, (i + 1) * 4, readable);
    return h ? ((const oop *)(h + 1))[i] : OOP_NONE;
}
static size_t add_name(const VM *vm, oop symbol, char *text, size_t at, size_t size, Readable readable)
{
    const ObjHeader *h = found(vm, symbol, 0, readable);
    if (!h || (h->info & 0xF) != FMT_BYTES || !readable(h + 1, h->info >> 8)) return at;
    const char *s = (const char *)(h + 1);
    for (uint32_t i = 0; i < h->info >> 8 && at + 1 < size; i++) text[at++] = s[i] < 32 || s[i] > 126 ? '?' : s[i];
    text[at] = 0;
    return at;
}
static size_t add_text(const char *s, char *text, size_t at, size_t size)
{
    while (*s && at + 1 < size) text[at++] = *s++;
    text[at] = 0;
    return at;
}

void vm_where(const VM *vm, char *text, size_t size, Readable readable)
{
    text[0] = 0;
    if (!vm || !readable(vm, sizeof *vm) || !vm->nframes || vm->nframes > MAX_FRAMES) return;
    const Frame *f = &vm->frames[vm->nframes - 1];
    oop selector = field(vm, f->method, METHOD_SELECTOR, readable);
    if (selector == OOP_NONE) return;
    size_t at = f->is_block ? add_text("[] in ", text, 0, size) : 0;
    if (selector == OOP_NIL) {
        add_text("the prompt", text, at, size);
        return;
    }
    oop cls = field(vm, f->method, METHOD_CLASS, readable), name = field(vm, cls, CLASS_NAME, readable);
    const ObjHeader *h = found(vm, name, 0, readable);
    bool meta = h && (h->info & 0xF) != FMT_BYTES; /* then it is the class */
    if (meta) name = field(vm, name, CLASS_NAME, readable);
    at = add_name(vm, name, text, at, size, readable);
    if (meta) at = add_text(" class", text, at, size);
    at = add_text(">>", text, at, size);
    add_name(vm, selector, text, at, size, readable);
}
