/* Micro Smalltalk on the RP2040: 2 MB of flash, 264 KB of RAM. */
#include "board.h"
#include "hal.h"
#include "settings.h"

#include <string.h>

#define OBJECTS 6144
#define YOUNG (20 * 1024)

/* Memory is handed out once and never given back. */
static uint8_t *next = memory_start;
static void *alloc(size_t bytes, bool fast)
{
    (void)fast; /* it is all the same */
    uint8_t *p = (uint8_t *)(((uintptr_t)next + 7) & ~(uintptr_t)7);
    if (p > memory_end || bytes > (size_t)(memory_end - p)) return NULL;
    next = p + bytes;
    return memset(p, 0, bytes);
}
static void dealloc(void *p) { (void)p; }

int main(void)
{
    static uint8_t packet[8 * 1024];
    port_packets.buf = packet;
    port_packets.cap = sizeof packet;
    hal_init();
    settings_start(); /* before USB, which cannot wait while flash is erased */
    console_init();
    start_succeeded();
    VMConfig cfg = {
        .heap_bytes = (size_t)(memory_end - memory_start) - sizeof(VM) - YOUNG - OBJECTS * 4 - OBJECTS / 8 - 64,
        .young_bytes = YOUNG, .ot_entries = OBJECTS,
        .write = port_write, .alloc = alloc, .dealloc = dealloc, .serve = port_serve,
    };
    board_use(BOARD_TABLE, BOARD_MAX);
    VM *vm = vm_new(&cfg);
    port_run(vm, "RP2040", *BUNDLE == 0xFFFFFFFF ? NULL : BUNDLE, BUNDLE_SIZE, crash_report);
}
