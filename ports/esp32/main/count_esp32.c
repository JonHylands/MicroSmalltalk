/* Pulses and encoders, measured by the hardware. */
#include "pins.h"

#include "driver/gpio.h"
#include "driver/mcpwm_cap.h"
#include "driver/pulse_cnt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include <string.h>

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

/* ---- Pulses ----------------------------------------------------------------
 * The hardware takes the time of each edge, so it does not matter if the
 * interrupt comes late, as long as that is before the next edge. */

#define PER_GROUP 3
#define NCAPTURES (2 * PER_GROUP)
static mcpwm_cap_timer_handle_t clocks[2];
static uint32_t per_us; /* counts */
static struct {
    mcpwm_cap_channel_handle_t channel; /* NULL: free */
    uint32_t pin, min, max;
    bool high; /* it has seen the start of a pulse */
    uint32_t edge, last_edge; /* the start of this one, and of the last good one, as counted, */
    int64_t start, last;      /* and in microseconds */
    HalPulse pulse;
} captures[NCAPTURES];

static bool captured(mcpwm_cap_channel_handle_t channel, const mcpwm_capture_event_data_t *event, void *ctx)
{
    uint32_t i = (uint32_t)ctx, edge = event->cap_value;
    int64_t now = esp_timer_get_time();
    (void)channel;
    portENTER_CRITICAL_ISR(&lock);
    if (event->cap_edge == MCPWM_CAP_EDGE_POS) {
        captures[i].high = true;
        captures[i].edge = edge;
        captures[i].start = now;
    } else if (captures[i].high) {
        captures[i].high = false;
        int64_t about = now - captures[i].start; /* the counter starts again after 53 s */
        uint32_t width = about < 40000000 ? (edge - captures[i].edge + per_us / 2) / per_us : UINT32_MAX;
        if (width >= captures[i].min && width <= captures[i].max) {
            HalPulse *p = &captures[i].pulse;
            int64_t period = captures[i].start - captures[i].last;
            p->period = !p->width ? 0 : period < 40000000 ? (captures[i].edge - captures[i].last_edge + per_us / 2) / per_us : (uint32_t)period;
            p->width = width;
            p->end = now;
            captures[i].last = captures[i].start;
            captures[i].last_edge = captures[i].edge;
        }
    }
    portEXIT_CRITICAL_ISR(&lock);
    return false;
}

static bool open_clock(int group)
{
    if (clocks[group]) return true;
    mcpwm_capture_timer_config_t cfg = {.group_id = group, .clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT};
    uint32_t hz;
    if (mcpwm_new_capture_timer(&cfg, &clocks[group]) != ESP_OK) { clocks[group] = NULL; return false; }
    mcpwm_capture_timer_get_resolution(clocks[group], &hz);
    per_us = hz / 1000000;
    return mcpwm_capture_timer_enable(clocks[group]) == ESP_OK && mcpwm_capture_timer_start(clocks[group]) == ESP_OK;
}

static void pulses_release(uint32_t pin)
{
    for (int i = 0; i < NCAPTURES; i++) {
        if (!captures[i].channel || captures[i].pin != pin) continue;
        mcpwm_capture_channel_disable(captures[i].channel);
        mcpwm_del_capture_channel(captures[i].channel);
        captures[i].channel = NULL;
    }
}

const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us)
{
    if (!hal_pin_mode(pin, HAL_INPUT_PULLDOWN)) return "this pin cannot measure pulses"; /* nothing connected: no pulses */
    int i = 0;
    while (i < NCAPTURES && captures[i].channel) i++;
    if (i == NCAPTURES) return "no more than 6 pins can measure pulses";
    if (!open_clock(i / PER_GROUP)) return "the timer for pulses does not start";
    memset(&captures[i], 0, sizeof captures[i]);
    captures[i].pin = pin;
    captures[i].min = min_us;
    captures[i].max = max_us;
    mcpwm_capture_channel_config_t cfg = {.gpio_num = (int)pin, .prescale = 1, .flags = {.pos_edge = 1, .neg_edge = 1, .pull_down = 1}};
    mcpwm_capture_event_callbacks_t calls = {.on_cap = captured};
    mcpwm_cap_channel_handle_t channel;
    if (mcpwm_new_capture_channel(clocks[i / PER_GROUP], &cfg, &channel) != ESP_OK) return "this pin cannot measure pulses";
    if (mcpwm_capture_channel_register_event_callbacks(channel, &calls, (void *)i) != ESP_OK || mcpwm_capture_channel_enable(channel) != ESP_OK) {
        mcpwm_del_capture_channel(channel);
        return "this pin cannot measure pulses";
    }
    captures[i].channel = channel;
    return NULL;
}

bool hal_pulse(uint32_t pin, HalPulse *pulse)
{
    for (int i = 0; i < NCAPTURES; i++) {
        if (!captures[i].channel || captures[i].pin != pin) continue;
        portENTER_CRITICAL(&lock);
        *pulse = captures[i].pulse;
        portEXIT_CRITICAL(&lock);
        return true;
    }
    return false;
}

/* ---- Encoders ---------------------------------------------------------------
 * The counters have 16 bits and go back to 0 at LIMIT, in either direction. So the
 * count is kept here, and brought up to date long before it could have moved
 * by half of that. */

#define LIMIT 32000
#define NENCODERS SOC_PCNT_UNITS_PER_GROUP
static struct {
    pcnt_unit_handle_t unit; /* NULL: free */
    pcnt_channel_handle_t channels[2];
    uint32_t a, b;
    int seen;
    int32_t count;
} encoders[NENCODERS];

static void count_edges(int i) /* inside the lock */
{
    int now = 0;
    pcnt_unit_get_count(encoders[i].unit, &now);
    int moved = (now - encoders[i].seen) % LIMIT;
    if (moved > LIMIT / 2) moved -= LIMIT;
    if (moved < -LIMIT / 2) moved += LIMIT;
    encoders[i].seen = now;
    encoders[i].count = (int32_t)((uint32_t)encoders[i].count + (uint32_t)moved);
}
static void count_all(void *ctx)
{
    (void)ctx;
    for (int i = 0; i < NENCODERS; i++) {
        portENTER_CRITICAL(&lock);
        if (encoders[i].unit) count_edges(i);
        portEXIT_CRITICAL(&lock);
    }
}

static void encoders_release(uint32_t pin)
{
    for (int i = 0; i < NENCODERS; i++) {
        pcnt_unit_handle_t unit = encoders[i].unit;
        if (!unit || (encoders[i].a != pin && encoders[i].b != pin)) continue;
        portENTER_CRITICAL(&lock);
        encoders[i].unit = NULL;
        portEXIT_CRITICAL(&lock);
        pcnt_unit_stop(unit);
        pcnt_unit_disable(unit);
        pcnt_del_channel(encoders[i].channels[0]);
        pcnt_del_channel(encoders[i].channels[1]);
        pcnt_del_unit(unit);
    }
}

const char *hal_encoder(uint32_t a, uint32_t b)
{
    static esp_timer_handle_t timer;
    if (a == b || !hal_pin_mode(a, HAL_INPUT_PULLUP) || !hal_pin_mode(b, HAL_INPUT_PULLUP)) return "these pins cannot read an encoder";
    int i = 0;
    while (i < NENCODERS && encoders[i].unit) i++;
    if (i == NENCODERS) return "no more than 4 encoders can be read";
    if (!timer) {
        esp_timer_create_args_t args = {.callback = count_all, .name = "encoders", .skip_unhandled_events = true};
        if (esp_timer_create(&args, &timer) != ESP_OK || esp_timer_start_periodic(timer, 5000) != ESP_OK) return "there is no timer for the encoder";
    }
    pcnt_unit_config_t cfg = {.low_limit = -LIMIT, .high_limit = LIMIT};
    pcnt_unit_handle_t unit;
    if (pcnt_new_unit(&cfg, &unit) != ESP_OK) return "no more than 4 encoders can be read";
    pcnt_glitch_filter_config_t filter = {.max_glitch_ns = 200};
    pcnt_unit_set_glitch_filter(unit, &filter);
    pcnt_chan_config_t first = {.edge_gpio_num = (int)a, .level_gpio_num = (int)b}, second = {.edge_gpio_num = (int)b, .level_gpio_num = (int)a};
    if (pcnt_new_channel(unit, &first, &encoders[i].channels[0]) != ESP_OK || pcnt_new_channel(unit, &second, &encoders[i].channels[1]) != ESP_OK) return "these pins cannot read an encoder";
    /* a rising while b is low is forward, as on the other chips */
    pcnt_channel_set_edge_action(encoders[i].channels[0], PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    pcnt_channel_set_level_action(encoders[i].channels[0], PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_channel_set_edge_action(encoders[i].channels[1], PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    pcnt_channel_set_level_action(encoders[i].channels[1], PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    if (pcnt_unit_enable(unit) != ESP_OK || pcnt_unit_clear_count(unit) != ESP_OK || pcnt_unit_start(unit) != ESP_OK) return "the encoder does not start";
    encoders[i].a = a;
    encoders[i].b = b;
    encoders[i].seen = 0;
    encoders[i].count = 0;
    portENTER_CRITICAL(&lock);
    encoders[i].unit = unit;
    portEXIT_CRITICAL(&lock);
    return NULL;
}

static int encoder_on(uint32_t a)
{
    for (int i = 0; i < NENCODERS; i++) if (encoders[i].unit && encoders[i].a == a) return i;
    return -1;
}
bool hal_encoder_read(uint32_t a, int32_t *count)
{
    int i = encoder_on(a);
    if (i < 0) return false;
    portENTER_CRITICAL(&lock);
    count_edges(i);
    *count = encoders[i].count;
    portEXIT_CRITICAL(&lock);
    return true;
}
bool hal_encoder_set(uint32_t a, int32_t count)
{
    int i = encoder_on(a);
    if (i < 0) return false;
    portENTER_CRITICAL(&lock);
    count_edges(i);
    encoders[i].count = count;
    portEXIT_CRITICAL(&lock);
    return true;
}

void count_release(uint32_t pin)
{
    pulses_release(pin);
    encoders_release(pin);
}
