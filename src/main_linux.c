/* Linux front end: a REPL on stdin and stdout. */
#define _POSIX_C_SOURCE 200809L
#include "hal_linux.h"
#include "vm.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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
static void on_interrupt(int sig) { (void)sig; if (running) running->interrupt = true; }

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
    VMConfig cfg = {.heap_bytes = 256 * 1024, .ot_entries = 8192, .write = write_stdout};
    bool safe = false, copy = false;
    int opt;
    while ((opt = getopt(argc, argv, "m:o:srv")) != -1) {
        if (opt == 'm') cfg.heap_bytes = number_arg(optarg, 1024 * 1024) * 1024;
        else if (opt == 'o') cfg.ot_entries = number_arg(optarg, 1u << 24);
        else if (opt == 's') safe = true;
        else if (opt == 'r') copy = true;
        else if (opt == 'v') hal_log = log_hardware;
        else optind = argc + 1;
    }
    if (optind < argc - 1 || optind > argc) {
        fprintf(stderr, "usage: %s [options] [bundle]\n"
                        "  -m KB       heap size\n  -o entries  object table size\n"
                        "  -s          safe boot: load the bundle but run none of it\n"
                        "  -r          copy classes and method dictionaries to RAM\n"
                        "  -v          show what the pretend hardware does\n", argv[0]);
        return 2;
    }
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
    struct sigaction action = {.sa_handler = on_interrupt, .sa_flags = 0};
    if (isatty(STDIN_FILENO)) sigaction(SIGINT, &action, NULL);
    bool tty = isatty(STDIN_FILENO), ok = true;
    if (tty)
        printf("MicroSmalltalk v" MST_VERSION " on " __DATE__ "; Linux\n"
               "Heap: %u of %u KB used, %u of %u objects. Ctrl-C interrupts, Ctrl-D quits.\n",
               vm->heap_used / 1024, vm->heap_size / 1024, vm->ot_live, vm->ot_size);
    if (!safe && !vm_start(vm)) ok = false;

    fflush(stdout);
    Prompt prompt = {0};
    char *line = NULL;
    size_t size = 0;
    for (;;) {
        if (tty) fputs(prompt_string(&prompt), stdout);
        fflush(stdout);
        errno = 0;
        ssize_t n = getline(&line, &size, stdin);
        if (n < 0 && errno == EINTR) { /* Ctrl-C */
            clearerr(stdin);
            puts("");
            prompt_cancel(&prompt);
            continue;
        }
        if (n < 0) break;
        if (prompt_line(vm, &prompt, line, (size_t)n) == REPL_ERROR) ok = false;
    }
    if (prompt_end(vm, &prompt) == REPL_ERROR) ok = false;
    if (tty) puts("");
    free(line);
    running = NULL;
    vm_delete(vm);
    return ok || tty ? 0 : 1;
}
