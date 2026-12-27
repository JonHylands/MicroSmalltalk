#include "console.h"

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_timer.h"

#define CTRL_C 3

static StreamBufferHandle_t input;
static VM *volatile attached;
static volatile bool busy;

/* Runs on the other core, so that Ctrl-C gets through whatever Smalltalk is
 * doing. Text typed or pasted meanwhile waits in the buffer. */
static void reader(void *arg)
{
    uint8_t buf[64];
    for (;;) {
        int n = usb_serial_jtag_read_bytes(buf, sizeof buf, portMAX_DELAY);
        for (int i = 0; i < n; i++) {
            uint8_t text[4];
            uint32_t k = link_feed(&port_packets, buf[i], esp_timer_get_time() / 1000, text);
            for (uint32_t t = 0; t < k; t++) {
                if (text[t] == CTRL_C && attached) vm_interrupt(attached);
                if (text[t] == CTRL_C && busy) continue;
                /* Never wait for room when a Ctrl-C may be behind this. */
                xStreamBufferSend(input, &text[t], 1, busy ? 0 : portMAX_DELAY);
                if (attached) vm_input(attached);
            }
        }
        /* Not only when it has just arrived: at boot that is before there is a VM. */
        if (link_ready(&port_packets) && attached) vm_request(attached);
    }
}

void console_init(void)
{
    usb_serial_jtag_driver_config_t cfg = {.tx_buffer_size = 1024, .rx_buffer_size = 4096};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    input = xStreamBufferCreate(8192, 1);
    xTaskCreatePinnedToCore(reader, "console", 3072, NULL, 10, NULL, 0);
}

/* While it connects, a PC can echo our own boot messages back at us. */
void console_discard_input(void) { xStreamBufferReset(input); }

void console_attach(VM *vm) { attached = vm; }
void console_busy(bool b) { busy = b; }

/* The driver can say no for a moment while a PC is there: it looks for the signal
 * that comes every millisecond, and sometimes just misses it. */
static bool somebody_there(void)
{
    static int64_t seen = -1000000;
    int64_t now = esp_timer_get_time();
    if (usb_serial_jtag_is_connected()) seen = now;
    return now - seen < 100000;
}

void console_put(const char *s, size_t n)
{
    /* With nobody listening, output is dropped instead of waited for. */
    while (n && somebody_there()) {
        int sent = usb_serial_jtag_write_bytes(s, n, pdMS_TO_TICKS(100));
        if (sent <= 0) return;
        s += sent;
        n -= sent;
    }
}

bool console_get(uint8_t *c) { return xStreamBufferReceive(input, c, 1, 0) == 1; }
void port_delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
