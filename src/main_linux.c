/* Linux front end: a REPL on stdin and stdout. */
#define _POSIX_C_SOURCE 200809L
#include "vm.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_stdout(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    fwrite(s, 1, n, stdout);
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

int main(int argc, char **argv)
{
    VMConfig cfg = {.heap_bytes = 256 * 1024, .ot_entries = 8192, .write = write_stdout};
    int opt;
    while ((opt = getopt(argc, argv, "m:o:")) != -1) {
        if (opt == 'm') cfg.heap_bytes = number_arg(optarg, 1024 * 1024) * 1024;
        else if (opt == 'o') cfg.ot_entries = number_arg(optarg, 1u << 24);
        else {
            fprintf(stderr, "usage: %s [-m heap KB] [-o object table entries]\n", argv[0]);
            return 2;
        }
    }
    VM *vm = vm_new(&cfg);
    if (!vm) {
        fprintf(stderr, "not enough memory to start\n");
        return 1;
    }
    running = vm;
    struct sigaction action = {.sa_handler = on_interrupt, .sa_flags = 0};
    if (isatty(STDIN_FILENO)) sigaction(SIGINT, &action, NULL);
    bool tty = isatty(STDIN_FILENO), ok = true;
    if (tty)
        printf("Micro Smalltalk. Heap: %u of %u KB used, %u of %u objects. Ctrl-C interrupts, Ctrl-D quits.\n",
               vm->heap_used / 1024, vm->heap_size / 1024, vm->ot_used, vm->ot_size);

    /* `text` collects lines until they make complete code. An empty line
     * gives up, except inside a string, where it may belong. Ctrl-C always
     * does. */
    char *line = NULL, *text = NULL;
    size_t size = 0, len = 0;
    for (;;) {
        if (tty) fputs(len ? "... " : "st> ", stdout);
        fflush(stdout);
        errno = 0;
        ssize_t n = getline(&line, &size, stdin);
        if (n < 0 && errno == EINTR) {
            clearerr(stdin);
            puts("");
            len = 0;
            continue;
        }
        if (n < 0) break;
        char *grown = realloc(text, len + (size_t)n);
        if (!grown) { fputs("line too long\n", stderr); break; }
        text = grown;
        memcpy(text + len, line, (size_t)n);
        len += (size_t)n;
        bool blank = strspn(line, " \t\r\n") == (size_t)n;
        ReplStatus status = vm_repl(vm, text, len, blank && !vm->in_string);
        if (status == REPL_MORE) continue;
        if (status == REPL_ERROR) ok = false;
        len = 0;
    }
    if (len && vm_repl(vm, text, len, true) == REPL_ERROR) ok = false;
    free(text);
    if (tty) puts("");
    free(line);
    running = NULL;
    vm_delete(vm);
    return ok || tty ? 0 : 1;
}
