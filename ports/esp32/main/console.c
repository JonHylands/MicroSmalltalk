#include "console.h"

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_timer.h"

#define CTRL_B 2
#define CTRL_C 3

static StreamBufferHandle_t input;
static VM *volatile attached;
static Link *packets;
static VM *requested; /* the one that packets are for */
static void (*serve_idle)(VM *vm);

/* Runs on the other core, so that Ctrl-C gets through whatever Smalltalk is
 * doing. Text typed or pasted meanwhile waits in the buffer. */
static void reader(void *arg)
{
    uint8_t buf[64];
    for (;;) {
        int n = usb_serial_jtag_read_bytes(buf, sizeof buf, portMAX_DELAY);
        for (int i = 0; i < n; i++) {
            uint8_t text[4];
            uint32_t k = link_feed(packets, buf[i], esp_timer_get_time() / 1000, text);
            for (uint32_t t = 0; t < k; t++) {
                VM *vm = attached;
                if (text[t] == CTRL_C && vm) vm->interrupt = true;
                /* Never wait for room: a Ctrl-C may be behind this. */
                else xStreamBufferSend(input, &text[t], 1, vm ? 0 : portMAX_DELAY);
            }
        }
        /* Not only when it has just arrived: at boot that is before there is a VM. */
        if (link_ready(packets) && requested) requested->request = true;
    }
}

void console_init(Link *link)
{
    packets = link;
    usb_serial_jtag_driver_config_t cfg = {.tx_buffer_size = 1024, .rx_buffer_size = 4096};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    input = xStreamBufferCreate(8192, 1);
    xTaskCreatePinnedToCore(reader, "console", 3072, NULL, 10, NULL, 0);
}

/* While it connects, a PC can echo our own boot messages back at us. */
void console_discard_input(void) { xStreamBufferReset(input); }

void console_attach(VM *vm) { attached = vm; }

static void put(const char *s, size_t n)
{
    /* With nobody listening, output is dropped instead of waited for. */
    while (n && usb_serial_jtag_is_connected()) {
        int sent = usb_serial_jtag_write_bytes(s, n, pdMS_TO_TICKS(100));
        if (sent <= 0) return;
        s += sent;
        n -= sent;
    }
}

void console_write_raw(void *ctx, const char *s, size_t n) { put(s, n); }

void console_idle(VM *vm, void (*fn)(VM *vm))
{
    serve_idle = fn;
    requested = vm;
}

void console_write(void *ctx, const char *s, size_t n)
{
    size_t from = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '\n') continue;
        put(s + from, i - from);
        put("\r\n", 2);
        from = i + 1;
    }
    put(s + from, n - from);
}

static int next_char(void)
{
    uint8_t c;
    while (xStreamBufferReceive(input, &c, 1, pdMS_TO_TICKS(10)) != 1)
        if (requested && requested->request) serve_idle(requested);
    return c;
}

int console_read_line(char *buf, size_t size)
{
    static bool after_cr; /* the LF of a CR LF is not another line */
    size_t n = 0;
    for (;;) {
        int c = next_char();
        bool skip = c == '\n' && after_cr;
        after_cr = c == '\r';
        if (skip) continue;
        if (c == CTRL_C) {
            put("^C\r\n", 4);
            return KEY_CTRL_C;
        }
        if (c == CTRL_B) {
            put("\r\n", 2);
            return KEY_CTRL_B;
        }
        if (c == '\r' || c == '\n') {
            put("\r\n", 2);
            buf[n++] = '\n';
            return n;
        }
        if (c == 8 || c == 127) {
            /* A UTF-8 character is several bytes but one place on screen. */
            while (n && (buf[n - 1] & 0xC0) == 0x80) n--;
            if (n) {
                n--;
                put("\b \b", 3);
            }
            continue;
        }
        if (c == 27) { /* swallow arrow keys and the like: ESC [ ... letter */
            if (next_char() == '[') do c = next_char(); while (c < 0x40);
            continue;
        }
        if (c == '\t') c = ' ';
        if (c < 32 || n >= size - 1) continue;
        buf[n++] = c;
        char echo = c;
        put(&echo, 1);
    }
}
