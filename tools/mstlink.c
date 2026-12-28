/* mstlink: keeps a running VM in step with class files, and is a terminal
 * for its prompt at the same time. See src/link.h for how they talk.
 *
 * The files are compiled here first, to find mistakes and method names. Then
 * the hash of every method's source is compared with what the board has, and
 * only the differences are sent. */
#define _GNU_SOURCE
#include "../src/link.h"
#include "build.h"
#include "device.h"
#include "web.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <glob.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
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

/* If the argument is a device, or a project with devices. Only the current one
 * is worked on; the others are there to say who else uses a file. */
static const char *project;
static Device *devices;
static size_t ndevices, current;
static const char *home(void) { return project ? devices[current].folder : nargs ? args[0] : "."; } /* where new files go */

/* ---- Messages and small things ------------------------------------------ */

static void restore_terminal(void) { if (terminal) tcsetattr(STDIN_FILENO, TCSANOW, &saved_termios); }

static bool line_open; /* the board's output did not end with a newline */
static void *must(void *p)
{
    if (!p) { restore_terminal(); fputs("out of memory\n", stderr); exit(1); }
    return p;
}

typedef struct { char *s; size_t n, room; } Text; /* s ends with a 0, or is NULL */
static void append(Text *t, const char *s, size_t n)
{
    if (t->n + n + 1 > t->room) t->s = must(realloc(t->s, t->room = 2 * (t->n + n) + 200));
    memcpy(t->s + t->n, s, n);
    t->s[t->n += n] = 0;
}
static void append_string(Text *t, const char *s) { append(t, s, strlen(s)); }
static void clear(Text *t) { free(t->s); *t = (Text){0}; }

/* For the web page: what the board and we ourselves said, the last part of it. */
static char said[1 << 16];
static size_t said_total;
static void say(const char *s, size_t n) { for (size_t i = 0; i < n; i++) said[said_total++ % sizeof said] = s[i]; }
static Text notes; /* since the page's request began */

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    va_list ap;
    char *text;
    va_start(ap, fmt);
    if (vasprintf(&text, fmt, ap) < 0) must(NULL);
    va_end(ap);
    if (line_open) say("\n", 1);
    say("[mstlink] ", 10);
    say(text, strlen(text));
    say("\n", 1);
    append_string(&notes, text);
    append_string(&notes, "\n");
    if (terminal && line_open) fputs("\r\n", stdout);
    line_open = false;
    printf("%s%s%s", terminal ? "[mstlink] " : "", text, terminal ? "\r\n" : "\n");
    fflush(stdout);
    free(text);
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
    int yes = 1;
    if (fd >= 0) setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
    if (found) freeaddrinfo(found);
    free(host);
    return fd >= 0;
}

static bool is_place(const char *s) { return s[0] == '/' || strchr(s, ':'); }

/* The board on USB that -d means, or the only one. If there are several, the one
 * from before, but never a guess: *several is set, and they are listed if `list`. */
static char board[300];
static const char *find_board(bool list, bool *several)
{
    glob_t g = {0};
    char before[sizeof board];
    size_t n = 0;
    bool still = false;
    glob("/dev/serial/by-id/usb-MicroSmalltalk_*", 0, NULL, &g);
    glob("/dev/serial/by-id/usb-Espressif_USB_JTAG*", GLOB_APPEND, NULL, &g);
    strcpy(before, board);
    for (size_t i = 0; i < g.gl_pathc; i++) {
        const char *name = strrchr(g.gl_pathv[i], '/') + 1;
        if (device && !strcasestr(name, device)) continue;
        n++;
        still = still || strcmp(g.gl_pathv[i], before) == 0;
        snprintf(board, sizeof board, "%s", g.gl_pathv[i]);
        if (list) fprintf(stderr, "  %s\n", name);
    }
    globfree(&g);
    if (n != 1) strcpy(board, before);
    *several = n > 1 && !still;
    return n == 1 || (n > 1 && still) ? board : NULL;
}

/* What is at the other end: the port, the full name of the board, what it runs on. */
static char port_name[PATH_MAX], port_title[300], machine[80], board_version[16];
static uint32_t uptime;

static void name_port(const char *path)
{
    char real[PATH_MAX];
    snprintf(port_title, sizeof port_title, "%s", path);
    snprintf(port_name, sizeof port_name, "%s", path[0] == '/' && realpath(path, real) ? real : path);
    machine[0] = board_version[0] = 0; /* until it says so */
}

static bool open_port(const char *path)
{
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
    if (!ok) hang_up();
    if (ok) name_port(path);
    if (ok) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    incoming.pos = 0;
    link_done(&incoming);
    errno = error;
    return ok;
}

static bool open_line(void)
{
    bool several;
    const char *path = device && is_place(device) ? device : find_board(false, &several);
    if (!path) { errno = several ? ENOTUNIQ : ENOENT; return false; }
    return open_port(path);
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

/* Pass text both ways until a packet arrives, the time is over or, if that
 * is wanted, something comes from the web page. */
static bool web, page_waits;
static void pump(uint32_t ms, bool for_page)
{
    uint32_t start = now_ms();
    while (!quit && fd >= 0 && !link_ready(&incoming)) {
        uint32_t gone = now_ms() - start;
        if (gone >= ms) return;
        struct pollfd p[2 + WEB_POLLS] = {{fd, POLLIN, 0}, {terminal ? STDIN_FILENO : -1, POLLIN, 0}};
        int pages = web ? web_polls(p + 2) : 0;
        if (poll(p, (nfds_t)(2 + pages), (int)(ms - gone)) <= 0) continue;
        for (int i = 0; i < pages; i++) page_waits |= p[2 + i].revents != 0;
        if (page_waits) web_receive();
        uint8_t buf[4096], text[4];
        if (p[1].revents) {
            ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
            if (n <= 0) quit = true;
            for (ssize_t i = 0; i < n && !quit; i++) quit = buf[i] == KEY_EXIT || buf[i] == KEY_EXIT_2;
            if (!quit) write_line(NULL, (const char *)buf, (size_t)n);
        }
        bool stop = page_waits && for_page;
        page_waits &= !for_page;
        if (stop && !p[0].revents) return;
        if (!p[0].revents || fd < 0) continue;
        ssize_t n = read(fd, buf, sizeof buf);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { hang_up(); return; }
        for (ssize_t i = 0; i < n; i++) {
            uint32_t k = link_feed(&incoming, buf[i], now_ms(), text);
            if (!k || once) continue;
            fwrite(text, 1, k, stdout);
            for (uint32_t j = 0; j < k; j++) if (text[j] != '\r') say((const char *)text + j, 1);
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
static bool probing; /* perhaps it is something else, so do not insist */
static Outcome request(uint8_t op, const Data *d, Reader *r)
{
    static uint8_t seq;
    const uint32_t patience = probing ? 700 : 1500;
    seq++;
    for (int attempt = 0; attempt < (probing ? 1 : 4) && fd >= 0 && !quit; attempt++) {
        link_done(&incoming);
        link_send(write_line, NULL, seq, op, d ? d->data : "", d ? d->n : 0);
        for (uint32_t start = now_ms(); fd >= 0 && !quit && now_ms() - start < patience;) {
            pump(patience - (now_ms() - start), false);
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
    if (!quit && fd >= 0 && !probing) note("the board does not answer. Is it running MicroSmalltalk v0.8 or later?");
    hang_up();
    return LOST;
}

/* ---- The class files ----------------------------------------------------- */

typedef struct { VM *vm; Builder b; } Project;
static struct { const char *path, *text; } draft; /* a file that is not written yet */
static char problem[400]; /* why open_project said no */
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

/* Read again what the devices are; the current one stays the same. */
static void load_devices(void)
{
    if (!project) return;
    Strings folders = {0};
    if (is_device(project)) add_string_to(&folders, project);
    else folders = find_devices(project);
    if (!folders.n) return; /* saving a file can take a moment */
    Device *old = devices;
    size_t nold = ndevices, before = current;
    devices = must(calloc(folders.n, sizeof *devices));
    ndevices = folders.n;
    current = 0;
    for (size_t i = 0; i < ndevices; i++) {
        device_read(&devices[i], folders.items[i]);
        if (old && !strcmp(devices[i].folder, old[before].folder)) current = i;
        for (size_t k = 0; k < i; k++)
            if (!strcmp(devices[k].name, devices[i].name) && !devices[i].error[0])
                snprintf(devices[i].error, sizeof devices[i].error, "%s and %s have the same name, %.40s", devices[k].folder, devices[i].folder, devices[i].name);
    }
    for (size_t i = 0; i < nold; i++) device_free(&old[i]);
    free(old);
    free_strings(&folders);
}

static Strings files_of(const Device *d)
{
    Strings l = {0};
    const char *log = strrchr(changes_path, '/');
    log = log ? log + 1 : changes_path;
    for (size_t i = 0; i < (d ? d->sources.n : nargs); i++) list_sources(&l, d ? d->sources.items[i] : args[i], log);
    return l;
}
static Strings find_files(void) { return files_of(project ? &devices[current] : NULL); }

/* Changes whenever a file does, or with the device. */
static uint64_t fingerprint(void)
{
    load_devices();
    Strings l = find_files();
    uint64_t h = 14695981039346656037u;
    if (project) add_string_to(&l, devices[current].folder);
    for (size_t i = 0; i < ndevices; i++) for (size_t k = 0; k < devices[i].texts.n; k++) add_string_to(&l, devices[i].texts.items[k]);
    for (size_t i = 0; i < l.n; i++) {
        struct stat st = {0};
        if (stat(l.items[i], &st) != 0) st.st_size = -1;
        uint64_t parts[] = {hash_bytes((const uint8_t *)l.items[i], (uint32_t)strlen(l.items[i])), (uint64_t)st.st_mtim.tv_sec, (uint64_t)st.st_mtim.tv_nsec, (uint64_t)st.st_size, st.st_ino, i};
        for (size_t k = 0; k < sizeof parts / sizeof *parts; k++) h = (h ^ parts[k]) * 1099511628211u;
    }
    free_strings(&l);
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
    load_devices();
    if (project && devices[current].error[0]) {
        snprintf(problem, sizeof problem, "%s", devices[current].error);
        close_project(p);
        return false;
    }
    Strings l = find_files();
    bool ok = true, drafted = !draft.path;
    for (size_t i = 0; i < l.n; i++) drafted |= draft.path && !strcmp(l.items[i], draft.path);
    if (!drafted) add_string_to(&l, draft.path);
    for (size_t i = 0; ok && i < l.n; i++) {
        size_t size;
        bool is_draft = draft.path && !strcmp(l.items[i], draft.path);
        char *text = is_draft ? must(strdup(draft.text)) : read_file(l.items[i], &size);
        if (is_draft) size = strlen(text);
        if (!text) snprintf(p->b.error, sizeof p->b.error, "%s: %s", l.items[i], strerror(errno));
        ok = text && build_add(&p->b, l.items[i], text, size);
        free(text);
    }
    free_strings(&l);
    ok = ok && build_compile(&p->b);
    if (!ok) {
        snprintf(problem, sizeof problem, "%s", p->b.error);
        close_project(p);
    }
    return ok;
}
static bool open_or_note(Project *p)
{
    bool ok = open_project(p);
    if (!ok) note("%s", problem);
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
    char number[24];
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

/* What a file is to become */
typedef struct { char *path, *text; bool is_new; } Edit;
static void free_edit(Edit *e) { free(e->path); free(e->text); *e = (Edit){0}; }

static bool folder(void)
{
    return nargs && is_folder(home());
}
/* Where the file for a class would be: with the others, or where the page wants it. */
static const char *chosen_folder;
static char *new_path(const char *cls, const char *more)
{
    const char *dir = home(), *slash = strrchr(dir, '/');
    bool is_dir = !nargs || folder();
    int n = is_dir ? (int)strlen(dir) : slash ? (int)(slash - dir) : 0;
    if (chosen_folder) { dir = chosen_folder; n = (int)strlen(dir); }
    char *path;
    if (asprintf(&path, "%.*s%s%s%s.st", n, dir, n && dir[n - 1] != '/' ? "/" : "", cls, more) < 0) must(NULL);
    return path;
}
static bool commit(const Edit *e)
{
    if (e->is_new && access(e->path, F_OK) == 0) {
        snprintf(problem, sizeof problem, "%s exists, but is not one of the files in use", e->path);
        return false;
    }
    if (!write_file(e->path, e->text, strlen(e->text))) {
        snprintf(problem, sizeof problem, "%s: cannot write", e->path);
        return false;
    }
    if (e->is_new && !folder()) {
        args = must(memcpy(must(malloc((nargs + 1) * sizeof *args)), args, nargs * sizeof *args));
        args[nargs++] = must(strdup(e->path));
    }
    return true;
}

static bool blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* The file without this method, and without its section if nothing else is there. */
static Edit cut_method(const Project *p, const BuiltMethod *m)
{
    const char *text = p->b.files[m->file].text;
    size_t from = m->start, to = m->end;
    bool alone = true;
    for (size_t i = 0; i < p->b.nmethods; i++) alone &= &p->b.methods[i] == m || p->b.methods[i].file != m->file || p->b.methods[i].section != m->section;
    if (alone) {
        from = m->section;
        to = m->section_end;
    } else {
        while (blank(text[to])) to++;
        to++; /* its ! */
    }
    while (blank(text[to])) to++;
    /* The last one of a section: the ! that ends that goes behind the one before. */
    bool last = !alone && text[to] == '!';
    if (last || alone) while (from && blank(text[from - 1])) from--;
    Edit e = {.path = must(strdup(p->b.files[m->file].name))};
    if (asprintf(&e.text, "%.*s%s%s", (int)from, text, last ? " " : !alone || !from ? "" : text[to] ? "\n\n" : "\n", text + to) < 0) must(NULL);
    return e;
}

/* Put a method into its class file, or make a file for it. Without a
 * category it stays where it is. */
static bool place_method(const Project *p, const char *cls, bool meta, const char *selector, const char *category, const char *source, Edit *e)
{
    const BuiltMethod *m = find_built(p, cls, meta, selector), *neighbor = NULL;
    const SourceFile *file = m ? &p->b.files[m->file] : NULL;
    *e = (Edit){0};
    if (m && category && strcmp(m->category, category)) { /* moves */
        Edit without = cut_method(p, m);
        Project q;
        draft.path = without.path;
        draft.text = without.text;
        bool ok = open_project(&q);
        draft.path = NULL;
        if (ok) {
            /* The file may have nothing else about this class. */
            const BuiltMethod *other = NULL;
            for (size_t i = 0; i < q.b.nmethods; i++) if (!strcmp(q.b.methods[i].class_name, cls)) other = &q.b.methods[i];
            char *src = chunk_quote(source, strlen(source));
            const BuiltMethod *near = NULL;
            for (size_t i = 0; other && i < q.b.nmethods; i++) {
                const BuiltMethod *o = &q.b.methods[i];
                if (!strcmp(o->class_name, cls) && o->meta == meta && !strcmp(o->category, category) && !strcmp(q.b.files[o->file].name, without.path)) near = o;
            }
            size_t n = strlen(without.text);
            while (n && blank(without.text[n - 1])) n--;
            e->path = must(strdup(without.path));
            if (near) {
                if (asprintf(&e->text, "%.*s!\n\n%s%s", (int)near->end, without.text, src, without.text + near->end) < 0) must(NULL);
            } else {
                if (asprintf(&e->text, "%.*s%s!%s%s methodsFor: '%s'!\n%s! !\n", (int)n, without.text, n ? "\n\n" : "", cls, side_name(meta), category, src) < 0) must(NULL);
            }
            free(src);
            close_project(&q);
        }
        free_edit(&without);
        return ok;
    }
    char *src = chunk_quote(source, strlen(source));
    const char *side = side_name(meta);
    if (!category) category = "as yet unclassified";
    for (size_t i = 0; !m && i < p->b.nmethods; i++) {
        const BuiltMethod *other = &p->b.methods[i];
        if (strcmp(other->class_name, cls)) continue;
        if (!file) file = &p->b.files[other->file];
        if (other->meta == meta && !strcmp(other->category, category)) neighbor = other;
    }
    for (size_t i = 0; !m && i < p->b.nclasses; i++) if (!strcmp(p->b.classes[i].cls, cls)) file = &p->b.files[p->b.classes[i].file];
    if (neighbor) file = &p->b.files[neighbor->file];
    bool ok = true;
    if (file) e->path = must(strdup(file->name));
    if (m) {
        if (asprintf(&e->text, "%.*s%s%s", (int)m->start, file->text, src, file->text + m->end) < 0) must(NULL);
    } else if (neighbor) {
        if (asprintf(&e->text, "%.*s!\n\n%s%s", (int)neighbor->end, file->text, src, file->text + neighbor->end) < 0) must(NULL);
    } else if (file) {
        size_t n = strlen(file->text);
        while (n && blank(file->text[n - 1])) n--;
        if (asprintf(&e->text, "%.*s\n\n!%s%s methodsFor: '%s'!\n%s! !\n", (int)n, file->text, cls, side, category, src) < 0) must(NULL);
    } else {
        /* A class that no file is about. */
        BoardClass c = {0};
        VM *vm = base_vm();
        oop name = intern_z(vm, cls);
        bool extend = idict_get(vm, vm->globals, name) != OOP_NONE;
        vm_delete(vm);
        ok = extend || (list_class(cls, &c) && !c.missing);
        if (!ok) snprintf(problem, sizeof problem, "%s is not a class", cls);
        char definition[900] = "";
        if (!extend) snprintf(definition, sizeof definition, "%s subclass: #%s\n    instanceVariableNames: '%s'!\n\n", c.super, cls, c.vars);
        e->path = new_path(cls, extend ? "Extensions" : "");
        e->is_new = true;
        if (asprintf(&e->text, "%s!%s%s methodsFor: '%s'!\n%s! !\n", definition, cls, side, category, src) < 0) must(NULL);
        free_class(&c);
    }
    free(src);
    return ok;
}

static bool pull_method(const char *cls, bool meta, const char *selector, const char *typed)
{
    Project p;
    Edit e;
    if (!open_or_note(&p)) return false;
    bool ok = place_method(&p, cls, meta, selector, NULL, typed, &e) && commit(&e);
    if (ok) note("wrote %s%s>>%s to %s", cls, side_name(meta), selector, e.path);
    else note("%s", problem);
    free_edit(&e);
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

/* ---- The web page ---------------------------------------------------------- */

/* The page, and the source of the base classes, which the page shows. */
#define INCLUDE_FILE(name, path) \
    __asm__(".section .rodata\n.global " #name "\n" #name ":\n.incbin \"" path "\"\n.byte 0\n.previous\n"); \
    extern const char name[]
INCLUDE_FILE(page_text, "tools/page.html");
INCLUDE_FILE(lib_text, "build/lib.st");
INCLUDE_FILE(primitives_text, "tools/primitives.st"); /* what the methods written in C do */

static uint32_t debug_until, debug_told; /* the page's wish, and when the board last heard of it */
static bool debugging;
static bool sync_files(bool *lost);

static void add_json(Text *t, const char *s, size_t n)
{
    append_string(t, "\"");
    for (size_t i = 0; i < n; i++) {
        char buf[8];
        if (s[i] == '"' || s[i] == '\\' || (uint8_t)s[i] < ' ') append(t, buf, (size_t)snprintf(buf, sizeof buf, "\\u%04x", (uint8_t)s[i]));
        else append(t, s + i, 1);
    }
    append_string(t, "\"");
}
static void add_field(Text *t, const char *name, const char *s) /* the first field starts an object */
{
    append_string(t, !t->n || strchr(",[", t->s[t->n - 1]) ? "{" : ",");
    add_json(t, name, strlen(name));
    append_string(t, ":");
    add_json(t, s, strlen(s));
}

static void add_class_json(Text *t, const char *name, const char *super, const char *vars, const char *comment, const char *file)
{
    add_field(t, "name", name);
    add_field(t, "comment", comment ? comment : "");
    add_field(t, "super", super);
    add_field(t, "vars", vars);
    add_field(t, "file", file);
    append_string(t, "},");
}
static void add_method_json(Text *t, const char *cls, bool meta, const char *category, const char *selector, const char *source, const char *file)
{
    add_field(t, "cls", cls);
    add_field(t, "side", meta ? "c" : "i");
    add_field(t, "category", category);
    add_field(t, "selector", selector);
    add_field(t, "source", source);
    add_field(t, "file", file);
    append_string(t, "},");
}

/* ---- Who else uses it ------------------------------------------------------ */

static bool uses_file(const Device *d, const char *path)
{
    Strings l = files_of(d);
    bool uses = false;
    for (size_t i = 0; i < l.n; i++) uses |= !strcmp(l.items[i], path);
    free_strings(&l);
    return uses;
}

/* After a change to a file, tell which other devices it breaks. */
static void check_others(const char *path)
{
    size_t me = current;
    for (size_t i = 0; project && i < ndevices; i++) {
        if (i == me || devices[i].error[0] || !uses_file(&devices[i], path)) continue;
        Project p;
        current = i; /* reading the devices again keeps the order */
        if (open_project(&p)) close_project(&p);
        else note("%s also uses this, and cannot be built any more: %s", devices[i].name, problem);
        current = me;
    }
}

/* What the page needs to know about devices */
static void add_devices(Text *t)
{
    char number[24];
    snprintf(number, sizeof number, "%zu", current);
    append(t, ",", 1);
    Text part = {0};
    add_field(&part, "current", number);
    append(t, part.s + 1, part.n - 1);
    clear(&part);
    append_string(t, ",\"devices\":[");
    for (size_t i = 0; i < ndevices; i++) {
        add_field(t, "name", devices[i].name);
        add_field(t, "chip", devices[i].chip ? devices[i].chip : "");
        add_field(t, "folder", devices[i].folder);
        append_string(t, i + 1 < ndevices ? "}," : "}");
    }
    append_string(t, "],\"files\":[");
    const Device *d = project ? &devices[current] : NULL;
    size_t n = 0;
    Strings *theirs = must(calloc(ndevices + 1, sizeof *theirs));
    for (size_t i = 0; i < ndevices; i++) theirs[i] = files_of(&devices[i]);
    for (size_t i = 0; d && i < d->sources.n; i++) {
        const char *source = d->sources.items[i];
        char *folder = must(strdup(source));
        if (!is_folder(source)) { char *slash = strrchr(folder, '/'); if (slash) *slash = 0; else strcpy(folder, "."); }
        const char *last = strrchr(folder, '/');
        Strings l = {0};
        list_sources(&l, source, "changes.st");
        for (size_t k = 0; k < l.n; k++) {
            Text users = {0};
            append(&users, "", 0);
            for (size_t j = 0; j < ndevices; j++)
                for (size_t m = 0; j != current && m < theirs[j].n; m++)
                    if (!strcmp(theirs[j].items[m], l.items[k])) { if (users.n) append_string(&users, ", "); append_string(&users, devices[j].name); }
            if (n++) append(t, ",", 1);
            add_field(t, "file", l.items[k]);
            add_field(t, "part", i ? last ? last + 1 : folder : "");
            add_field(t, "users", users.s);
            append(t, "}", 1);
            clear(&users);
        }
        free_strings(&l);
        free(folder);
    }
    for (size_t i = 0; i < ndevices; i++) free_strings(&theirs[i]);
    free(theirs);
    append_string(t, "],\"folders\":[");
    n = 0;
    for (size_t i = 0; d && i < d->sources.n; i++) {
        if (!is_folder(d->sources.items[i])) continue;
        if (n++) append(t, ",", 1);
        add_field(t, "path", d->sources.items[i]);
        append(t, "}", 1);
    }
    append(t, "]", 1);
}

/* Whether source begins with the name of this method: at: index put: anObject is at:put: */
static bool is_source_of(const char *source, const char *selector)
{
    bool keywords = strchr(selector, ':');
    for (const char *s = source;; ) {
        size_t n = strcspn(s, " \n");
        if (strncmp(s, selector, n)) return false;
        selector += n;
        if (!*selector) return true;
        if (!keywords || s[n] != ' ') return false;
        s += n + 1;
        s += strcspn(s, " \n"); /* the argument */
        if (*s++ != ' ') return false;
    }
}

/* The firmware's classes and methods. Images have no categories, so those come from the class files.
 * Methods written in C have no source either, but a description. */
typedef struct { Text classes, methods; } Listing;
static void list_firmware(VM *vm, void *ctx)
{
    Listing *l = ctx;
    Builder lib = {0};
    Builder in_c = {0};
    if (!build_add(&lib, "lib", lib_text, strlen(lib_text))) vm_error(vm, "%s", lib.error);
    if (!build_add(&in_c, "primitives", primitives_text, strlen(primitives_text))) vm_error(vm, "%s", in_c.error);
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (!is_class(vm, o)) continue;
        bool meta = class_of(vm, o) == vm->cls[C_Metaclass];
        oop cls = meta ? om_get(vm, o, META_THIS_CLASS) : o, dict = om_get(vm, o, CLASS_METHODS), super = om_get(vm, cls, CLASS_SUPER);
        char name[64], super_name[64] = "nil", vars[MAX_NAMES] = "";
        class_name(vm, cls, name, sizeof name);
        if (!meta) {
            oop names = om_get(vm, cls, CLASS_INSTVARS);
            size_t k = 0;
            for (uint32_t i = 0; names != OOP_NIL && i < om_size(vm, names) && k < sizeof vars; i++) {
                oop v = om_get(vm, names, i);
                k += (size_t)snprintf(vars + k, sizeof vars - k, "%s%.*s", i ? " " : "", (int)om_size(vm, v), (const char *)om_bytes(vm, v));
            }
            if (super != OOP_NIL) class_name(vm, super, super_name, sizeof super_name);
            const char *comment = NULL;
            for (size_t c = 0; c < lib.nclasses; c++) if (!strcmp(lib.classes[c].cls, name)) comment = lib.classes[c].comment;
            for (size_t c = 0; c < lib.ncomments; c++) if (!strcmp(lib.comments[c].cls, name)) comment = lib.comments[c].text;
            add_class_json(&l->classes, name, super_name, vars, comment, "");
        }
        for (uint32_t i = 1; dict != OOP_NIL && i + 1 < om_size(vm, dict); i += 2) {
            if (om_get(vm, dict, i) == OOP_NIL) continue;
            oop selector = om_get(vm, dict, i), source = method_source(vm, om_get(vm, dict, i + 1));
            char sel[256];
            snprintf(sel, sizeof sel, "%.*s", (int)om_size(vm, selector), (const char *)om_bytes(vm, selector));
            char *src = must(source == OOP_NIL ? strdup("") : strndup((const char *)om_bytes(vm, source), om_size(vm, source)));
            const char *category = source == OOP_NIL ? "written in C" : "as yet unclassified";
            for (size_t k = 0; k < lib.nmethods; k++) {
                const BuiltMethod *m = &lib.methods[k];
                if (m->meta == meta && !strcmp(m->class_name, name) && !strcmp(m->source, src)) category = m->category;
            }
            for (size_t k = 0; source == OOP_NIL && k < in_c.nmethods; k++) {
                const BuiltMethod *m = &in_c.methods[k];
                if (m->meta != meta || strcmp(m->class_name, name) || !is_source_of(m->source, sel)) continue;
                /* This does not compile, so nobody can replace the method with its description. */
                static const char mark[] = "\n\n    <primitive>";
                size_t size = strlen(m->source) + sizeof mark;
                free(src);
                src = must(malloc(size));
                snprintf(src, size, "%s%s", m->source, mark);
                category = m->category;
                break;
            }
            add_method_json(&l->methods, name, meta, category, sel, src, "");
            free(src);
        }
    }
    build_free(&lib);
    build_free(&in_c);
}

static void end_list(Text *t) { if (t->n) t->s[--t->n] = 0; } /* the last comma */

static void web_code(const WebRequest *r)
{
    static Listing firmware;
    if (!firmware.classes.n) {
        VM *vm = base_vm();
        if (!vm_try(vm, list_firmware, &firmware)) note("%s", vm->error);
        vm_delete(vm);
        end_list(&firmware.classes);
        end_list(&firmware.methods);
    }
    Listing own = {0};
    Project p;
    problem[0] = 0;
    char version[40];
    snprintf(version, sizeof version, "X-Code: %llx\r\n", (unsigned long long)fingerprint());
    if (open_project(&p)) {
        char sel[256];
        for (size_t i = 0; i < p.b.nclasses; i++) {
            const ClassDef *c = &p.b.classes[i];
            add_class_json(&own.classes, c->cls, c->super, c->vars, c->comment, p.b.files[c->file].name);
        }
        for (size_t i = 0; i < p.b.nmethods; i++) {
            const BuiltMethod *m = &p.b.methods[i];
            add_method_json(&own.methods, m->class_name, m->meta, m->category, selector_of(&p, m, sel), m->source, p.b.files[m->file].name);
        }
        close_project(&p);
        end_list(&own.classes);
        end_list(&own.methods);
    }
    Text t = {0};
    add_field(&t, "error", problem);
    add_field(&t, "editable", nargs ? "yes" : "");
    const Text *const lists[] = {&firmware.classes, &firmware.methods, &own.classes, &own.methods};
    static const char *const names[] = {"baseClasses", "baseMethods", "classes", "methods"};
    for (int i = 0; i < 4; i++) {
        append_string(&t, ",\"");
        append_string(&t, names[i]);
        append_string(&t, "\":[");
        if (lists[i]->n) append(&t, lists[i]->s, lists[i]->n);
        append_string(&t, "]");
    }
    add_devices(&t);
    append_string(&t, "}");
    web_reply(r, 200, "application/json", version, t.s, t.n);
    clear(&t);
    clear(&own.classes);
    clear(&own.methods);
}

static void web_error(const WebRequest *r, const char *why) { web_reply(r, 422, "text/plain; charset=utf-8", "", why, strlen(why)); }

/* If the files still make sense with this change, make it, and send it to the board. */
static void web_commit(const WebRequest *r, Edit *e, const char *selector)
{
    Project p;
    draft.path = e->path;
    draft.text = e->text;
    bool ok = open_project(&p);
    draft.path = NULL;
    if (ok) close_project(&p);
    if (!ok || !commit(e)) { web_error(r, problem); return; }
    bool lost;
    clear(&notes);
    if (fd >= 0) sync_files(&lost);
    else note("saved; it goes to the board when that is connected");
    check_others(e->path);
    Text t = {0};
    append(&t, selector, strlen(selector) + 1);
    if (notes.n) append(&t, notes.s, notes.n);
    web_reply(r, 200, "text/plain; charset=utf-8", "", t.s, t.n);
    clear(&t);
}

typedef struct { const char *cls, *source; bool meta; char selector[256]; } Trial;
static void try_method(VM *vm, void *ctx)
{
    Trial *t = ctx;
    oop cls = find_class(vm, t->cls), m = compile_method(vm, t->meta ? class_of(vm, cls) : cls, t->source, strlen(t->source));
    oop selector = om_get(vm, m, METHOD_SELECTOR);
    snprintf(t->selector, sizeof t->selector, "%.*s", (int)om_size(vm, selector), (const char *)om_bytes(vm, selector));
}

static void web_method(const WebRequest *r)
{
    Reader in = {r->body, r->body + r->size};
    Trial t = {.cls = next(&in)};
    t.meta = *next(&in) == 'c';
    const char *category = next(&in), *typed = next(&in);
    typed += strspn(typed, " \t\r\n"); /* as the class files will have it */
    size_t n = strlen(typed);
    while (n && blank(typed[n - 1])) n--;
    char *source = must(strndup(typed, n));
    t.source = source;
    Project p;
    Edit e = {0};
    if (!*category || strpbrk(category, "'!\n") || strlen(category) > 63) {
        web_error(r, "The category needs a name, without quotes and !");
    } else if (!open_project(&p)) {
        web_error(r, problem);
    } else {
        if (!vm_try(p.vm, try_method, &t)) web_error(r, p.vm->error);
        else if (!place_method(&p, t.cls, t.meta, t.selector, category, source, &e)) web_error(r, problem);
        else web_commit(r, &e, t.selector);
        close_project(&p);
    }
    free_edit(&e);
    free(source);
}

static void web_remove(const WebRequest *r)
{
    Reader in = {r->body, r->body + r->size};
    const char *cls = next(&in);
    bool meta = *next(&in) == 'c';
    const char *selector = next(&in);
    Project p;
    if (!open_project(&p)) { web_error(r, problem); return; }
    const BuiltMethod *m = find_built(&p, cls, meta, selector);
    if (m) {
        Edit e = cut_method(&p, m);
        web_commit(r, &e, selector);
        free_edit(&e);
    } else {
        web_error(r, "This method is not in the class files.");
    }
    close_project(&p);
}

/* A class definition: replace the one in the files, or make a new file. */
static void web_class(const WebRequest *r)
{
    Project p;
    Builder b = {0};
    Edit e = {0};
    size_t n = strlen(r->body);
    while (n && (blank(r->body[n - 1]) || r->body[n - 1] == '.')) n--;
    /* The page has the comment after the definition. In the file it is a chunk of its own, in front. */
    const char *body = r->body, *end = body + n, *open = body, *close = NULL;
    for (bool in_string = false; open < end && (in_string || *open != '"'); open++) in_string ^= *open == '\'';
    if (open < end) close = memchr(open + 1, '"', (size_t)(end - open - 1));
    bool comment = close != NULL;
    if (!comment) open = close = end;
    char *quoted, *text, *about = must(chunk_quote(open, (size_t)(close - open) + comment)), *definition, *both;
    if (asprintf(&both, "%.*s%.*s", (int)(open - body), body, comment ? (int)(end - close - 1) : 0, close + comment) < 0) must(NULL);
    const char *from = both;
    n = strlen(both);
    while (n && (blank(both[n - 1]) || both[n - 1] == '.')) n--;
    while (n && blank(*from)) from++, n--;
    definition = must(chunk_quote(from, n));
    free(both);
    if (asprintf(&text, "%s%s%s", about, comment ? "!\n\n" : "", definition) < 0) must(NULL);
    if (asprintf(&quoted, "%s!", text) < 0) must(NULL);
    free(about);
    free(definition);
    if (!open_project(&p)) {
        web_error(r, problem);
    } else {
        if (!build_add(&b, "definition", quoted, strlen(quoted)) || b.nclasses != 1 || b.nmethods) {
            web_error(r, b.error[0] ? b.error : "This is not a class definition: Object subclass: #Name instanceVariableNames: 'a b'");
        } else {
            const ClassDef *c = &b.classes[0], *old = NULL;
            for (size_t i = 0; i < p.b.nclasses; i++) if (!strcmp(p.b.classes[i].cls, c->cls)) old = &p.b.classes[i];
            if (old) {
                const SourceFile *f = &p.b.files[old->file];
                e.path = must(strdup(f->name));
                if (asprintf(&e.text, "%.*s%s%s", (int)old->comment_start, f->text, text, f->text + old->end) < 0) must(NULL);
                web_commit(r, &e, c->cls);
            } else if (idict_get(p.vm, p.vm->globals, intern_z(p.vm, c->cls)) != OOP_NONE) {
                web_error(r, "There is something else with this name already.");
            } else {
                /* After the text: which folder */
                const char *wanted = strlen(r->body) + 1 < r->size ? r->body + strlen(r->body) + 1 : "";
                for (size_t i = 0; project && i < devices[current].sources.n; i++)
                    if (!strcmp(devices[current].sources.items[i], wanted) && is_folder(wanted)) chosen_folder = wanted;
                e.path = new_path(c->cls, "");
                chosen_folder = NULL;
                e.is_new = true;
                if (asprintf(&e.text, "%s\n", quoted) < 0) must(NULL);
                web_commit(r, &e, c->cls);
            }
        }
        close_project(&p);
    }
    build_free(&b);
    free_edit(&e);
    free(quoted);
    free(text);
}

/* A request for the board, as in link.h */
static void web_link(const WebRequest *r, char op)
{
    static Data d;
    if (!op || !strchr("PSFOAEVH", op)) { web_error(r, "There is no such request."); return; }
    if (r->size > sizeof d.data) { web_error(r, "This is too long."); return; }
    memcpy(d.data, r->body, r->size);
    d.n = (uint32_t)r->size;
    if (op == LINK_PROCESSES) {
        /* The page can be slow to ask again, when it is not on top. If something
         * happens to us, however, the board should not wait that long. */
        uint32_t seconds = (uint32_t)strtoul(r->body, NULL, 10);
        debugging = seconds > 0;
        debug_until = now_ms() + (seconds > 600 ? 600 : seconds) * 1000;
        debug_told = now_ms();
        d = (Data){0};
        put_string(&d, seconds ? "10" : "0");
    }
    Reader in;
    Outcome o = request((uint8_t)op, &d, &in);
    if (o == LOST) web_reply(r, 503, "text/plain", "", "The board is not connected.", 27);
    else if (o == REFUSED) web_error(r, (const char *)answer);
    else web_reply(r, 200, "application/octet-stream", "", in.p, (size_t)(in.end - in.p));
}

/* On behalf of a page that has not said goodbye */
static void keep_debugging(void)
{
    static Data d;
    if (!debugging || now_ms() - debug_told < 3000) return;
    debug_told = now_ms();
    debugging = (int32_t)(debug_until - now_ms()) > 0;
    d = (Data){0};
    put_string(&d, debugging ? "10" : "0");
    request(LINK_PROCESSES, &d, NULL);
}

static bool put_board_file(const char *name, const char *data, size_t n, bool *same);
static char *get_board_file(const char *name, size_t *n);
static bool remove_board_file(const char *name), is_proper(const char *name, const char *text, size_t n), restart_board(void);
static bool ask_file(uint8_t op, const Data *d, Reader *r);

/* Files of the board. If it is not there, that is no mistake of the page. */
static void web_file_problem(const WebRequest *r)
{
    if (fd < 0) web_reply(r, 503, "text/plain", "", "The board is not connected.", 27);
    else web_error(r, problem);
}
static void web_file(const WebRequest *r, const char *what)
{
    Reader in = {r->body, r->body + r->size}, files;
    size_t n;
    bool same;
    problem[0] = 0;
    if (!strcmp(what, "list")) {
        if (!ask_file(LINK_FILES, NULL, &files)) { web_file_problem(r); return; }
        web_reply(r, 200, "application/octet-stream", "", files.p, (size_t)(files.end - files.p));
        return;
    }
    const char *name = next(&in);
    if (!strcmp(what, "read")) {
        char *data = get_board_file(name, &n);
        if (data) web_reply(r, 200, "application/octet-stream", "", data, n);
        else web_file_problem(r);
        free(data);
        return;
    }
    if (!strcmp(what, "write")) { /* the contents are the rest */
        n = (size_t)(in.end - in.p);
        if (!is_proper(name, in.p, n) || !put_board_file(name, in.p, n, &same)) { web_file_problem(r); return; }
        if (!same) note("%s saved on the board", name);
    } else if (!strcmp(what, "remove")) {
        if (!remove_board_file(name)) { web_file_problem(r); return; }
        note("%s removed from the board", name);
    } else {
        web_error(r, "There is no such request.");
        return;
    }
    web_reply(r, 200, "text/plain", "", "", 0);
}
static void web_restart(const WebRequest *r)
{
    if (restart_board()) web_reply(r, 200, "text/plain", "", "", 0);
    else web_file_problem(r);
}

/* The page has chosen another device, by its folder. */
static bool switched;
static uint32_t looked; /* when we last looked for its board, or 0 */
static char trouble[400]; /* why there is no connection */
static void web_device(const WebRequest *r)
{
    static Data d;
    load_devices();
    for (size_t i = 0; i < ndevices; i++) {
        if (strcmp(devices[i].folder, r->body)) continue;
        if (i != current) {
            d = (Data){0};
            put_string(&d, "0");
            if (debugging && fd >= 0) request(LINK_PROCESSES, &d, NULL); /* goodbye */
            debugging = false;
            hang_up();
            current = i;
            switched = true;
            looked = 0;
            trouble[0] = 0;
            forget(&in_files);
            clear(&notes);
            note("this is %s now", devices[i].name);
        }
        web_reply(r, 200, "text/plain", "", "", 0);
        return;
    }
    web_error(r, "There is no such device.");
}

/* In a header a newline would start another one. */
static void add_header(Text *t, const char *name, const char *value)
{
    append(t, name, strlen(name));
    append(t, ": ", 2);
    for (; *value; value++) append(t, *value >= 32 && *value < 127 ? value : "?", 1);
    append(t, "\r\n", 2);
}

static void web_events(const WebRequest *r)
{
    size_t from = strtoul(r->query, NULL, 10);
    if (from > said_total) from = 0;
    if (said_total - from > sizeof said) from = said_total - sizeof said;
    Text t = {0};
    for (size_t i = from; i < said_total; i++) append(&t, &said[i % sizeof said], 1);
    char numbers[200];
    snprintf(numbers, sizeof numbers, "X-Next: %zu\r\nX-Board: %s\r\nX-Code: %llx\r\n", said_total, fd >= 0 ? "yes" : "no", (unsigned long long)fingerprint());
    Text headers = {0};
    append(&headers, numbers, strlen(numbers));
    if (fd >= 0) {
        add_header(&headers, "X-Port", port_name);
        add_header(&headers, "X-Port-Title", port_title);
        add_header(&headers, "X-Machine", machine);
        add_header(&headers, "X-Version", board_version);
    } else {
        if (device) add_header(&headers, "X-Port", device);
        add_header(&headers, "X-Trouble", trouble);
    }
    append(&headers, "", 1);
    web_reply(r, 200, "text/plain; charset=utf-8", headers.s, t.s ? t.s : "", t.n);
    clear(&headers);
    clear(&t);
}

static void serve_page(void)
{
    WebRequest r;
    while (web && web_next(&r)) {
        bool post = !strcmp(r.method, "POST");
        clear(&notes);
        if (!post && !strcmp(r.path, "/"))
            web_reply(&r, 200, "text/html; charset=utf-8", "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src data:\r\n",
                      page_text, strlen(page_text));
        else if (!post && !strcmp(r.path, "/code")) web_code(&r);
        else if (!post && !strcmp(r.path, "/events")) web_events(&r);
        else if (post && !strncmp(r.path, "/link/", 6)) web_link(&r, r.path[6]);
        else if (post && !strcmp(r.path, "/device")) web_device(&r);
        else if (post && !strncmp(r.path, "/file/", 6)) web_file(&r, r.path + 6);
        else if (post && !strcmp(r.path, "/restart")) web_restart(&r);
        else if (post && !nargs) web_error(&r, "Start mstlink with class files or a folder to change code.");
        else if (post && !strcmp(r.path, "/method")) web_method(&r);
        else if (post && !strcmp(r.path, "/remove")) web_remove(&r);
        else if (post && !strcmp(r.path, "/class")) web_class(&r);
        else web_reply(&r, 404, "text/plain", "", "There is nothing here.", 22);
    }
    clear(&notes);
}

/* ---- Main ---------------------------------------------------------------- */

static bool greet(char typed[32])
{
    Reader r;
    if (request(LINK_INFO, NULL, &r) != ANSWERED) return false;
    const char *protocol = next(&r);
    if (strcmp(protocol, LINK_PROTOCOL)) {
        if (probing) { snprintf(trouble, sizeof trouble, "the firmware on %.200s does not fit this mstlink", port_name); return false; }
        note("the firmware on the board does not fit this mstlink; flash it again");
        restore_terminal();
        exit(1);
    }
    snprintf(board_version, sizeof board_version, "%s", next(&r));
    next(&r); /* firmware */
    next(&r); /* bundle */
    snprintf(typed, 32, "%s", next(&r));
    uptime = (uint32_t)strtoul(next(&r), NULL, 10);
    snprintf(machine, sizeof machine, "%s", next(&r)); /* empty from older firmware */
    return true;
}

/* Whether the board at the other end says it is this device. On Linux it may be a pretend one. */
static bool board_is(const Device *d)
{
    const char *chip = NULL;
    for (const char *p = machine; (p = strstr(p, " ("));) chip = p++;
    if (!chip || (size_t)(chip - machine) != strlen(d->name) || memcmp(machine, d->name, strlen(d->name)) != 0) return false;
    return !d->chip || !strncmp(chip + 2, d->chip, strlen(d->chip)) || !strcmp(chip + 2, "Linux)");
}

/* Find the board that is the current device; code never goes to another one.
 * At first, with a whole project, any of its devices will do. */
static bool open_device(void)
{
    static bool chosen;
    if (looked && now_ms() - looked < 3000) return false;
    load_devices();
    Strings ports = {0};
    if (device && is_place(device)) {
        add_string_to(&ports, device);
    } else {
        glob_t g = {0};
        glob("/dev/serial/by-id/usb-MicroSmalltalk_*", 0, NULL, &g);
        glob("/dev/serial/by-id/usb-Espressif_USB_JTAG*", GLOB_APPEND, NULL, &g);
        for (size_t i = 0; i < g.gl_pathc; i++)
            if (!device || strcasestr(strrchr(g.gl_pathv[i], '/') + 1, device)) add_string_to(&ports, g.gl_pathv[i]);
        globfree(&g);
    }
    char typed[32], what[sizeof trouble];
    bool found = false;
    const char *name = devices[current].name;
    snprintf(what, sizeof what, "%s is not connected", name);
    for (int any = 0; any < (chosen || switched ? 1 : 2) && !found; any++) {
        for (size_t i = 0; i < ports.n && !found && !quit; i++) {
            if (!open_port(ports.items[i])) {
                const char *why = errno == EBUSY ? "in use by another program" : strerror(errno);
                snprintf(what, sizeof what, "%s is not connected; %.200s: %s", name, ports.items[i], why);
                continue;
            }
            trouble[0] = 0;
            probing = true;
            bool answered = greet(typed);
            probing = false;
            if (answered) {
                for (size_t k = 0; k < ndevices && !found; k++) {
                    if (!(any ? board_is(&devices[k]) : k == current && board_is(&devices[k]))) continue;
                    current = k;
                    found = true;
                }
                if (!found)
                    snprintf(what, sizeof what, "%s is not connected; %.100s is %s%s", name, port_name, strstr(machine, " (") ? "" : "a board without a table: ",
                             machine[0] ? machine : "one with older firmware");
            } else {
                snprintf(what, sizeof what, "%s is not connected; %.200s", name, trouble[0] ? trouble : "a board does not answer");
            }
            if (found) snprintf(board, sizeof board, "%s", ports.items[i]);
            else hang_up();
        }
    }
    chosen = true;
    looked = found ? 0 : now_ms() | 1;
    free_strings(&ports);
    if (found) trouble[0] = 0;
    else snprintf(trouble, sizeof trouble, "%s", what);
    return found;
}

/* ---- Files on the board -------------------------------------------------- */

/* Like request(); what is wrong ends up in `problem`. */
static bool ask_file(uint8_t op, const Data *d, Reader *r)
{
    Outcome o = request(op, d, r);
    if (o == LOST) snprintf(problem, sizeof problem, "The board is not connected.");
    if (o == REFUSED) snprintf(problem, sizeof problem, "%.300s", (const char *)answer);
    return o == ANSWERED;
}

/* The contents, or NULL. If the program saves the file meanwhile, begin again. */
static char *get_board_file(const char *name, size_t *n)
{
    static Data d;
    char number[24];
    for (int attempt = 0; attempt < 5; attempt++) {
        Text t = {0};
        uint32_t hash = 0;
        size_t size = 0;
        do {
            Reader r;
            d = (Data){0};
            put_string(&d, name);
            snprintf(number, sizeof number, "%zu", t.n);
            put_string(&d, number);
            put_string(&d, "1024");
            if (!ask_file(LINK_FILE_READ, &d, &r)) { clear(&t); return NULL; }
            size_t now = strtoul(next(&r), NULL, 10);
            const char *all = next(&r);
            if (!t.n) { size = now; hash = (uint32_t)strtoul(all, NULL, 16); }
            if (now != size || (r.p == r.end && t.n < size)) break;
            append(&t, r.p, (size_t)(r.end - r.p));
        } while (t.n < size);
        if (t.n == size && hash_bytes((const uint8_t *)t.s, (uint32_t)size) == hash) {
            *n = size;
            return t.s ? t.s : must(strdup(""));
        }
        clear(&t);
    }
    snprintf(problem, sizeof problem, "%.63s changes all the time", name);
    return NULL;
}

/* The board has the old contents until all of the new ones are there. *same:
 * it had them already. */
static bool put_board_file(const char *name, const char *data, size_t n, bool *same)
{
    static Data d;
    char size[24], hash[16], handle[16] = "", position[24];
    snprintf(size, sizeof size, "%zu", n);
    snprintf(hash, sizeof hash, "%08x", (unsigned)hash_bytes((const uint8_t *)data, (uint32_t)n));
    size_t at = 0;
    *same = false;
    for (const char *what = "b"; *what; what = *what == 'f' ? "" : at < n ? "w" : "f") {
        snprintf(position, sizeof position, "%zu", at);
        d = (Data){0};
        const char *const strings[] = {what, name, size, hash, handle, position};
        for (int i = 0; i < 6; i++) put_string(&d, strings[i]);
        if (*what == 'w') {
            size_t piece = n - at < 256 ? n - at : 256; /* the program waits while a piece is written */
            memcpy(d.data + d.n, data + at, piece);
            d.n += (uint32_t)piece;
            at += piece;
        }
        Reader r;
        if (!ask_file(LINK_FILE_WRITE, &d, &r)) return false;
        if (*what == 'b') {
            snprintf(handle, sizeof handle, "%s", next(&r));
            if (!*handle) { *same = true; return true; }
        }
    }
    return true;
}
static bool remove_board_file(const char *name)
{
    static Data d;
    d = (Data){0};
    put_string(&d, name);
    return ask_file(LINK_FILE_REMOVE, &d, NULL);
}

/* What the board would say to a .json file, before it gets it. */
typedef struct { const char *text; size_t n; } Contents;
static void define_contents(VM *vm, void *ctx)
{
    const Contents *c = ctx;
    define_global(vm, intern_z(vm, "FileContents"), OOP_NIL);
    oop s = new_string(vm, C_String, c->text, (uint32_t)c->n);
    push(vm, s);
    define_global(vm, intern_z(vm, "FileContents"), s);
    vm->sp--;
}
static Text judgement;
static void judge(void *ctx, const char *s, size_t n) { (void)ctx; append(&judgement, s, n); }
static bool is_proper(const char *name, const char *text, size_t n)
{
    static const char code[] = "[Json read: FileContents. 'ok'] on: Error do: [:e | e description]";
    size_t length = strlen(name);
    if (length < 5 || strcasecmp(name + length - 5, ".json")) return true;
    VMConfig cfg = {.heap_bytes = 16 << 20, .ot_entries = 1 << 20, .write = judge};
    VM *vm = must(vm_new(&cfg));
    Contents c = {text, n};
    clear(&judgement);
    bool ok = vm_load(vm, mst_base_image, mst_base_image_size) && vm_try(vm, define_contents, &c);
    if (ok) vm_repl(vm, code, sizeof code - 1, true);
    ok = ok && judgement.n == 5 && !memcmp(judgement.s, "'ok'\n", 5);
    if (!ok) {
        /* It is printed as a String: 'line 1, ...' */
        size_t from = judgement.n && judgement.s[0] == '\'', end = judgement.n > from + 2 ? judgement.n - 1 - from : judgement.n;
        snprintf(problem, sizeof problem, "%.63s is not proper JSON: %.*s", name, (int)(end - from), judgement.n ? judgement.s + from : vm->error);
    }
    clear(&judgement);
    vm_delete(vm);
    return ok;
}

/* A break restarts an STM32 or an RP2040, whatever its program does. */
static bool restart_board(void)
{
    if (fd < 0) snprintf(problem, sizeof problem, "The board is not connected.");
    else if (!isatty(fd) || !(strstr(machine, "STM32") || strstr(machine, "RP2040"))) snprintf(problem, sizeof problem, "This board cannot be restarted from here.");
    else {
        note("restarting the board");
        tcsendbreak(fd, 0);
        return true;
    }
    return false;
}

/* What the options say, once and in their order */
typedef struct { char what; const char *name; } FileAction;
static FileAction *file_actions;
static size_t nfile_actions;
static bool carry_out_file_action(const FileAction *a)
{
    const char *slash = strrchr(a->name ? a->name : "", '/'), *name = slash ? slash + 1 : a->name;
    size_t n, old;
    Reader r;
    bool ok = false, same;
    char *data = NULL;
    if (a->what == 'l') {
        if (!ask_file(LINK_FILES, NULL, &r)) return false;
        if (r.p == r.end) puts("there are no files");
        while (r.p < r.end) {
            const char *each = next(&r);
            printf("%7s  %s\n", next(&r), each);
        }
        return true;
    }
    if (a->what == 'g') {
        /* On the board a name can have slashes. Here it goes into this folder. */
        data = get_board_file(a->name, &n);
        char *here = data ? read_file(name, &old) : NULL;
        if (here && !force && (old != n || memcmp(here, data, n)))
            snprintf(problem, sizeof problem, "%s is here already, and differs; -f replaces it", name);
        else if (data && write_file(name, data, n)) {
            printf("got %s, %zu bytes\n", name, n);
            ok = true;
        }
        free(here);
    } else if (a->what == 'p') {
        data = read_file(a->name, &n);
        if (!data) snprintf(problem, sizeof problem, "%s: %s", a->name, strerror(errno));
        else if (is_proper(name, data, n) && put_board_file(name, data, n, &same)) {
            printf(same ? "the board has the same %s\n" : "put %s, %zu bytes\n", name, n);
            ok = true;
        }
    } else if (remove_board_file(a->name)) {
        printf("removed %s\n", a->name);
        ok = true;
    }
    free(data);
    return ok;
}
static int carry_out_file_actions(void)
{
    for (size_t i = 0; i < nfile_actions; i++) {
        problem[0] = 0;
        if (carry_out_file_action(&file_actions[i])) continue;
        if (problem[0]) fprintf(stderr, "%s\n", problem);
        return 1;
    }
    return 0;
}

static bool sync_files(bool *lost)
{
    Project p;
    *lost = false;
    load_devices();
    if (project && !devices[current].error[0] && !board_is(&devices[current])) {
        note("this board is not %s; nothing is sent", devices[current].name);
        hang_up();
        *lost = true;
        return false;
    }
    if (!open_or_note(&p)) return false;
    bool ok = sync_all(&p, lost);
    close_project(&p);
    return ok;
}

static int session(void)
{
    bool told = false, lost = false;
    for (;;) {
        static char told_trouble[sizeof trouble];
        if (switched) told = false;
        while (!quit && !(project ? open_device() : open_line())) {
            switched = false;
            if (project) {
                if (strcmp(trouble, told_trouble)) note("%s%s", trouble, once ? "" : "; waiting for it");
                strcpy(told_trouble, trouble);
            } else if (once || !told) note("%s: %s%s", device ? device : "the board", errno == EBUSY ? "in use by another program" : errno == ENOTUNIQ ? "there are several boards; choose one with -d" : strerror(errno),
                                    once ? "" : "; waiting for it");
            told = true;
            if (once) return 1;
            struct pollfd in[1 + WEB_POLLS] = {{terminal ? STDIN_FILENO : -1, POLLIN, 0}};
            char c;
            int pages = web ? web_polls(in + 1) : 0;
            if (poll(in, (nfds_t)(1 + pages), 500) > 0 && in[0].revents) quit = read(STDIN_FILENO, &c, 1) != 1 || c == KEY_EXIT || c == KEY_EXIT_2 || c == 3;
            if (web) web_receive();
            serve_page();
        }
        if (quit) return 0;
        switched = false;
        told_trouble[0] = 0;
        char typed[32] = "", typed_now[32];
        uint64_t files = 0;
        uint32_t asked = 0, uptime_before = 0;
        bool changed = false, ok = true;
        if (greet(typed)) {
            if (nfile_actions) return carry_out_file_actions();
            if (told || !once) note("connected to %s%s%s", project ? devices[current].name : "", project ? " on " : "", device && is_place(device) ? device : strrchr(board, '/') + 1);
            told = false;
            uptime_before = uptime;
            forget(&seen_typed);
            files = fingerprint();
            if (nargs) {
                /* What is in the files is not news. */
                Project p;
                if (open_or_note(&p)) {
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
            files = fingerprint(); /* before sending: a file saved meanwhile is news */
            if (nargs && fd >= 0) ok = sync_files(&lost);
        }
        if (once) return ok && fd >= 0 && !lost ? 0 : 1;
        while (fd >= 0 && !quit) {
            pump(300, true);
            link_done(&incoming); /* nothing was asked */
            serve_page();
            if (fd < 0) break;
            keep_debugging();
            if (fd < 0) break;
            uint64_t now = nargs ? fingerprint() : files;
            if (now != files) {
                pump(100, false); /* let the editor finish */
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
                files = fingerprint();
                if (nargs) sync_files(&lost);
            }
            uptime_before = uptime;
            if (!strcmp(typed, typed_now)) continue;
            strcpy(typed, typed_now);
            changed = false;
            collect(&changed);
            if (changed) files = fingerprint();
            if (changed && fd >= 0) sync_files(&lost);
        }
        if (debugging && fd >= 0) link_send(write_line, NULL, 0, LINK_PROCESSES, "0", 2); /* goodbye */
        hang_up();
        if (quit) return 0;
        if (!switched) note("lost the connection");
    }
}

int main(int argc, char **argv)
{
    int opt, port = 0;
    static const struct option long_options[] = {{"files", no_argument, NULL, 'L'}, {"get", required_argument, NULL, 'G'}, {"put", required_argument, NULL, 'P'}, {"remove", required_argument, NULL, 'R'}, {0}};
    file_actions = must(calloc((size_t)argc, sizeof *file_actions));
    while ((opt = getopt_long(argc, argv, "d:l:w:1pf", long_options, NULL)) != -1) {
        if (opt == 'd') device = optarg;
        else if (opt == 'l') changes_path = optarg;
        else if (opt == 'w') port = atoi(optarg) > 0 && atoi(optarg) < 65536 ? atoi(optarg) : -1;
        else if (opt == '1') once = true;
        else if (opt == 'p') pull = true;
        else if (opt == 'f') force = true;
        else if (strchr("LGPR", opt)) file_actions[nfile_actions++] = (FileAction){(char)(opt + 'a' - 'A'), optarg};
        else {
            fprintf(stderr, "usage: %s [options] [class files or folders... | a device | a project]\n"
                            "Sends changed methods to a running board, again whenever a file is saved, and is\n"
                            "a terminal for its prompt. Ctrl-X or Ctrl-] ends it.\n"
                            "A device is a folder with a device.txt, and a project is a folder of devices; then\n"
                            "code only goes to the board that is that device.\n"
                            "  -w PORT    also show a class browser and debugger, at http://localhost:PORT\n"
                            "  -1         send the changes once and exit\n"
                            "  -p         put methods that were edited on the board into the files\n"
                            "  -f         discard such edits when they differ from the files\n"
                            "  -l FILE    where to log every change (default changes.st)\n"
                            "  -d DEVICE  serial device, part of the name of a board on USB, or host:port of\n"
                            "             \"mst -l port\"; not needed if there is only one board\n"
                            "Files in the flash of the board; with these, nothing else is done:\n"
                            "  --files        list them\n"
                            "  --get NAME     copy one into this folder; -f replaces what is there\n"
                            "  --put FILE     copy one to the board. A .json file is checked first\n"
                            "  --remove NAME  remove one from the board\n", argv[0]);
            return 2;
        }
    }
    args = argv + optind;
    nargs = (size_t)(argc - optind);
    if (pull && force) { fputs("-p and -f contradict each other\n", stderr); return 2; }
    if (once && !nargs) { fputs("-1 needs class files\n", stderr); return 2; }
    if (nfile_actions && (once || port || pull)) { fputs("--files, --get, --put and --remove do not go together with -1, -p or -w\n", stderr); return 2; }
    if (nargs == 1 && is_folder(args[0])) {
        Strings found = {0};
        if (!is_device(args[0])) found = find_devices(args[0]);
        if (is_device(args[0]) || found.n) project = args[0];
        if (project && found.n > 1 && !port) {
            fprintf(stderr, "%s has several devices. Choose one, or use -w to have them all in the browser:\n", project);
            for (size_t i = 0; i < found.n; i++) fprintf(stderr, "  %s\n", found.items[i]);
            return 2;
        }
        free_strings(&found);
        load_devices();
    }
    if (nfile_actions && nargs && !project) { fputs("--files, --get, --put and --remove take a device or project, but no class files\n", stderr); return 2; }
    once |= nfile_actions > 0;
    for (size_t i = 0; nargs > 1 && i < nargs; i++)
        if (is_folder(args[i]) && is_device(args[i])) { fprintf(stderr, "%s is a device, and has to be the only argument\n", args[i]); return 2; }
    bool several = false;
    if (!project && !(device && is_place(device)) && !find_board(false, &several) && several) {
        fputs("There are several boards. Choose one with -d and a part of its name, such as -d ESP or -d STM32:\n", stderr);
        find_board(true, &several);
        return 2;
    }
    if (port < 0) { fputs("-w needs a port number, such as 8001\n", stderr); return 2; }
    if (once && port) { fputs("-1 and -w do not go together\n", stderr); return 2; }
    web = port && web_open(port);
    if (port && !web) { fprintf(stderr, "port %d: %s\n", port, strerror(errno)); return 1; }
    terminal = !once && isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_termios) == 0;
    if (terminal) {
        struct termios raw = saved_termios;
        cfmakeraw(&raw);
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
        note("Ctrl-X ends this");
    }
    if (web) note("the class browser and debugger are at http://localhost:%d", port);
    int status = session();
    restore_terminal();
    if (terminal) puts("");
    return status;
}
