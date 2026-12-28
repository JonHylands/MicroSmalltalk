#include "build.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool fail(Builder *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static bool fail(Builder *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->error, sizeof b->error, fmt, ap);
    va_end(ap);
    return false;
}

static void *check_alloc(void *p)
{
    if (!p) { fputs("out of memory\n", stderr); exit(1); }
    return p;
}

/* ---- Reading class files ------------------------------------------------
 *
 * Smalltalk-80 chunk format: pieces of text that end with !, where a ! that
 * belongs to the text is doubled. The files are not executed, only read. The
 * chunks that have a meaning are
 *
 *     Object subclass: #Leg instanceVariableNames: 'angle'!
 *     Smalltalk at: #Legs put: nil!
 *     !Leg methodsFor: 'moving'!
 *     lift ...!
 *     lower ...! !
 */

typedef struct {
    char *text;        /* without outer space, ! no longer doubled; free it */
    size_t start, end; /* where that was in the file */
    int line;
    bool quoted;       /* the chunk is empty, right in front of another: !X methodsFor: */
} Chunk;

static bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* Reads from *p on; false at the end of the file. */
static bool read_chunk(Builder *b, const SourceFile *f, const char **p, int *line, Chunk *c, bool *ok)
{
    const char *s = *p;
    *ok = true;
    for (; space(*s); s++) *line += *s == '\n';
    *c = (Chunk){.start = (size_t)(s - f->text), .line = *line};
    if (!*s) { *p = s; return false; }
    const char *q = s;
    size_t n = 0;
    for (; *q && (*q != '!' || q[1] == '!'); q++, n++) {
        *line += *q == '\n';
        q += *q == '!';
    }
    if (!*q) {
        *ok = fail(b, "%s: line %d: there is no ! at the end of this", f->name, c->line);
        return false;
    }
    c->text = check_alloc(malloc(n + 1));
    char *to = c->text;
    for (const char *from = s; from < q; from++) {
        *to++ = *from;
        from += *from == '!';
    }
    while (to > c->text && space(to[-1])) to--;
    *to = 0;
    const char *end = q;
    while (end > s && space(end[-1])) end--;
    c->end = (size_t)(end - f->text);
    c->quoted = q == s;
    *p = q + 1;
    return true;
}

char *chunk_quote(const char *s, size_t n)
{
    char *out = check_alloc(malloc(2 * n + 1)), *to = out;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '!') *to++ = '!';
        *to++ = s[i];
    }
    *to = 0;
    return out;
}

/* Just enough of a tokenizer for definitions. */
typedef enum { TOK_END, TOK_NAME, TOK_KEYWORD, TOK_SYMBOL, TOK_STRING, TOK_OTHER } TokKind;
typedef struct { TokKind kind; char text[MAX_NAMES]; bool too_long; } Tok;
static bool name_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

static Tok next_tok(const char **p)
{
    Tok t = {.kind = TOK_OTHER};
    const char *s = *p;
    size_t n = 0;
    for (;;) {
        while (space(*s)) s++;
        if (*s != '"') break;
        const char *end = strchr(s + 1, '"');
        if (!end) return t;
        s = end + 1;
    }
    if (!*s) {
        t.kind = TOK_END;
    } else if (*s == '\'') {
        for (s++; *s && (*s != '\'' || s[1] == '\''); s++) {
            s += *s == '\'';
            if (n < sizeof t.text - 1) t.text[n++] = *s;
            else t.too_long = true;
        }
        if (*s) { t.kind = TOK_STRING; s++; }
    } else if (name_char(*s) || (*s == '#' && name_char(s[1]))) {
        t.kind = *s == '#' ? TOK_SYMBOL : TOK_NAME;
        for (s += *s == '#'; name_char(*s); s++) {
            if (n < 63) t.text[n++] = *s;
            else t.too_long = true;
        }
        if (*s == ':' && t.kind == TOK_NAME) { t.kind = TOK_KEYWORD; t.text[n++] = *s++; }
    }
    *p = s;
    return t;
}
static bool is_word(const Tok *t, TokKind kind, const char *text) { return t->kind == kind && strcmp(t->text, text) == 0; }

/* X or X class, then methodsFor: 'category' and perhaps more */
static bool methods_header(const char *s, BuiltMethod *m)
{
    Tok t = next_tok(&s);
    if (t.kind != TOK_NAME || t.too_long) return false;
    snprintf(m->class_name, sizeof m->class_name, "%.63s", t.text);
    t = next_tok(&s);
    m->meta = is_word(&t, TOK_NAME, "class");
    if (m->meta) t = next_tok(&s);
    if (!is_word(&t, TOK_KEYWORD, "methodsFor:")) return false;
    t = next_tok(&s);
    snprintf(m->category, sizeof m->category, "%.63s", t.text);
    return t.kind == TOK_STRING;
}

static bool class_definition(Builder *b, const SourceFile *f, const Chunk *c, const char *super, const char *s)
{
    ClassDef d = {.file = (size_t)(f - b->files), .start = c->start, .end = c->end, .comment_start = c->start};
    Tok t = next_tok(&s);
    if (t.kind != TOK_SYMBOL) return fail(b, "%s: line %d: subclass: needs a #Name", f->name, c->line);
    snprintf(d.super, sizeof d.super, "%.63s", super);
    snprintf(d.cls, sizeof d.cls, "%.63s", t.text);
    bool too_long = t.too_long;
    while ((t = next_tok(&s)).kind == TOK_KEYWORD) {
        Tok v = next_tok(&s);
        if (v.kind != TOK_STRING) return fail(b, "%s: line %d: %s needs a 'string'", f->name, c->line, t.text);
        if (!strcmp(t.text, "instanceVariableNames:")) {
            strcpy(d.vars, v.text);
            too_long |= v.too_long;
        } else if (!strcmp(t.text, "classVariableNames:") || !strcmp(t.text, "poolDictionaries:")) {
            if (v.text[strspn(v.text, " \t\r\n")]) return fail(b, "%s: line %d: %s is not supported", f->name, c->line, t.text);
        } else if (strcmp(t.text, "category:") && strcmp(t.text, "package:")) {
            return fail(b, "%s: line %d: %s is not part of a class definition", f->name, c->line, t.text);
        }
    }
    if (t.kind != TOK_END) return fail(b, "%s: line %d: this class definition is not understood", f->name, c->line);
    if (too_long) return fail(b, "%s: line %d: a name or list of names is too long", f->name, c->line);
    b->classes = check_alloc(realloc(b->classes, (b->nclasses + 1) * sizeof d));
    b->classes[b->nclasses++] = d;
    return true;
}

/* What is between the quotes, if s begins with a comment; it ends at *end. Free it. */
static char *leading_comment(const char *s, const char **end)
{
    const char *close = *s == '"' ? strchr(s + 1, '"') : NULL;
    if (!close) return NULL;
    *end = close + 1;
    return check_alloc(strndup(s + 1, (size_t)(close - s - 1)));
}

/* X comment: 'text', which may be longer than a Tok can hold */
static void class_comment(Builder *b, const char *cls, const char *s)
{
    ClassComment c;
    snprintf(c.cls, sizeof c.cls, "%.63s", cls);
    s += strcspn(s, "'");
    s += *s != 0;
    char *to = c.text = check_alloc(malloc(strlen(s) + 1));
    for (; *s && (*s != '\'' || s[1] == '\''); s++) {
        s += *s == '\'';
        *to++ = *s;
    }
    *to = 0;
    b->comments = check_alloc(realloc(b->comments, (b->ncomments + 1) * sizeof c));
    b->comments[b->ncomments++] = c;
}

/* Any chunk that is not about methods */
static bool definition(Builder *b, const SourceFile *f, const Chunk *c)
{
    const char *s = c->text;
    BuiltMethod m;
    if (methods_header(s, &m))
        return fail(b, "%s: line %d: methodsFor: needs a ! in front, and the methods before it have to end with ! !", f->name, c->line);
    Tok first = next_tok(&s), second = next_tok(&s);
    if (first.kind == TOK_END) return true; /* only a comment */
    if (first.kind == TOK_NAME && is_word(&second, TOK_KEYWORD, "subclass:")) return class_definition(b, f, c, first.text, s);
    if (first.kind == TOK_NAME && is_word(&second, TOK_KEYWORD, "comment:")) { class_comment(b, first.text, s); return true; }
    if (is_word(&first, TOK_NAME, "Smalltalk") && is_word(&second, TOK_KEYWORD, "at:")) {
        Tok name = next_tok(&s), put = next_tok(&s), nil = next_tok(&s), end = next_tok(&s);
        if (name.kind == TOK_SYMBOL && !name.too_long && is_word(&put, TOK_KEYWORD, "put:") && is_word(&nil, TOK_NAME, "nil") && end.kind == TOK_END) {
            Global g = {.file = (size_t)(f - b->files)};
            snprintf(g.name, sizeof g.name, "%.63s", name.text);
            b->globals = check_alloc(realloc(b->globals, (b->nglobals + 1) * sizeof g));
            b->globals[b->nglobals++] = g;
            return true;
        }
        return fail(b, "%s: line %d: a global is declared with Smalltalk at: #Name put: nil. Give it a value in a class-side initialize", f->name, c->line);
    }
    return fail(b, "%s: line %d: class files are read, not executed. They hold class definitions, globals, methods and comments", f->name, c->line);
}

static bool parse_file(Builder *b, size_t index)
{
    const SourceFile *f = &b->files[index];
    const char *p = f->text;
    int line = 1;
    Chunk c;
    bool ok;
    char *comment = NULL; /* the chunk before, if it was just that */
    size_t comment_start = 0;
    while (read_chunk(b, f, &p, &line, &c, &ok)) {
        if (!c.quoted) {
            const char *rest = c.text;
            char *own = leading_comment(c.text, &rest);
            size_t classes = b->nclasses;
            ok = definition(b, f, &c);
            if (own) {
                free(comment);
                comment = own;
                comment_start = c.start;
            }
            bool only_comment = own && !*rest;
            if (ok && b->nclasses > classes && comment) {
                ClassDef *d = &b->classes[b->nclasses - 1];
                d->comment = comment;
                d->comment_start = comment_start;
                comment = NULL;
            }
            if (!only_comment) { free(comment); comment = NULL; }
            free(c.text);
            if (!ok) { free(comment); return false; }
            continue;
        }
        free(comment);
        comment = NULL;
        free(c.text);
        BuiltMethod m = {.file = index, .section = c.start};
        size_t first = b->nmethods;
        if (!read_chunk(b, f, &p, &line, &c, &ok)) break;
        bool header = methods_header(c.text, &m);
        free(c.text);
        if (!header) return fail(b, "%s: line %d: expected something like !Leg methodsFor: 'moving'!", f->name, c.line);
        while (read_chunk(b, f, &p, &line, &c, &ok)) {
            if (c.quoted) { free(c.text); break; }
            m.source = c.text;
            m.length = (uint32_t)strlen(c.text);
            m.line = c.line;
            m.start = c.start;
            m.end = c.end;
            b->methods = check_alloc(realloc(b->methods, (b->nmethods + 1) * sizeof m));
            b->methods[b->nmethods++] = m;
        }
        if (!ok) return false;
        for (size_t i = first; i < b->nmethods; i++) b->methods[i].section_end = (size_t)(p - f->text);
    }
    free(comment);
    return ok;
}

bool build_add(Builder *b, const char *name, const char *text, size_t n)
{
    if (memchr(text, 0, n)) return fail(b, "%s: not a text file", name);
    b->files = check_alloc(realloc(b->files, (b->nfiles + 1) * sizeof *b->files));
    SourceFile *f = &b->files[b->nfiles++];
    f->name = check_alloc(strdup(name));
    f->text = check_alloc(malloc(n + 1));
    memcpy(f->text, text, n);
    f->text[n] = 0;
    return parse_file(b, b->nfiles - 1);
}

void build_free(Builder *b)
{
    for (size_t i = 0; i < b->nfiles; i++) {
        free(b->files[i].name);
        free(b->files[i].text);
    }
    for (size_t i = 0; i < b->nmethods; i++) free(b->methods[i].source);
    for (size_t i = 0; i < b->nclasses; i++) free(b->classes[i].comment);
    for (size_t i = 0; i < b->ncomments; i++) free(b->comments[i].text);
    free(b->files);
    free(b->comments);
    free(b->classes);
    free(b->globals);
    free(b->methods);
}

/* ---- Compiling ---------------------------------------------------------- */

static void define_class(VM *vm, void *ctx)
{
    const ClassDef *d = ctx;
    oop super = find_class(vm, d->super);
    new_class(vm, intern_z(vm, d->cls), super, d->vars, (uint32_t)strlen(d->vars));
}

static void declare_global(VM *vm, void *ctx)
{
    oop name = intern_z(vm, ((Global *)ctx)->name);
    if (idict_get(vm, vm->globals, name) == OOP_NONE) define_global(vm, name, OOP_NIL);
}

static void compile_one(VM *vm, void *ctx)
{
    BuiltMethod *m = ctx;
    oop cls = find_class(vm, m->class_name);
    if (m->meta) cls = class_of(vm, cls);
    m->method = compile_method(vm, cls, m->source, m->length);
    m->cls = cls;
    m->selector = om_get(vm, m->method, METHOD_SELECTOR);
}

static bool compile_methods(Builder *b)
{
    for (size_t i = 0; i < b->nmethods; i++) {
        BuiltMethod *m = &b->methods[i];
        const char *name = b->files[m->file].name;
        b->vm->line_offset = m->line - 1;
        bool ok = vm_try(b->vm, compile_one, m);
        b->vm->line_offset = 0;
        if (!ok && strncmp(b->vm->error, "line ", 5) == 0) return fail(b, "%s: %s", name, b->vm->error);
        if (!ok) return fail(b, "%s: line %d: %s", name, m->line, b->vm->error);
        for (size_t k = 0; k < i; k++)
            if (b->methods[k].cls == m->cls && b->methods[k].selector == m->selector)
                return fail(b, "%s: line %d: this method is defined twice", name, m->line);
    }
    return true;
}

/* The classes defined here that have an initialize method, superclasses
 * first. They are remembered in the image. */
static void make_boot_list(VM *vm, void *ctx)
{
    Builder *b = ctx;
    oop initialize = intern_z(vm, "initialize");
    for (size_t i = 0; i < b->nclasses; i++) {
        oop cls = find_class(vm, b->classes[i].cls), dict = om_get(vm, class_of(vm, cls), CLASS_METHODS);
        if (dict != OOP_NIL && idict_get(vm, dict, initialize) != OOP_NONE) push(vm, cls);
    }
    vm->boot_list = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, vm->sp);
    for (uint32_t i = 0; i < vm->sp; i++) om_store(vm, vm->boot_list, i, vm->stack[i]);
}

bool build_compile(Builder *b)
{
    b->vm->keep_source = false; /* b->methods refers to it */
#define FILE_OF(x) (b->files[(x).file].name)
    for (size_t i = 0; i < b->nclasses; i++)
        for (size_t k = 0; k < i; k++)
            if (strcmp(b->classes[i].cls, b->classes[k].cls) == 0)
                return fail(b, "%s: class %s is already defined in %s", FILE_OF(b->classes[i]), b->classes[i].cls, FILE_OF(b->classes[k]));
    /* They come in any order, so define classes in rounds, and sort them that
     * way, superclasses first. */
    size_t done = 0;
    for (bool progress = true; progress && done < b->nclasses;) {
        progress = false;
        for (size_t i = done; i < b->nclasses; i++) {
            ClassDef d = b->classes[i];
            bool waits = false; /* for its superclass, or forever for itself */
            for (size_t k = done; k < b->nclasses; k++) waits |= strcmp(b->classes[k].cls, d.super) == 0;
            if (waits) continue;
            if (!vm_try(b->vm, define_class, &d)) return fail(b, "%s: %s", FILE_OF(d), b->vm->error);
            memmove(&b->classes[done + 1], &b->classes[done], (i - done) * sizeof d);
            b->classes[done++] = d;
            progress = true;
        }
    }
    if (done < b->nclasses) return fail(b, "%s: class %s inherits from itself", FILE_OF(b->classes[done]), b->classes[done].cls);
    for (size_t i = 0; i < b->nglobals; i++)
        if (!vm_try(b->vm, declare_global, &b->globals[i])) return fail(b, "%s: %s", FILE_OF(b->globals[i]), b->vm->error);
    if (!compile_methods(b)) return false;
    if (!vm_try(b->vm, make_boot_list, b)) return fail(b, "%s", b->vm->error);
    return true;
}

/* ---- Packing source ----------------------------------------------------- */

#define SEPARATOR 0xFFFF /* between methods */
#define LITERAL 0x100    /* added to bytes from 128 up, which are escaped */

/* Byte pair encoding: again and again, give the most common pair a code. */
static size_t pack(uint16_t *text, size_t n, uint8_t pairs[128][2])
{
    uint32_t *count = check_alloc(malloc(65536 * sizeof *count));
    for (int code = 129; code < 256; code++) {
        memset(count, 0, 65536 * sizeof *count);
        uint32_t best = 0;
        for (size_t i = 0; i + 1 < n; i++) {
            if (text[i] > 255 || text[i + 1] > 255) continue;
            uint32_t pair = (uint32_t)text[i] << 8 | text[i + 1];
            if (++count[pair] > count[best]) best = pair;
        }
        if (count[best] < 4) break;
        pairs[code - 128][0] = (uint8_t)(best >> 8);
        pairs[code - 128][1] = (uint8_t)best;
        size_t out = 0;
        for (size_t i = 0; i < n; i++) {
            if (i + 1 < n && text[i] <= 255 && text[i + 1] <= 255 && ((uint32_t)text[i] << 8 | text[i + 1]) == best) {
                text[out++] = (uint16_t)code;
                i++;
            } else {
                text[out++] = text[i];
            }
        }
        n = out;
    }
    free(count);
    return n;
}

static int by_index(const void *a, const void *b)
{
    const BuiltMethod *x = a, *y = b;
    return (x->method > y->method) - (x->method < y->method);
}

static uint8_t *pack_sources(Builder *b, size_t *size)
{
    size_t total = 0, n = 0;
    qsort(b->methods, b->nmethods, sizeof *b->methods, by_index);
    for (size_t i = 0; i < b->nmethods; i++) total += b->methods[i].length + 1;
    uint16_t *text = check_alloc(malloc((total + 1) * sizeof *text));
    for (size_t i = 0; i < b->nmethods; i++) {
        for (uint32_t k = 0; k < b->methods[i].length; k++) {
            uint8_t c = (uint8_t)b->methods[i].source[k];
            text[n++] = c < 128 ? c : (uint16_t)(c + LITERAL);
        }
        text[n++] = SEPARATOR;
    }
    size_t head = sizeof(SourceSection) + b->nmethods * sizeof(SourceEntry);
    SourceSection *s = check_alloc(calloc(1, head + 2 * total + 4));
    n = pack(text, n, s->pairs);
    uint8_t *out = (uint8_t *)s + head;
    s->count = (uint32_t)b->nmethods;
    for (size_t i = 0, at = 0; i < b->nmethods; i++) {
        const BuiltMethod *m = &b->methods[i];
        s->entries[i] = (SourceEntry){m->method >> 2, hash_bytes((const uint8_t *)m->source, m->length),
                                      (uint32_t)(out - (uint8_t *)s), m->length};
        for (; text[at] != SEPARATOR; at++) {
            if (text[at] >= LITERAL) *out++ = 128;
            *out++ = (uint8_t)text[at];
        }
        at++;
    }
    free(text);
    *size = ((size_t)(out - (uint8_t *)s) + 3) & ~(size_t)3;
    return (uint8_t *)s;
}

/* ---- Writing the image --------------------------------------------------- */

bool build_image(Builder *b, bool with_source, uint8_t **image, size_t *size)
{
    VM *vm = b->vm;
    vm->sp = vm->nframes = 0;
    gc_collect(vm);
    uint32_t count = 0, bytes = 0, last = 0;
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        last = o >> 2;
        if (!om_in_ram(vm, o >> 2)) continue; /* already in the image below */
        count++;
        bytes += object_bytes(om_header(vm, o));
    }
    size_t source_size = 0;
    uint8_t *sources = with_source && b->nmethods ? pack_sources(b, &source_size) : NULL;
    uint32_t start = (uint32_t)(sizeof(ImageHeader) + count * sizeof(ImageEntry));
    *size = start + bytes + source_size;
    *image = check_alloc(calloc(1, *size));
    ImageHeader *h = (ImageHeader *)(void *)*image;
    ImageEntry *e = (ImageEntry *)(h + 1);
    uint32_t at = start;
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (!om_in_ram(vm, o >> 2)) continue;
        uint32_t n = object_bytes(om_header(vm, o));
        *e++ = (ImageEntry){o >> 2, at};
        memcpy(*image + at, om_header(vm, o), n);
        at += n;
    }
    if (sources) memcpy(*image + at, sources, source_size);
    free(sources);
    h->magic = IMAGE_MAGIC;
    h->abi = image_abi();
    h->parent = vm->nlayers ? vm->layers[vm->nlayers - 1]->checksum : 0;
    h->size = (uint32_t)*size;
    h->nobjects = count;
    h->ot_used = last + 1;
    h->sources = source_size ? at : 0;
    memcpy(h->cls, vm->cls, sizeof h->cls);
    memcpy(h->special, vm->special, sizeof h->special);
    h->dnu_selector = vm->dnu_selector;
    h->symbols = vm->symbols;
    h->globals = vm->globals;
    h->boot_list = vm->boot_list;
    h->nsymbols = vm->nsymbols;
    h->checksum = image_checksum(h);
    return true;
}
