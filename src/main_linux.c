/* Linux front end: a REPL on stdin and stdout. */
#define _POSIX_C_SOURCE 200809L
#include "settings.h"
#include "table.h"
#include "hal.h"
#include "hal_linux.h"
#include "link.h"
#include "vm.h"

#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_stdout(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    fwrite(s, 1, n, stdout);
}

/* Made by mstc from lib/ */
extern const uint32_t mst_base_image[];
extern const size_t mst_base_image_size;

static void log_hardware(const char *line)
{
    fflush(stdout);
    fprintf(stderr, "[%s]\n", line);
}

static VM *running;
static volatile sig_atomic_t ctrl_c;
static void on_interrupt(int sig)
{
    (void)sig;
    ctrl_c = 1;
    if (!running) return;
    vm_interrupt(running);
    vm_input(running);
}

/* ---- For mstlink: a port on this computer only -------------------------- */

static uint8_t link_buf[40000];
static Link mst_link = {.buf = link_buf, .cap = sizeof link_buf};
static int listener = -1;
static int client = -1; /* use __atomic for this one */

static void send_client(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    while (n) {
        ssize_t sent = send(__atomic_load_n(&client, __ATOMIC_ACQUIRE), s, n, MSG_NOSIGNAL);
        if (sent <= 0) return;
        s += sent;
        n -= (size_t)sent;
    }
}

static void serve_running(void *ctx, VM *vm) { (void)ctx; link_serve(vm, &mst_link, true, send_client, NULL); }

static void *link_thread(void *ctx)
{
    VM *vm = ctx;
    for (;;) {
        int c = accept(listener, NULL, NULL);
        if (c < 0) continue;
        int yes = 1;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes); /* a packet is written in pieces */
        __atomic_store_n(&client, c, __ATOMIC_RELEASE);
        uint8_t buf[4096], text[4];
        for (ssize_t n; (n = recv(c, buf, sizeof buf, 0)) > 0;)
            for (ssize_t i = 0; i < n; i++) {
                link_feed(&mst_link, buf[i], (uint32_t)(hal_microseconds() / 1000), text);
                if (link_ready(&mst_link)) vm_request(vm);
            }
        __atomic_store_n(&client, -1, __ATOMIC_RELEASE);
        close(c);
    }
    return NULL;
}

static void start_thread(void *(*fn)(void *), void *ctx)
{
    pthread_t thread;
    sigset_t all, old; /* signals, like Ctrl-C, are for the main thread */
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &old);
    if (pthread_create(&thread, NULL, fn, ctx) != 0) exit(1);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

static void start_link(VM *vm, uint32_t port)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    int on = 1;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (listener < 0 || bind(listener, (struct sockaddr *)&a, sizeof a) != 0 || listen(listener, 1) != 0) {
        perror("cannot open the port for mstlink");
        exit(1);
    }
    start_thread(link_thread, vm);
}

/* ---- Keyboard ------------------------------------------------------------ */

static sem_t look;
static volatile bool readable;
static void *stdin_thread(void *ctx)
{
    for (;;) {
        while (sem_wait(&look) != 0) {}
        struct pollfd p = {STDIN_FILENO, POLLIN, 0};
        poll(&p, 1, -1);
        readable = true;
        vm_input(ctx);
    }
    return NULL;
}

/* Let the other processes run until there is something to read. False after
 * Ctrl-C. */
static bool wait_for_input(VM *vm)
{
    static bool looking;
    if (!looking) sem_post(&look);
    looking = true;
    while (!readable && !ctrl_c) vm_idle(vm, false);
    if (ctrl_c) {
        ctrl_c = 0;
        return false;
    }
    looking = readable = false;
    return true;
}

static uint32_t number_arg(const char *s, uint32_t max)
{
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (*end || end == s || v == 0 || v > max) {
        fprintf(stderr, "bad number: %s\n", s);
        exit(2);
    }
    return (uint32_t)v;
}

static const void *map_file(const char *path, size_t *size)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0) { perror(path); exit(1); }
    *size = (size_t)st.st_size;
    /* Read-only, like flash: a stray write is caught. */
    const void *p = *size ? mmap(NULL, *size, PROT_READ, MAP_PRIVATE, fd, 0) : NULL;
    if (!p || p == MAP_FAILED) { fprintf(stderr, "%s: cannot read\n", path); exit(1); }
    close(fd);
    return p;
}

int main(int argc, char **argv)
{
    VMConfig cfg = {.heap_bytes = 224 * 1024, .young_bytes = 32 * 1024, .ot_entries = 8192, .write = write_stdout, .serve = serve_running};
    uint32_t port = 0;
    bool safe = false, copy = false;
    int opt;
    bool bad = false;
    while ((opt = getopt(argc, argv, "m:o:l:t:srv")) != -1) {
        if (opt == 'm') cfg.heap_bytes = number_arg(optarg, 1024 * 1024) * 1024;
        else if (opt == 'o') cfg.ot_entries = number_arg(optarg, 1u << 24);
        else if (opt == 'l') port = number_arg(optarg, 65535);
        else if (opt == 's') safe = true;
        else if (opt == 't') {
            size_t n;
            const void *table = map_file(optarg, &n);
            if (!board_use(table, n)) { fprintf(stderr, "%s is not a table from mstc -t\n", optarg); return 1; }
        }
        else if (opt == 'r') copy = true;
        else if (opt == 'v') hal_log = log_hardware;
        else { bad = true; break; }
    }
    if (bad || optind < argc - 1) {
        fprintf(stderr, "usage: %s [options] [bundle]\n"
                        "  -m KB       heap size\n  -o entries  object table size\n"
                        "  -l port     let mstlink on this computer connect to this port\n"
                        "  -t file     the table of the board, made by mstc -t\n"
                        "  -s          safe boot: load the bundle but run none of it\n"
                        "  -r          copy classes and method dictionaries to RAM\n"
                        "  -v          show what the pretend hardware does\n", argv[0]);
        return 2;
    }
    settings_start();
    VM *vm = vm_new(&cfg);
    if (!vm) {
        fprintf(stderr, "not enough memory to start\n");
        return 1;
    }
    bool loaded = vm_load(vm, mst_base_image, mst_base_image_size);
    if (loaded && optind < argc) {
        size_t size;
        const void *bundle = map_file(argv[optind], &size);
        loaded = vm_load(vm, bundle, size);
    }
    if (!loaded || (copy && !vm_copy_classes(vm))) {
        fprintf(stderr, "cannot start: %s\n", vm->error);
        return 1;
    }
    running = vm;
    vm_machine = board_title(vm_machine);
    struct sigaction action = {.sa_handler = on_interrupt, .sa_flags = 0};
    if (isatty(STDIN_FILENO)) sigaction(SIGINT, &action, NULL);
    bool tty = isatty(STDIN_FILENO), ok = true;
    if (tty)
        printf("MicroSmalltalk v" MST_VERSION " on " __DATE__ "; %s\n"
               "Heap: %u of %u KB used, %u of %u objects. Ctrl-C interrupts, Ctrl-D quits.\n",
               vm_machine, (vm->heap_used + vm->young_used) / 1024, (vm->heap_size + vm->young_size) / 1024, vm->ot_live, vm->ot_size);
    setvbuf(stdin, NULL, _IONBF, 0); /* so that poll knows about all input */
    sem_init(&look, 0, 0);
    start_thread(stdin_thread, vm);
    if (port) start_link(vm, port);
    if (!safe && !vm_start(vm)) ok = false;

    fflush(stdout);
    Prompt prompt = {0};
    char *line = NULL;
    size_t size = 0;
    for (;;) {
        if (tty) fputs(prompt_string(&prompt), stdout);
        fflush(stdout);
        if (!wait_for_input(vm)) { /* Ctrl-C */
            puts("");
            prompt_cancel(&prompt);
            continue;
        }
        ssize_t n = getline(&line, &size, stdin);
        if (n < 0) break;
        ctrl_c = 0;
        if (prompt_line(vm, &prompt, line, (size_t)n) == REPL_ERROR) ok = false;
        ctrl_c = 0; /* that was for this line */
    }
    if (prompt_end(vm, &prompt) == REPL_ERROR) ok = false;
    if (tty) puts("");
    else vm_idle(vm, true); /* a script is done when its processes are */
    if (vm->process_errors) ok = false;
    free(line);
    running = NULL;
    vm_delete(vm);
    return ok || tty ? 0 : 1;
}
