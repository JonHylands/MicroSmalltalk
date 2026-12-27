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

/* ---- Reading class files ------------------------------------------------ */

static const char *line_end(const char *p) { return p + strcspn(p, "\n"); }
static bool blank_line(const char *p) { p += strspn(p, " \t\r"); return *p == '\n' || !*p; }

/* The header is "key: value" lines up to the first blank line. */
static bool parse_header(Builder *b, ClassFile *f)
{
    const char *p = f->text;
    int line = 1;
    for (; *p && !blank_line(p); line++) {
        const char *end = line_end(p), *colon = memchr(p, ':', (size_t)(end - p));
        if (!colon) return fail(b, "%s: line %d: expected \"key: value\" or a blank line", f->name, line);
        size_t key = (size_t)(colon - p);
        const char *v = colon + 1;
        while (v < end && isspace((unsigned char)*v)) v++;
        size_t n = (size_t)(end - v);
        while (n && isspace((unsigned char)v[n - 1])) n--;
        char *to = NULL;
        size_t room = sizeof f->cls;
        if (key == 5 && !memcmp(p, "class", 5)) to = f->cls;
        else if (key == 6 && !memcmp(p, "extend", 6)) { to = f->cls; f->extend = true; }
        else if (key == 10 && !memcmp(p, "superclass", 10)) to = f->super;
        else if (key == 9 && !memcmp(p, "variables", 9)) { to = f->vars; room = sizeof f->vars; }
        else if (key == 7 && !memcmp(p, "globals", 7)) { to = f->globals; room = sizeof f->globals; }
        else return fail(b, "%s: line %d: unknown key \"%.*s\"", f->name, line, (int)key, p);
        if (*to) return fail(b, "%s: line %d: a second \"%.*s\"", f->name, line, (int)key, p);
        if (n >= room) return fail(b, "%s: line %d: too long", f->name, line);
        memcpy(to, v, n);
        to[n] = 0;
        p = *end ? end + 1 : end;
    }
    if (!f->cls[0]) return fail(b, "%s: the header needs \"class:\" or \"extend:\"", f->name);
    if (f->extend && (f->super[0] || f->vars[0])) return fail(b, "%s: \"extend:\" cannot change the superclass or variables", f->name);
    if (!f->extend && !f->super[0]) return fail(b, "%s: the header needs \"superclass:\"", f->name);
    f->body = p;
    f->body_line = line;
    return true;
}

bool build_add(Builder *b, const char *name, const char *text, size_t n)
{
    if (memchr(text, 0, n)) return fail(b, "%s: not a text file", name);
    b->files = check_alloc(realloc(b->files, (b->nfiles + 1) * sizeof *b->files));
    ClassFile *f = &b->files[b->nfiles++];
    memset(f, 0, sizeof *f);
    f->name = check_alloc(strdup(name));
    f->text = check_alloc(malloc(n + 1));
    memcpy(f->text, text, n);
    f->text[n] = 0;
    return parse_header(b, f);
}

void build_free(Builder *b)
{
    for (size_t i = 0; i < b->nfiles; i++) {
        free(b->files[i].name);
        free(b->files[i].text);
    }
    free(b->files);
    free(b->methods);
}

/* ---- Compiling ---------------------------------------------------------- */

static void define_class(VM *vm, void *ctx)
{
    ClassFile *f = ctx;
    oop super = find_class(vm, f->super);
    new_class(vm, intern_z(vm, f->cls), super, f->vars, (uint32_t)strlen(f->vars));
}

static void define_globals(VM *vm, void *ctx)
{
    const char *p = ((ClassFile *)ctx)->globals;
    while (*p) {
        size_t n = strcspn(p, " \t");
        if (n) {
            oop name = intern(vm, p, (uint32_t)n);
            if (idict_get(vm, vm->globals, name) == OOP_NONE) define_global(vm, name, OOP_NIL);
        }
        p += n + (p[n] != 0);
    }
}

typedef struct { const ClassFile *file; const char *src; size_t n; bool meta; BuiltMethod result; } Job;
static void compile_job(VM *vm, void *ctx)
{
    Job *job = ctx;
    oop cls = find_class(vm, job->file->cls);
    if (job->meta) cls = class_of(vm, cls);
    oop m = compile_method(vm, cls, job->src, job->n);
    job->result = (BuiltMethod){cls, om_get(vm, m, METHOD_SELECTOR), m, job->src, (uint32_t)job->n, 0, 0, job->meta};
}

/* A method starts at the left margin and runs until the next line that has
 * something there. A comment at the margin belongs to the file only. */
static bool compile_methods(Builder *b, const ClassFile *f)
{
    static const char prefix[] = "class >> ";
    const char *p = f->body;
    int line = f->body_line;
    while (*p) {
        if (blank_line(p)) {
            p = line_end(p);
            if (*p) p++;
            line++;
            continue;
        }
        if (*p == '"') {
            const char *end = strchr(p + 1, '"');
            if (!end) return fail(b, "%s: line %d: comment has no closing quote", f->name, line);
            for (; p <= end; p++) line += *p == '\n';
            if (!blank_line(p)) return fail(b, "%s: line %d: a comment at the margin needs its own line", f->name, line);
            continue;
        }
        if (isspace((unsigned char)*p)) return fail(b, "%s: line %d: a method must start at the left margin", f->name, line);
        const char *end = line_end(p);
        int lines = 1;
        while (*end && (isspace((unsigned char)end[1]) || !end[1])) {
            if (!end[1]) { end++; break; }
            end = line_end(end + 1);
            lines++;
        }
        Job job = {.file = f, .src = p, .n = (size_t)(end - p)};
        while (isspace((unsigned char)p[job.n - 1])) job.n--;
        if (strncmp(p, prefix, sizeof prefix - 1) == 0) {
            job.meta = true;
            job.src += sizeof prefix - 1;
            job.n -= sizeof prefix - 1;
        }
        b->vm->line_offset = line - 1;
        bool ok = vm_try(b->vm, compile_job, &job);
        b->vm->line_offset = 0;
        if (!ok && strncmp(b->vm->error, "line ", 5) == 0) return fail(b, "%s: %s", f->name, b->vm->error);
        if (!ok) return fail(b, "%s: line %d: %s", f->name, line, b->vm->error);
        for (size_t i = 0; i < b->nmethods; i++)
            if (b->methods[i].cls == job.result.cls && b->methods[i].selector == job.result.selector)
                return fail(b, "%s: line %d: this method is defined twice", f->name, line);
        b->methods = check_alloc(realloc(b->methods, (b->nmethods + 1) * sizeof *b->methods));
        job.result.file = (size_t)(f - b->files);
        job.result.line = line;
        b->methods[b->nmethods++] = job.result;
        p = *end ? end + 1 : end;
        line += lines;
    }
    return true;
}

/* The classes defined here that have an initialize method, superclasses
 * first. They are remembered in the image. */
static void make_boot_list(VM *vm, void *ctx)
{
    Builder *b = ctx;
    oop initialize = intern_z(vm, "initialize");
    for (size_t i = 0; i < b->nfiles; i++) {
        if (b->files[i].extend) continue;
        oop cls = find_class(vm, b->files[i].cls), dict = om_get(vm, class_of(vm, cls), CLASS_METHODS);
        if (dict != OOP_NIL && idict_get(vm, dict, initialize) != OOP_NONE) push(vm, cls);
    }
    vm->boot_list = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, vm->sp);
    for (uint32_t i = 0; i < vm->sp; i++) om_store(vm, vm->boot_list, i, vm->stack[i]);
}

bool build_compile(Builder *b)
{
    b->vm->keep_source = false; /* b->methods refers to it */
    for (size_t i = 0; i < b->nfiles; i++)
        for (size_t k = 0; k < i; k++)
            if (!b->files[i].extend && !b->files[k].extend && strcmp(b->files[i].cls, b->files[k].cls) == 0)
                return fail(b, "%s: class %s is already defined in %s", b->files[i].name, b->files[i].cls, b->files[k].name);
    /* Files come in any order, so define classes in rounds, and sort the
     * files that way, superclasses first. */
    size_t done = 0;
    for (bool progress = true; progress && done < b->nfiles;) {
        progress = false;
        for (size_t i = done; i < b->nfiles; i++) {
            ClassFile f = b->files[i];
            bool waits = false;
            for (size_t k = done; k < b->nfiles; k++) waits |= k != i && !f.extend && !b->files[k].extend && strcmp(b->files[k].cls, f.super) == 0;
            if (waits || (!f.extend && strcmp(f.cls, f.super) == 0)) continue;
            if (!f.extend && !vm_try(b->vm, define_class, &f)) return fail(b, "%s: %s", f.name, b->vm->error);
            memmove(&b->files[done + 1], &b->files[done], (i - done) * sizeof f);
            b->files[done++] = f;
            progress = true;
        }
    }
    if (done < b->nfiles) return fail(b, "%s: class %s inherits from itself", b->files[done].name, b->files[done].cls);
    for (size_t i = 0; i < b->nfiles; i++)
        if (!vm_try(b->vm, define_globals, &b->files[i])) return fail(b, "%s: %s", b->files[i].name, b->vm->error);
    for (size_t i = 0; i < b->nfiles; i++) if (!compile_methods(b, &b->files[i])) return false;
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
