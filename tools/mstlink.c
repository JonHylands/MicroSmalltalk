/* mstlink: keeps a running VM in step with class files, and is a terminal
 * for its prompt at the same time. See src/link.h for how they talk.
 *
 * The files are compiled here first, to find mistakes and method names. Then
 * the hash of every method's source is compared with what the board has, and
 * only the differences are sent. */
#define _GNU_SOURCE
#include "../src/link.h"
#include "build.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <netdb.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_REQUEST 32000 /* the buffer on the board is a bit bigger */
#define KEY_EXIT 24       /* Ctrl-X */
#define KEY_EXIT_2 29     /* Ctrl-] */

extern const uint32_t mst_base_image[];
extern const size_t mst_base_image_size;

static const char *device, *changes_path = "changes.st";
static char **args;
static size_t nargs;
static bool once, pull, force, terminal, quit;
static struct termios saved_termios;

/* ---- Messages and small things ------------------------------------------ */

static void restore_terminal(void) { if (terminal) tcsetattr(STDIN_FILENO, TCSANOW, &saved_termios); }

static bool line_open; /* the board's output did not end with a newline */
static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    va_list ap;
    if (terminal && line_open) fputs("\r\n", stdout);
    line_open = false;
    if (terminal) fputs("[mstlink] ", stdout);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fputs(terminal ? "\r\n" : "\n", stdout);
    fflush(stdout);
}

static void *must(void *p)
{
    if (!p) { restore_terminal(); fputs("out of memory\n", stderr); exit(1); }
    return p;
}

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* Contents with a 0 at the end, or NULL. */
static char *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *data = NULL;
    size_t n = 0, got;
    do {
        data = must(realloc(data, n + 65537));
        n += got = fread(data + n, 1, 65536, f);
    } while (got > 0);
    fclose(f);
    data[n] = 0;
    *size = n;
    return data;
}

/* Never leaves a half-written file behind. */
static bool write_file(const char *path, const char *data, size_t n)
{
    char *temp;
    struct stat st;
    if (asprintf(&temp, "%s.mstlink-tmp", path) < 0) must(NULL);
    FILE *f = fopen(temp, "wb");
    bool ok = f && fwrite(data, 1, n, f) == n;
    if (f && stat(path, &st) == 0) ok = fchmod(fileno(f), st.st_mode & 0777) == 0 && ok;
    if (f) ok = fclose(f) == 0 && ok;
    ok = ok && rename(temp, path) == 0;
    if (!ok) { note("%s: cannot write: %s", path, strerror(errno)); unlink(temp); }
    free(temp);
    return ok;
}

/* ---- The changes file: every change, in Smalltalk-80 chunk format ------- */

static void write_chunk(FILE *f, const char *s)
{
    for (; *s; s++) {
        if (*s == '!') putc('!', f);
        putc(*s, f);
    }
    putc('!', f);
}

static bool log_change(const char *why, const char *head, const char *source)
{
    char when[40];
    time_t t = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&t));
    FILE *f = fopen(changes_path, "a");
    if (!f) { note("%s: %s", changes_path, strerror(errno)); return false; }
    fprintf(f, "\n\"%s, %s\"!\n", when, why);
    if (source) {
        fprintf(f, "!%s!\n", head);
        write_chunk(f, source);
        fputs(" !\n", f);
    } else {
        write_chunk(f, head);
        putc('\n', f);
    }
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (!ok) note("%s: cannot write", changes_path);
    return ok;
}

static bool log_method(const char *why, const char *cls, bool meta, const char *source)
{
    char head[120];
    snprintf(head, sizeof head, "%s%s methodsFor: 'as yet unclassified'", cls, meta ? " class" : "");
    return log_change(why, head, source);
}

/* ---- The line ------------------------------------------------------------ */

static int fd = -1;
static uint8_t answer[1 << 20];
static Link incoming = {.buf = answer, .cap = sizeof answer - 1};

static void hang_up(void)
{
    if (fd >= 0) close(fd);
    fd = -1;
}

static bool open_socket(const char *name)
{
    char *host = must(strdup(name)), *port = strrchr(host, ':');
    *port++ = 0;
    struct addrinfo hints = {.ai_socktype = SOCK_STREAM}, *found = NULL;
    if (getaddrinfo(host, port, &hints, &found) == 0)
        for (struct addrinfo *a = found; a && fd < 0; a = a->ai_next) {
            fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, a->ai_protocol);
            if (fd >= 0 && connect(fd, a->ai_addr, a->ai_addrlen) != 0) hang_up();
        }
    if (found) freeaddrinfo(found);
    free(host);
    return fd >= 0;
}

static bool open_line(void)
{
    glob_t g = {0};
    const char *path = device;
    if (!path && glob("/dev/serial/by-id/usb-Espressif_USB_JTAG*", 0, NULL, &g) == 0) path = g.gl_pathv[0];
    if (!path) { errno = ENOENT; return false; }
    bool ok;
    if (path[0] != '/' && strchr(path, ':')) {
        ok = open_socket(path);
    } else {
        fd = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
        struct termios t;
        ok = fd >= 0 && tcgetattr(fd, &t) == 0;
        if (ok) {
            cfmakeraw(&t);
            t.c_cflag |= CLOCAL | CREAD;
            t.c_cflag &= ~(tcflag_t)HUPCL; /* closing must not reset the board */
            cfsetspeed(&t, B115200);
            ok = tcsetattr(fd, TCSANOW, &t) == 0 && ioctl(fd, TIOCEXCL) == 0;
        }
    }
    int error = errno;
    globfree(&g);
    if (!ok) hang_up();
    if (ok) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    incoming.pos = 0;
    link_done(&incoming);
    errno = error;
    return ok;
}

static void write_line(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    while (n && fd >= 0) {
        ssize_t sent = write(fd, s, n);
        if (sent > 0) {
            s += sent;
            n -= (size_t)sent;
            continue;
        }
        struct pollfd p = {fd, POLLOUT, 0};
        if (sent < 0 && errno != EAGAIN && errno != EINTR) hang_up();
        else if (poll(&p, 1, 2000) == 0) return; /* the caller will miss the answer */
    }
}

/* Pass text both ways until a packet arrives or the time is over. */
static void pump(uint32_t ms)
{
    uint32_t start = now_ms();
    while (!quit && fd >= 0 && !link_ready(&incoming)) {
        uint32_t gone = now_ms() - start;
        if (gone >= ms) return;
        struct pollfd p[2] = {{fd, POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
        if (poll(p, terminal ? 2 : 1, (int)(ms - gone)) <= 0) continue;
        uint8_t buf[4096], text[4];
        if (p[1].revents) {
            ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
            if (n <= 0) quit = true;
            for (ssize_t i = 0; i < n && !quit; i++) quit = buf[i] == KEY_EXIT || buf[i] == KEY_EXIT_2;
            if (!quit) write_line(NULL, (const char *)buf, (size_t)n);
        }
        if (!p[0].revents || fd < 0) continue;
        ssize_t n = read(fd, buf, sizeof buf);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { hang_up(); return; }
        for (ssize_t i = 0; i < n; i++) {
            uint32_t k = link_feed(&incoming, buf[i], now_ms(), text);
            if (!k || once) continue;
            fwrite(text, 1, k, stdout);
            line_open = text[k - 1] != '\n';
        }
        fflush(stdout);
    }
}

/* Strings and their closing zeros, one after another */
typedef struct { char data[MAX_REQUEST]; uint32_t n; bool full; } Data;
static void put(Data *d, const char *s, size_t n)
{
    if (n + 1 > sizeof d->data - d->n) { d->full = true; return; }
    memcpy(d->data + d->n, s, n);
    d->n += (uint32_t)n;
    d->data[d->n++] = 0;
}
static void put_string(Data *d, const char *s) { put(d, s, strlen(s)); }

typedef struct { const char *p, *end; } Reader;
static const char *next(Reader *r)
{
    if (r->p >= r->end) return "";
    const char *s = r->p;
    r->p += strlen(s) + 1;
    return s;
}

typedef enum { ANSWERED, REFUSED, LOST } Outcome;
/* The answer, or the error message, is in `answer` until the next request. */
static Outcome request(uint8_t op, const Data *d, Reader *r)
{
    static uint8_t seq;
    seq++;
    for (int attempt = 0; attempt < 4 && fd >= 0 && !quit; attempt++) {
        link_done(&incoming);
        link_send(write_line, NULL, seq, op, d ? d->data : "", d ? d->n : 0);
        for (uint32_t start = now_ms(); fd >= 0 && !quit && now_ms() - start < 1500;) {
            pump(1500 - (now_ms() - start));
            if (!link_ready(&incoming)) continue;
            if (incoming.seq != seq) { link_done(&incoming); continue; } /* a late one */
            answer[incoming.size] = 0;
            uint32_t size = incoming.size;
            uint8_t result = incoming.op;
            link_done(&incoming);
            if (r) *r = (Reader){(const char *)answer, (const char *)answer + size};
            return result == LINK_OK ? ANSWERED : REFUSED;
        }
    }
    if (!quit && fd >= 0) note("the board does not answer. Is it running MicroSmalltalk v0.7 or later?");
    hang_up();
    return LOST;
}

/* ---- The class files ----------------------------------------------------- */

typedef struct { VM *vm; Builder b; } Project;
typedef struct { char cls[64]; bool meta; char *selector; uint32_t hash; } Known;
typedef struct { Known *items; size_t n; } KnownList;

static Known *known(KnownList *l, const char *cls, bool meta, const char *selector)
{
    for (size_t i = 0; i < l->n; i++)
        if (l->items[i].meta == meta && !strcmp(l->items[i].cls, cls) && !strcmp(l->items[i].selector, selector)) return &l->items[i];
    return NULL;
}
static void remember(KnownList *l, const char *cls, bool meta, const char *selector, uint32_t hash)
{
    Known *k = known(l, cls, meta, selector);
    if (!k) {
        l->items = must(realloc(l->items, (l->n + 1) * sizeof *l->items));
        k = &l->items[l->n++];
        snprintf(k->cls, sizeof k->cls, "%s", cls);
        k->meta = meta;
        k->selector = must(strdup(selector));
    }
    k->hash = hash;
}
static void forget(KnownList *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->items[i].selector);
    free(l->items);
    *l = (KnownList){0};
}

static KnownList in_files; /* the methods at the last sync */
static KnownList seen_typed; /* what was typed on the board and is in the changes file */

typedef struct { char **paths; size_t n; } Paths;
static void add_path(Paths *l, const char *path)
{
    l->paths = must(realloc(l->paths, (l->n + 1) * sizeof *l->paths));
    l->paths[l->n++] = must(strdup(path));
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static Paths find_files(void)
{
    Paths l = {0};
    for (size_t i = 0; i < nargs; i++) {
        DIR *d = opendir(args[i]);
        if (!d) { add_path(&l, args[i]); continue; }
        size_t from = l.n;
        const char *log = strrchr(changes_path, '/');
        log = log ? log + 1 : changes_path;
        for (struct dirent *e; (e = readdir(d));) {
            size_t n = strlen(e->d_name);
            if (e->d_name[0] == '.' || n < 4 || strcmp(e->d_name + n - 3, ".st") || !strcmp(e->d_name, log)) continue;
            char *path;
            if (asprintf(&path, "%s%s%s", args[i], args[i][strlen(args[i]) - 1] == '/' ? "" : "/", e->d_name) < 0) must(NULL);
            add_path(&l, path);
            free(path);
        }
        closedir(d);
        qsort(l.paths + from, l.n - from, sizeof *l.paths, by_name);
    }
    return l;
}
static void free_paths(Paths *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->paths[i]);
    free(l->paths);
}

/* Changes whenever a file does. */
static uint64_t fingerprint(void)
{
    Paths l = find_files();
    uint64_t h = 14695981039346656037u;
    for (size_t i = 0; i < l.n; i++) {
        struct stat st = {0};
        if (stat(l.paths[i], &st) != 0) st.st_size = -1;
        uint64_t parts[] = {(uint64_t)st.st_mtim.tv_sec, (uint64_t)st.st_mtim.tv_nsec, (uint64_t)st.st_size, st.st_ino, i};
        for (size_t k = 0; k < sizeof parts / sizeof *parts; k++) h = (h ^ parts[k]) * 1099511628211u;
    }
    free_paths(&l);
    return h;
}

static void close_project(Project *p)
{
    build_free(&p->b);
    vm_delete(p->vm);
    *p = (Project){0};
}

static void no_output(void *ctx, const char *s, size_t n) { (void)ctx; (void)s; (void)n; }
static VM *base_vm(void)
{
    VMConfig cfg = {.heap_bytes = 16 << 20, .ot_entries = 1 << 20, .write = no_output};
    VM *vm = must(vm_new(&cfg));
    if (!vm_load(vm, mst_base_image, mst_base_image_size)) { restore_terminal(); fprintf(stderr, "%s\n", vm->error); exit(1); }
    return vm;
}

static bool open_project(Project *p)
{
    *p = (Project){.vm = base_vm()};
    p->b.vm = p->vm;
    Paths l = find_files();
    bool ok = true;
    for (size_t i = 0; ok && i < l.n; i++) {
        size_t size;
        char *text = read_file(l.paths[i], &size);
        if (!text) note("%s: %s", l.paths[i], strerror(errno));
        ok = text && build_add(&p->b, l.paths[i], text, size);
        if (text && !ok) note("%s", p->b.error);
        free(text);
    }
    free_paths(&l);
    if (ok && !build_compile(&p->b)) { note("%s", p->b.error); ok = false; }
    if (!ok) close_project(p);
    return ok;
}

static const char *selector_of(const Project *p, const BuiltMethod *m, char buf[256])
{
    snprintf(buf, 256, "%.*s", (int)om_size(p->vm, m->selector), (const char *)om_bytes(p->vm, m->selector));
    return buf;
}
static uint32_t hash_of(const BuiltMethod *m) { return hash_bytes((const uint8_t *)m->source, m->length); }

static const BuiltMethod *find_built(const Project *p, const char *cls, bool meta, const char *selector)
{
    char buf[256];
    for (size_t i = 0; i < p->b.nmethods; i++) {
        const BuiltMethod *m = &p->b.methods[i];
        if (m->meta == meta && !strcmp(m->class_name, cls) && !strcmp(selector_of(p, m, buf), selector)) return m;
    }
    return NULL;
}

/* ---- Comparing and sending ----------------------------------------------- */

typedef struct { bool meta; char from; uint32_t hash; char *selector; } BoardMethod;
typedef struct { bool missing; char super[64], vars[MAX_NAMES]; BoardMethod *methods; size_t n; } BoardClass;

static void free_class(BoardClass *c)
{
    for (size_t i = 0; i < c->n; i++) free(c->methods[i].selector);
    free(c->methods);
    *c = (BoardClass){0};
}

static bool list_class(const char *name, BoardClass *c)
{
    static Data d;
    Reader r;
    d = (Data){0};
    put_string(&d, name);
    Outcome o = request(LINK_LIST, &d, &r);
    if (o == LOST) return false;
    if (o == REFUSED) { c->missing = true; return true; }
    snprintf(c->super, sizeof c->super, "%s", next(&r));
    snprintf(c->vars, sizeof c->vars, "%s", next(&r));
    while (r.p < r.end) {
        BoardMethod m = {.meta = *next(&r) == 'c'};
        m.from = *next(&r);
        m.hash = (uint32_t)strtoul(next(&r), NULL, 16);
        m.selector = must(strdup(next(&r)));
        c->methods = must(realloc(c->methods, (c->n + 1) * sizeof *c->methods));
        c->methods[c->n++] = m;
    }
    return true;
}

/* The same names, whatever the spaces between them. */
static bool same_names(const char *a, const char *b)
{
    for (;;) {
        a += strspn(a, " \t");
        b += strspn(b, " \t");
        size_t n = strcspn(a, " \t");
        if (n != strcspn(b, " \t") || memcmp(a, b, n)) return false;
        if (!n) return true;
        a += n;
        b += n;
    }
}

static const char *side_name(bool meta) { return meta ? " class" : ""; }

/* False if it could not be sent; true also if the board refused it. */
static bool send_method(const char *cls, bool meta, int line, const char *src, size_t n, const char *file, bool *refused)
{
    static Data d;
    char number[16];
    d = (Data){0};
    snprintf(number, sizeof number, "%d", line);
    put_string(&d, cls);
    put_string(&d, meta ? "c" : "i");
    put_string(&d, number);
    put(&d, src, n);
    *refused = d.full;
    if (d.full) { note("%s: line %d: this method is too long to send", file, line); return true; }
    Outcome o = request(LINK_METHOD, &d, NULL);
    *refused = o == REFUSED;
    if (*refused) note("%s: line %d: the board says: %s", file, line, (const char *)answer);
    return o != LOST;
}

typedef struct { unsigned sent, removed, waiting, refused; bool new_initialize; } Tally;

static bool sync_class(Project *p, const char *cls, Tally *t)
{
    static Data d;
    BoardClass on_board = {0};
    if (!list_class(cls, &on_board)) return false;
    bool ok = true;
    for (size_t i = 0; ok && i < p->b.nmethods; i++) {
        const BuiltMethod *m = &p->b.methods[i];
        char sel[256];
        if (strcmp(m->class_name, cls)) continue;
        selector_of(p, m, sel);
        const BoardMethod *there = NULL;
        for (size_t k = 0; k < on_board.n; k++)
            if (on_board.methods[k].meta == m->meta && !strcmp(on_board.methods[k].selector, sel)) there = &on_board.methods[k];
        bool typed = there && there->from == ORIGIN_TYPED, same = there && there->hash == hash_of(m);
        if (same && !typed) continue;
        const Known *before = known(&in_files, cls, m->meta, sel);
        if (typed && !same && !force && !(before && before->hash != hash_of(m))) {
            t->waiting++;
            continue;
        }
        char *src = must(strndup(m->source, m->length));
        bool refused = false;
        /* If it is the same, sending it only marks it as known here. */
        ok = same || log_method("sent", cls, m->meta, src);
        ok = ok && send_method(cls, m->meta, m->line, m->source, m->length, p->b.files[m->file].name, &refused);
        free(src);
        if (!ok) break;
        t->refused += refused;
        if (refused || same) continue;
        t->sent++;
        note("%s %s%s>>%s", there ? "changed" : "added", cls, side_name(m->meta), sel);
        t->new_initialize |= m->meta && !strcmp(sel, "initialize");
    }
    for (size_t k = 0; ok && k < on_board.n; k++) {
        const BoardMethod *m = &on_board.methods[k];
        if (m->from == ORIGIN_FIRMWARE || m->from == ORIGIN_TYPED || find_built(p, cls, m->meta, m->selector)) continue;
        char text[400];
        snprintf(text, sizeof text, "%s%s removeSelector: #%s", cls, side_name(m->meta), m->selector);
        d = (Data){0};
        put_string(&d, cls);
        put_string(&d, m->meta ? "c" : "i");
        put_string(&d, m->selector);
        ok = log_change("removed", text, NULL) && request(LINK_REMOVE, &d, NULL) != LOST;
        if (ok) note("removed %s%s>>%s", cls, side_name(m->meta), m->selector);
        t->removed += ok;
    }
    free_class(&on_board);
    return ok;
}

/* Send whatever is different. False if the line was lost or a class was
 * refused. */
static bool sync_all(Project *p, bool *lost)
{
    static Data d;
    Tally t = {0};
    *lost = false;
    for (size_t i = 0; i < p->b.nclasses; i++) { /* superclasses come first */
        const ClassDef *f = &p->b.classes[i];
        BoardClass c = {0};
        if (!list_class(f->cls, &c)) { *lost = true; return false; }
        bool same = !c.missing && !strcmp(c.super, f->super) && same_names(c.vars, f->vars), missing = c.missing;
        free_class(&c);
        if (same) continue;
        char text[900];
        snprintf(text, sizeof text, "%s subclass: #%s\n    instanceVariableNames: '%s'", f->super, f->cls, f->vars);
        if (!log_change("sent", text, NULL)) return false;
        d = (Data){0};
        put_string(&d, f->cls);
        put_string(&d, f->super);
        put_string(&d, f->vars);
        Outcome o = request(LINK_CLASS, &d, NULL);
        if (o == REFUSED) note("%s: the board says: %s", p->b.files[f->file].name, (const char *)answer);
        *lost = o == LOST;
        if (o != ANSWERED) return false;
        t.sent++;
        note("%s class %s", missing ? "added" : "changed", f->cls);
    }
    for (size_t i = 0; i < p->b.nglobals; i++) {
        d = (Data){0};
        put_string(&d, p->b.globals[i].name);
        if (request(LINK_GLOBAL, &d, NULL) != ANSWERED) { *lost = true; return false; }
    }
    /* Each class once: those with methods, those without, and those that had
     * methods in the files the last time. */
    size_t total = p->b.nmethods + p->b.nclasses + in_files.n;
    const char **names = must(malloc((total + 1) * sizeof *names));
    size_t n = 0;
    for (size_t i = 0; i < total; i++) {
        size_t k = i;
        const char *name = k < p->b.nmethods ? p->b.methods[k].class_name
                         : (k -= p->b.nmethods) < p->b.nclasses ? p->b.classes[k].cls : in_files.items[k - p->b.nclasses].cls;
        bool done = false;
        for (k = 0; k < n; k++) done |= !strcmp(names[k], name);
        if (!done) names[n++] = name;
    }
    bool ok = true;
    for (size_t i = 0; ok && i < n; i++) ok = sync_class(p, names[i], &t);
    free(names);
    if (!ok) { *lost = fd < 0; return false; }
    forget(&in_files);
    for (size_t i = 0; i < p->b.nmethods; i++) {
        char sel[256];
        const BuiltMethod *m = &p->b.methods[i];
        remember(&in_files, m->class_name, m->meta, selector_of(p, m, sel), hash_of(m));
    }
    if (!t.sent && !t.removed && !t.refused && !t.waiting) note("the board has the same code as the files");
    if (t.waiting) note("%u method%s differ%s from the files because of edits on the board: -p puts the edits into the files, -f discards them",
                        t.waiting, t.waiting == 1 ? "" : "s", t.waiting == 1 ? "s" : "");
    if (t.new_initialize) note("a class-side initialize has changed; it runs at the next boot, or send it at the prompt");
    return !t.refused && !t.waiting;
}

/* ---- Edits made on the board --------------------------------------------- */

/* Put a method into its class file, or make a file for it. */
static bool pull_method(const char *cls, bool meta, const char *selector, const char *typed)
{
    Project p;
    if (!open_project(&p)) return false;
    char *src = chunk_quote(typed, strlen(typed)), *text = NULL, *path = NULL;
    const char *side = side_name(meta), unfiled[] = "as yet unclassified";
    const BuiltMethod *m = find_built(&p, cls, meta, selector), *neighbor = NULL;
    const SourceFile *file = m ? &p.b.files[m->file] : NULL;
    bool ok = true;
    for (size_t i = 0; !m && i < p.b.nmethods; i++) {
        const BuiltMethod *other = &p.b.methods[i];
        if (strcmp(other->class_name, cls)) continue;
        if (!file) file = &p.b.files[other->file];
        if (other->meta == meta && !strcmp(other->category, unfiled)) neighbor = other;
    }
    for (size_t i = 0; !m && i < p.b.nclasses; i++) if (!strcmp(p.b.classes[i].cls, cls)) file = &p.b.files[p.b.classes[i].file];
    if (neighbor) file = &p.b.files[neighbor->file];
    if (m) {
        if (asprintf(&text, "%.*s%s%s", (int)m->start, file->text, src, file->text + m->end) < 0) must(NULL);
    } else if (neighbor) {
        if (asprintf(&text, "%.*s!\n\n%s%s", (int)neighbor->end, file->text, src, file->text + neighbor->end) < 0) must(NULL);
    } else if (file) {
        size_t n = strlen(file->text);
        while (n && strchr(" \t\r\n", file->text[n - 1])) n--;
        if (asprintf(&text, "%.*s\n\n!%s%s methodsFor: '%s'!\n%s! !\n", (int)n, file->text, cls, side, unfiled, src) < 0) must(NULL);
    } else {
        /* A class that no file is about. */
        BoardClass c = {0};
        VM *vm = base_vm();
        oop name = intern_z(vm, cls);
        bool extend = idict_get(vm, vm->globals, name) != OOP_NONE;
        vm_delete(vm);
        struct stat st;
        const char *dir = nargs ? args[0] : ".", *slash = strrchr(dir, '/');
        bool is_dir = stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
        int n = is_dir ? (int)strlen(dir) : slash ? (int)(slash - dir) : 0;
        if (asprintf(&path, "%.*s%s%s%s.st", n, dir, n ? "/" : "", cls, extend ? "Extensions" : "") < 0) must(NULL);
        ok = extend || list_class(cls, &c);
        if (ok && access(path, F_OK) == 0) { note("%s exists, but is not one of the files in use", path); ok = false; }
        char definition[900] = "";
        if (!extend) snprintf(definition, sizeof definition, "%s subclass: #%s\n    instanceVariableNames: '%s'!\n\n", c.super, cls, c.vars);
        if (ok && asprintf(&text, "%s!%s%s methodsFor: '%s'!\n%s! !\n", definition, cls, side, unfiled, src) < 0) must(NULL);
        free_class(&c);
        if (ok && !is_dir) {
            args = must(memcpy(must(malloc((nargs + 1) * sizeof *args)), args, nargs * sizeof *args));
            args[nargs++] = must(strdup(path));
        }
    }
    const char *to = file ? file->name : path;
    ok = ok && write_file(to, text, strlen(text));
    if (ok) note("wrote %s%s>>%s to %s", cls, side_name(meta), selector, to);
    free(src);
    free(text);
    free(path);
    close_project(&p);
    return ok;
}

/* Log what was typed at the board's prompt; with -p, take it over. */
static bool collect(bool *changed_files)
{
    Reader r;
    if (request(LINK_TYPED, NULL, &r) != ANSWERED) return false;
    size_t size = (size_t)(r.end - r.p);
    char *copy = must(malloc(size + 1)); /* pulling makes requests of its own */
    memcpy(copy, r.p, size);
    r = (Reader){copy, copy + size};
    while (r.p < r.end) {
        const char *cls = next(&r);
        bool meta = *next(&r) == 'c';
        const char *selector = next(&r), *src = next(&r);
        uint32_t hash = hash_bytes((const uint8_t *)src, (uint32_t)strlen(src));
        const Known *was = known(&seen_typed, cls, meta, selector), *file = known(&in_files, cls, meta, selector);
        bool news = !(was && was->hash == hash) && !(file && file->hash == hash);
        if (!news) continue;
        if (!log_method("typed on the board", cls, meta, src)) break;
        remember(&seen_typed, cls, meta, selector, hash);
        if (pull && nargs) {
            if (!pull_method(cls, meta, selector, src)) continue;
            /* The file counts from now on. */
            remember(&in_files, cls, meta, selector, hash);
            *changed_files = true;
        } else note("%s%s>>%s was edited on the board; it is now in %s", cls, side_name(meta), selector, changes_path);
    }
    free(copy);
    return fd >= 0;
}

/* ---- Main ---------------------------------------------------------------- */

static uint32_t uptime;
static bool greet(char typed[32])
{
    Reader r;
    if (request(LINK_INFO, NULL, &r) != ANSWERED) return false;
    const char *protocol = next(&r);
    if (strcmp(protocol, LINK_PROTOCOL)) {
        note("the firmware on the board does not fit this mstlink; flash it again");
        restore_terminal();
        exit(1);
    }
    next(&r); /* version */
    next(&r); /* firmware */
    next(&r); /* bundle */
    snprintf(typed, 32, "%s", next(&r));
    uptime = (uint32_t)strtoul(next(&r), NULL, 10);
    return true;
}

static bool sync_files(bool *lost)
{
    Project p;
    *lost = false;
    if (!open_project(&p)) return false;
    bool ok = sync_all(&p, lost);
    close_project(&p);
    return ok;
}

static int session(void)
{
    bool told = false, lost = false;
    for (;;) {
        while (!quit && !open_line()) {
            if (once || !told) note("%s: %s%s", device ? device : "ESP32-S3 board", errno == EBUSY ? "in use by another program" : strerror(errno),
                                    once ? "" : "; waiting for it");
            told = true;
            if (once) return 1;
            struct pollfd in = {STDIN_FILENO, POLLIN, 0};
            char c;
            if (terminal && poll(&in, 1, 500) > 0) quit = read(STDIN_FILENO, &c, 1) != 1 || c == KEY_EXIT || c == KEY_EXIT_2 || c == 3;
            else if (!terminal) usleep(500000);
        }
        if (quit) return 0;
        char typed[32] = "", typed_now[32];
        uint64_t files = 0;
        uint32_t asked = 0, uptime_before = 0;
        bool changed = false, ok = true;
        if (greet(typed)) {
            if (told || !once) note("connected to %s", device ? device : "the board");
            told = false;
            uptime_before = uptime;
            forget(&seen_typed);
            files = fingerprint();
            if (nargs) {
                /* What is in the files is not news. */
                Project p;
                if (open_project(&p)) {
                    char sel[256];
                    for (size_t i = 0; i < p.b.nmethods; i++) {
                        const BuiltMethod *m = &p.b.methods[i];
                        if (!known(&in_files, m->class_name, m->meta, selector_of(&p, m, sel)))
                            remember(&in_files, m->class_name, m->meta, sel, hash_of(m));
                    }
                    close_project(&p);
                }
            }
            if (strcmp(typed, "0")) collect(&changed);
            if (nargs && fd >= 0) ok = sync_files(&lost);
            files = fingerprint();
        }
        if (once) return ok && fd >= 0 && !lost ? 0 : 1;
        while (fd >= 0 && !quit) {
            pump(300);
            link_done(&incoming); /* nothing was asked */
            uint64_t now = nargs ? fingerprint() : files;
            if (now != files) {
                pump(100); /* let the editor finish */
                files = fingerprint();
                sync_files(&lost);
            }
            if (now_ms() - asked < 2000 || fd < 0) continue;
            asked = now_ms();
            if (!greet(typed_now)) break;
            if (uptime < uptime_before) {
                /* It lost what was sent and typed. */
                note("the board has restarted");
                forget(&seen_typed);
                if (nargs) sync_files(&lost);
                files = fingerprint();
            }
            uptime_before = uptime;
            if (!strcmp(typed, typed_now)) continue;
            strcpy(typed, typed_now);
            changed = false;
            collect(&changed);
            if (changed && fd >= 0) sync_files(&lost);
            files = fingerprint();
        }
        hang_up();
        if (quit) return 0;
        note("lost the connection");
    }
}

int main(int argc, char **argv)
{
    int opt;
    while ((opt = getopt(argc, argv, "d:l:1pf")) != -1) {
        if (opt == 'd') device = optarg;
        else if (opt == 'l') changes_path = optarg;
        else if (opt == '1') once = true;
        else if (opt == 'p') pull = true;
        else if (opt == 'f') force = true;
        else {
            fprintf(stderr, "usage: %s [options] [class files or folders...]\n"
                            "Sends changed methods to a running board, again whenever a file is saved, and is\n"
                            "a terminal for its prompt. Ctrl-X or Ctrl-] ends it.\n"
                            "  -1         send the changes once and exit\n"
                            "  -p         put methods that were edited on the board into the files\n"
                            "  -f         discard such edits when they differ from the files\n"
                            "  -l FILE    where to log every change (default changes.st)\n"
                            "  -d DEVICE  serial device, or host:port of \"mst -l port\"; the default is\n"
                            "             the first ESP32-S3 on USB\n", argv[0]);
            return 2;
        }
    }
    args = argv + optind;
    nargs = (size_t)(argc - optind);
    if (pull && force) { fputs("-p and -f contradict each other\n", stderr); return 2; }
    if (once && !nargs) { fputs("-1 needs class files\n", stderr); return 2; }
    if (device && device[0] != '/' && !strchr(device, ':')) { fputs("-d needs /dev/... or host:port\n", stderr); return 2; }
    terminal = !once && isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_termios) == 0;
    if (terminal) {
        struct termios raw = saved_termios;
        cfmakeraw(&raw);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
        note("Ctrl-X ends this");
    }
    int status = session();
    restore_terminal();
    if (terminal) puts("");
    return status;
}
