/* What is kept in flash, and what happens when the firmware crashes or the
 * watchdog is not fed.
 *
 * Flash cannot be written during a crash: the other core may be using it. So a
 * note goes into a small memory that a restart does not erase, and the next start
 * moves it to the log. */
#include "start.h"
#include "hal.h"

#include "driver/gptimer.h"
#include "esp_attr.h"
#include "esp_memory_utils.h"
#include "esp_partition.h"
#include "esp_private/panic_internal.h"
#include "esp_rom_sys.h"
#include "esp_system.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* ---- Settings and files --------------------------------------------------- */

static const esp_partition_t *saved, *crashes;
static const uint8_t *saved_at, *crashes_at;

static const esp_partition_t *map(esp_partition_subtype_t type, const uint8_t **at)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, type, NULL);
    const void *p;
    esp_partition_mmap_handle_t handle;
    if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &p, &handle) != ESP_OK) return NULL;
    *at = p;
    return part;
}

const uint8_t *hal_saved(int area, size_t *size)
{
    *size = saved ? saved->size / 2 : 0;
    return saved ? saved_at + (size_t)area * *size : NULL;
}
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes)
{
    size_t size;
    const uint8_t *to = hal_saved(area, &size);
    if (!to || offset % 4 || bytes % 4 || offset > size || bytes > size - offset) return false;
    if (esp_partition_write(saved, (size_t)area * size + offset, words, bytes) != ESP_OK) return false;
    return !memcmp(to + offset, words, bytes);
}
bool hal_saved_erase(int area)
{
    size_t size;
    if (!hal_saved(area, &size)) return false;
    return esp_partition_erase_range(saved, (size_t)area * size, size) == ESP_OK;
}

/* ---- The log of crashes ---------------------------------------------------- */

/* Each takes the next free place, and nothing is ever erased here: there is
 * room for hundreds. */
enum { LOG_CRASH = 1, LOG_WATCHDOG };
typedef struct {
    uint32_t kind; /* 0xFFFFFFFF: free */
    uint32_t pc, core;
    uint32_t seconds; /* since the start; for LOG_WATCHDOG, */
    uint32_t timeout; /* its time in ms */
    char reason[40];  /* the chip's words, perhaps cut off, */
    char where[40];   /* and the method */
} LogEntry;
#define LOG ((const LogEntry *)crashes_at)
#define LOG_ENTRIES (crashes ? crashes->size / sizeof(LogEntry) : 0)

#define NOTED 0xC4A5C4A5u
static RTC_NOINIT_ATTR struct { uint32_t noted; LogEntry entry; } note;

static const VM *watched;
void crash_watch(const VM *vm) { watched = vm; }

static bool readable(const void *p, size_t n)
{
    const uint8_t *end = (const uint8_t *)p + n - 1;
    if (end < (const uint8_t *)p) return false;
    return (esp_ptr_in_dram(p) && esp_ptr_in_dram(end)) || (esp_ptr_in_drom(p) && esp_ptr_in_drom(end)) ||
           (esp_ptr_external_ram(p) && esp_ptr_external_ram(end));
}

/* The method comes last, in case looking for it goes wrong. */
static void take_note(uint32_t kind, uint32_t pc, uint32_t core, const char *reason, uint32_t timeout)
{
    memset(&note, 0, sizeof note);
    note.entry.kind = kind;
    note.entry.pc = pc;
    note.entry.core = core;
    note.entry.seconds = (uint32_t)(hal_microseconds() / 1000000);
    note.entry.timeout = timeout;
    for (size_t i = 0; reason && reason[i] && i + 1 < sizeof note.entry.reason; i++) note.entry.reason[i] = reason[i];
    note.noted = NOTED;
    char where[sizeof note.entry.where] = "";
    vm_where(watched, where, sizeof where, readable);
    memcpy(note.entry.where, where, sizeof where);
}

/* The linker puts this in front of ESP-IDF's own. */
void __real_esp_panic_handler(panic_info_t *info);
void __wrap_esp_panic_handler(panic_info_t *info)
{
    static bool again; /* taking the note has crashed too */
    if (!again) {
        again = true;
        take_note(LOG_CRASH, (uint32_t)info->addr, (uint32_t)info->core, info->reason, 0);
    }
    __real_esp_panic_handler(info);
}

static char report[100];
const char *crash_report(void) { return report[0] ? report : NULL; }

void start_from_flash(void)
{
    saved = map(0x43, &saved_at);
    crashes = map(0x42, &crashes_at);
    esp_reset_reason_t why = esp_reset_reason();
    if (note.noted == NOTED && why != ESP_RST_POWERON) {
        size_t i = 0;
        while (i < LOG_ENTRIES && LOG[i].kind != 0xFFFFFFFF) i++;
        if (i < LOG_ENTRIES) esp_partition_write(crashes, i * sizeof(LogEntry), &note.entry, sizeof(LogEntry));
        note.entry.reason[sizeof note.entry.reason - 1] = 0;
        if (note.entry.kind == LOG_WATCHDOG) snprintf(report, sizeof report, "the watchdog restarted the board");
        else snprintf(report, sizeof report, "the last run crashed: %s", note.entry.reason);
    } else if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT || why == ESP_RST_CPU_LOCKUP) {
        snprintf(report, sizeof report, "the last run crashed");
    }
    note.noted = 0;
}

bool hal_crash(uint32_t index, char *text, size_t size)
{
    if (index >= LOG_ENTRIES || LOG[index].kind == 0xFFFFFFFF) return false;
    LogEntry e = LOG[index];
    char what[80], where[60] = "";
    e.reason[sizeof e.reason - 1] = e.where[sizeof e.where - 1] = 0;
    if (e.kind == LOG_WATCHDOG) snprintf(what, sizeof what, "the watchdog was not fed for %u ms", (unsigned)e.timeout);
    else snprintf(what, sizeof what, "the firmware crashed (%s, core %u)", e.reason, (unsigned)e.core);
    if (e.where[0]) snprintf(where, sizeof where, " in %s", e.where);
    if (e.pc) snprintf(text, size, "%s%s, at %08x, after %u s", what, where, (unsigned)e.pc, (unsigned)e.seconds);
    else snprintf(text, size, "%s%s, after %u s", what, where, (unsigned)e.seconds);
    return true;
}

/* ---- Watchdog -------------------------------------------------------------
 * A timer's interrupt, on the core of Smalltalk, looks whether the program has
 * fed it. So it can tell what was running. If not even interrupts run, the
 * watchdog of ESP-IDF for those makes it a crash. */

#define TICK 10 /* ms */
static volatile uint32_t watch_ms, watch_left; /* watch_ms 0: not watching */
static volatile bool watch_paused;

static bool tick(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *ctx)
{
    (void)timer; (void)event; (void)ctx;
    if (!watch_ms || watch_paused) return false;
    if (watch_left > TICK) { watch_left -= TICK; return false; }
    take_note(LOG_WATCHDOG, 0, 1, NULL, watch_ms);
    esp_rom_software_reset_system();
    return false;
}

const char *hal_watchdog(uint32_t milliseconds)
{
    static gptimer_handle_t timer;
    watch_ms = 0;
    watch_left = milliseconds + TICK; /* the first tick may come at once */
    watch_ms = milliseconds;
    if (!milliseconds || timer) return NULL;
    gptimer_config_t cfg = {.clk_src = GPTIMER_CLK_SRC_DEFAULT, .direction = GPTIMER_COUNT_UP, .resolution_hz = 1000000};
    gptimer_alarm_config_t alarm = {.alarm_count = TICK * 1000, .flags.auto_reload_on_alarm = true};
    gptimer_event_callbacks_t calls = {.on_alarm = tick};
    if (gptimer_new_timer(&cfg, &timer) != ESP_OK) {
        timer = NULL;
        watch_ms = 0;
        return "there is no timer for the watchdog";
    }
    gptimer_set_alarm_action(timer, &alarm);
    gptimer_register_event_callbacks(timer, &calls, NULL);
    gptimer_enable(timer);
    gptimer_start(timer);
    return NULL;
}
void hal_watchdog_feed(void) { watch_left = watch_ms + TICK; }
void hal_watchdog_pause(bool paused)
{
    if (watch_paused && !paused) hal_watchdog_feed();
    watch_paused = paused;
}
