/* Micro Smalltalk on the ESP32-S3: a prompt on the USB port. */
#include "table.h"
#include "console.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>

#define VM_STACK (32 * 1024) /* the compiler and printer are recursive */
#define BOOT_BUTTON 0

static void *alloc(size_t bytes, bool fast)
{
    void *p = NULL;
    if (fast) p = heap_caps_calloc(1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(1, bytes, MALLOC_CAP_8BIT);
    return p;
}

/* What is in a partition, or NULL if it is empty. */
static const void *find(esp_partition_subtype_t type, const char *name, size_t *size)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, type, name);
    const void *p;
    esp_partition_mmap_handle_t handle;
    if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &p, &handle) != ESP_OK) return NULL;
    *size = part->size;
    return *(const uint32_t *)p == 0xFFFFFFFF ? NULL : p;
}

/* Why the application should not be started, or NULL. */
static const char *safe_boot_reason(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "the last run crashed";
    default: break;
    }
    size_t n;
    board_text(&n);
    if (n) return NULL; /* the table says which button */
    gpio_config_t cfg = {.pin_bit_mask = BIT64(BOOT_BUTTON), .mode = GPIO_MODE_INPUT, .pull_up_en = 1};
    gpio_config(&cfg);
    vTaskDelay(pdMS_TO_TICKS(10));
    return gpio_get_level(BOOT_BUTTON) == 0 ? "the BOOT button is held down" : NULL;
}

static void run(void *arg)
{
    /* Half of the PSRAM; the rest is for display buffers and the like. */
    size_t psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    VMConfig cfg = {
        .heap_bytes = psram ? psram / 2 : 96 * 1024,
        .young_bytes = 32 * 1024,
        .ot_entries = psram ? 32768 : 4096,
        .write = port_write, .alloc = alloc, .dealloc = heap_caps_free,
        .serve = port_serve,
    };
    char chip[40];
    snprintf(chip, sizeof chip, "ESP32-S3 with %u MB PSRAM", (unsigned)(psram + (1 << 19)) >> 20);
    size_t size = 0;
    const void *table = find(0x41, "board", &size);
    if (table) board_use(table, size);
    const void *bundle = find(0x40, "bundle", &size);
    port_run(vm_new(&cfg), chip, bundle, size, safe_boot_reason);
}

void app_main(void)
{
    port_packets.cap = 36 * 1024;
    port_packets.buf = alloc(port_packets.cap, false);
    if (!port_packets.buf) port_packets.cap = 0;
    console_init();
    if (xTaskCreatePinnedToCore(run, "smalltalk", VM_STACK, NULL, 5, NULL, 1) != pdPASS) console_put("no memory for the Smalltalk task\r\n", 34);
}
