/* Micro Smalltalk on the ESP32-S3: a prompt on the USB port. */
#include "console.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

#define VM_STACK (32 * 1024) /* the compiler and printer are recursive */
#define BOOT_BUTTON 0

extern const uint32_t mst_base_image[];
extern const size_t mst_base_image_size;

static void say(const char *s) { console_write(NULL, s, strlen(s)); }

static void *alloc(size_t bytes, bool fast)
{
    void *p = NULL;
    if (fast) p = heap_caps_calloc(1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(1, bytes, MALLOC_CAP_8BIT);
    return p;
}

/* The application, or NULL if the partition is empty. */
static const void *find_bundle(size_t *size)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "bundle");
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
    gpio_config_t cfg = {.pin_bit_mask = BIT64(BOOT_BUTTON), .mode = GPIO_MODE_INPUT, .pull_up_en = 1};
    gpio_config(&cfg);
    vTaskDelay(pdMS_TO_TICKS(10));
    return gpio_get_level(BOOT_BUTTON) == 0 ? "the BOOT button is held down" : NULL;
}

static Link packets; /* from mstlink */
static void serve_running(void *ctx, VM *vm) { link_serve(vm, &packets, true, console_write_raw, NULL); }
static void serve_idle(VM *vm) { link_serve(vm, &packets, false, console_write_raw, NULL); }

static void header(const VM *vm)
{
    char text[240];
    snprintf(text, sizeof text,
             "\nMicroSmalltalk v" MST_VERSION " on " __DATE__ "; ESP32-S3 with %u MB PSRAM\n"
             "Heap: %u of %u KB used, %u of %u objects. Ctrl-C interrupts, Ctrl-B shows this again.\n",
             (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) + (1 << 19)) >> 20,
             (unsigned)(vm->heap_used / 1024), (unsigned)(vm->heap_size / 1024), (unsigned)vm->ot_live, (unsigned)vm->ot_size);
    say(text);
}

static void run(void *arg)
{
    /* Half of the PSRAM; the rest is for display buffers and the like. */
    size_t psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    VMConfig cfg = {
        .heap_bytes = psram ? psram / 2 : 96 * 1024,
        .ot_entries = psram ? 32768 : 4096,
        .write = console_write, .alloc = alloc, .dealloc = heap_caps_free,
        .serve = serve_running,
    };
    VM *vm = vm_new(&cfg);
    if (!vm || !vm_load(vm, mst_base_image, mst_base_image_size)) {
        for (;;) {
            say("Micro Smalltalk cannot start: ");
            say(vm ? vm->error : "not enough memory");
            say("\n");
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
    }
    console_idle(vm, serve_idle);
    console_attach(vm);

    size_t size;
    const void *bundle = find_bundle(&size);
    if (bundle && !vm_load(vm, bundle, size)) {
        say("No application: ");
        say(vm->error);
        say("\n");
    } else if (bundle) {
        const char *reason = safe_boot_reason();
        if (reason) {
            say("Application not started, because ");
            say(reason);
            say(".\n");
        } else {
            vm_start(vm);
        }
    }
    console_attach(NULL);
    vm->interrupt = false;

    static char line[1024];
    Prompt prompt = {0};
    console_discard_input();
    header(vm);
    for (;;) {
        say(prompt_string(&prompt));
        int n = console_read_line(line, sizeof line);
        if (n < 0) prompt_cancel(&prompt);
        if (n == KEY_CTRL_B) header(vm);
        if (n > 0) {
            console_attach(vm);
            prompt_line(vm, &prompt, line, n);
            console_attach(NULL);
            vm->interrupt = false; /* too late to matter */
        }
    }
}

void app_main(void)
{
    packets.cap = 36 * 1024;
    packets.buf = alloc(packets.cap, false);
    if (!packets.buf) packets.cap = 0;
    console_init(&packets);
    if (xTaskCreatePinnedToCore(run, "smalltalk", VM_STACK, NULL, 5, NULL, 1) != pdPASS) say("no memory for the Smalltalk task\n");
}
