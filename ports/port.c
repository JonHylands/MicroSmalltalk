#include "port.h"
#include "table.h"

#include <stdio.h>
#include <string.h>

extern const uint32_t mst_base_image[];
extern const size_t mst_base_image_size;

#define CTRL_B 2
#define CTRL_C 3

Link port_packets; /* from mstlink */
static VM *the_vm;

static void write_raw(void *ctx, const char *s, size_t n) { (void)ctx; console_put(s, n); }

void port_write(void *ctx, const char *s, size_t n)
{
    (void)ctx;
    size_t from = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '\n') continue;
        console_put(s + from, i - from);
        console_put("\r\n", 2);
        from = i + 1;
    }
    console_put(s + from, n - from);
}

void port_serve(void *ctx, VM *vm) { (void)ctx; link_serve(vm, &port_packets, true, write_raw, NULL); }

static void say(const char *s) { port_write(NULL, s, strlen(s)); }

/* Read and echo a line, newline included. Returns its length, or one of these
 * if that key was pressed. */
enum { KEY_CTRL_C = -1, KEY_CTRL_B = -2 };

static int next_char(void)
{
    uint8_t c;
    while (!console_get(&c)) vm_idle(the_vm, false);
    return c;
}

static int read_line(char *buf, size_t size)
{
    static bool after_cr; /* the LF of a CR LF is not another line */
    size_t n = 0;
    for (;;) {
        int c = next_char();
        bool skip = c == '\n' && after_cr;
        after_cr = c == '\r';
        if (skip) continue;
        if (c == CTRL_C) {
            console_put("^C\r\n", 4);
            return KEY_CTRL_C;
        }
        if (c == CTRL_B) {
            console_put("\r\n", 2);
            return KEY_CTRL_B;
        }
        if (c == '\r' || c == '\n') {
            console_put("\r\n", 2);
            buf[n++] = '\n';
            return (int)n;
        }
        if (c == 8 || c == 127) {
            /* A UTF-8 character is several bytes but one place on screen. */
            while (n && (buf[n - 1] & 0xC0) == 0x80) n--;
            if (n) {
                n--;
                console_put("\b \b", 3);
            }
            continue;
        }
        if (c == 27) { /* swallow arrow keys and the like: ESC [ ... letter */
            if (next_char() == '[') do c = next_char(); while (c < 0x40);
            continue;
        }
        if (c == '\t') c = ' ';
        if (c < 32 || n >= size - 1) continue;
        buf[n++] = (char)c;
        char echo = (char)c;
        console_put(&echo, 1);
    }
}

/* Perhaps nobody was connected yet when this happened, so the header tells it too. */
static char trouble[240];

static void header(const char *chip)
{
    const VM *vm = the_vm;
    char text[240];
    snprintf(text, sizeof text,
             "\nMicroSmalltalk v" MST_VERSION " on " __DATE__ "; %s\n"
             "Heap: %u of %u KB used, %u of %u objects. Ctrl-C interrupts, Ctrl-B shows this again.\n",
             chip, (unsigned)((vm->heap_used + vm->young_used) / 1024), (unsigned)((vm->heap_size + vm->young_size) / 1024),
             (unsigned)vm->ot_live, (unsigned)vm->ot_size);
    say(text);
    say(trouble);
}

static const char *with_board(const char *chip)
{
    static char text[80];
    size_t n;
    const char *name = board_value("name", 4, &n);
    if (!name) return chip;
    snprintf(text, sizeof text, "%.*s (%s)", n > 40 ? 40 : (int)n, name, chip);
    return text;
}

void port_run(VM *vm, const char *chip, const void *bundle, size_t size, const char *(*safe_boot)(void))
{
    if (!vm || !vm_load(vm, mst_base_image, mst_base_image_size)) {
        for (;;) {
            say("Micro Smalltalk cannot start: ");
            say(vm ? vm->error : "not enough memory");
            say("\n");
            port_delay(2000);
        }
    }
    the_vm = vm;
    vm_machine = chip = with_board(chip);
    console_attach(vm);
    console_busy(true);
    if (bundle && !vm_load(vm, bundle, size)) {
        snprintf(trouble, sizeof trouble, "No application: %s\n", vm->error);
    } else if (bundle) {
        const char *reason = safe_boot();
        if (!reason && board_button_down()) reason = "the button is held down";
        if (reason) snprintf(trouble, sizeof trouble, "Application not started, because %s.\n", reason);
        else vm_start(vm);
    }
    console_busy(false);

    static char line[1024];
    Prompt prompt = {0};
    console_discard_input();
    header(chip);
    for (;;) {
        say(prompt_string(&prompt));
        int n = read_line(line, sizeof line);
        if (n < 0) prompt_cancel(&prompt);
        if (n == KEY_CTRL_B) header(chip);
        if (n > 0) {
            console_busy(true);
            prompt_line(vm, &prompt, line, (size_t)n);
            console_busy(false);
        }
    }
}
