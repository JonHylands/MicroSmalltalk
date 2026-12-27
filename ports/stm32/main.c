/* Micro Smalltalk on the STM32F405: 1 MB of flash, 192 KB of RAM. */
#include "board.h"
#include "hal.h"

#include <string.h>

#define OBJECTS 4096
#define YOUNG (14 * 1024)
#define KEY 45 /* C13, high while pressed */

/* Memory is handed out once and never given back. All of it starts as 0. */
static uint8_t *fast_next = fast_start, *slow_next = slow_start;
static void *take(uint8_t **next, const uint8_t *end, size_t bytes)
{
    uint8_t *p = (uint8_t *)(((uintptr_t)*next + 7) & ~(uintptr_t)7);
    if (p > end || bytes > (size_t)(end - p)) return NULL;
    *next = p + bytes;
    return memset(p, 0, bytes);
}
static void *alloc(size_t bytes, bool fast)
{
    void *p = fast ? take(&fast_next, fast_end, bytes) : NULL;
    return p ? p : take(&slow_next, slow_end, bytes);
}
static void dealloc(void *p) { (void)p; }

static const char *safe_boot_reason(void)
{
    bool pressed;
    if (crash_report()) return crash_report();
    hal_pin_mode(KEY, HAL_INPUT_PULLDOWN);
    port_delay(10);
    return hal_pin_read(KEY, &pressed) && pressed ? "the KEY button is held down" : NULL;
}

int main(void)
{
    static uint8_t packet[8 * 1024];
    port_packets.buf = packet;
    port_packets.cap = sizeof packet;
    hal_init();
    console_init();
    VMConfig cfg = {
        .heap_bytes = (size_t)(slow_end - slow_start) - OBJECTS * 4 - OBJECTS / 8 - 64,
        .young_bytes = YOUNG, .ot_entries = OBJECTS,
        .write = port_write, .alloc = alloc, .dealloc = dealloc, .serve = port_serve,
    };
    port_run(vm_new(&cfg), "STM32F405", *BUNDLE == 0xFFFFFFFF ? NULL : BUNDLE, BUNDLE_SIZE, safe_boot_reason);
}
