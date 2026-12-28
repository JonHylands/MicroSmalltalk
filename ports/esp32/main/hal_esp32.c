#include "pins.h"

#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_private/esp_gpio_reserve.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_sig_map.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static uint64_t outputs; /* pins in output mode */

bool pin_usable(uint32_t pin)
{
    /* Drivers reserve pins as well; only what was so before them counts. */
    static uint64_t reserved;
    static bool known;
    for (uint32_t i = 0; i < GPIO_NUM_MAX && !known; i++)
        if (esp_gpio_is_reserved(BIT64(i))) reserved |= BIT64(i);
    known = true;
    if (pin >= GPIO_NUM_MAX || !GPIO_IS_VALID_GPIO(pin)) return false;
    if (pin == 19 || pin == 20) return false; /* USB, our own console */
    return !(reserved & BIT64(pin)); /* flash and PSRAM */
}

bool hal_pin_named(const char *name, size_t n, uint32_t *pin) { return false; } /* they have numbers */

/* For NeoPixels. The pin may be used for something else afterwards. */
static rmt_channel_handle_t channel;
static uint32_t channel_pin;
static void close_channel(void)
{
    if (!channel) return;
    rmt_disable(channel);
    rmt_del_channel(channel);
    channel = NULL;
}

bool hal_pin_mode(uint32_t pin, HalPinMode mode)
{
    if (!pin_usable(pin)) return false;
    pin_release(pin);
    if (channel_pin == pin) close_channel();
    gpio_config_t cfg = {
        .pin_bit_mask = BIT64(pin),
        /* Outputs stay readable, so a pin can be toggled. */
        .mode = mode == HAL_OUTPUT ? GPIO_MODE_INPUT_OUTPUT : GPIO_MODE_INPUT,
        .pull_up_en = mode == HAL_INPUT_PULLUP,
        .pull_down_en = mode == HAL_INPUT_PULLDOWN,
    };
    if (gpio_config(&cfg) != ESP_OK) return false;
    esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false); /* not what a driver sent there */
    if (mode == HAL_OUTPUT) outputs |= BIT64(pin);
    else outputs &= ~BIT64(pin);
    return true;
}

bool hal_pin_write(uint32_t pin, bool high)
{
    return pin < 64 && (outputs & BIT64(pin)) && gpio_set_level(pin, high) == ESP_OK;
}

bool hal_pin_read(uint32_t pin, bool *high)
{
    if (!pin_usable(pin)) return false;
    *high = gpio_get_level(pin);
    return true;
}

bool hal_neopixels(uint32_t pin, const uint8_t *bytes, size_t n)
{
    static rmt_encoder_handle_t encoder;
    if (!pin_usable(pin)) return false;
    if (!(channel && channel_pin == pin)) pin_release(pin);
    if (channel_pin != pin) close_channel();
    if (!encoder) {
        /* In tenths of a microsecond */
        rmt_bytes_encoder_config_t cfg = {
            .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
            .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
            .flags.msb_first = 1,
        };
        if (rmt_new_bytes_encoder(&cfg, &encoder) != ESP_OK) return false;
    }
    if (!channel) {
        rmt_tx_channel_config_t cfg = {
            .gpio_num = pin, .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10 * 1000 * 1000,
            .mem_block_symbols = 64, .trans_queue_depth = 1,
        };
        if (rmt_new_tx_channel(&cfg, &channel) != ESP_OK) return false;
        rmt_enable(channel);
        channel_pin = pin;
    }
    rmt_transmit_config_t cfg = {0};
    if (n && (rmt_transmit(channel, encoder, bytes, n, &cfg) != ESP_OK || rmt_tx_wait_all_done(channel, 1000) != ESP_OK)) return false;
    esp_rom_delay_us(300); /* the pause that makes them take the colors */
    return true;
}

uint64_t hal_microseconds(void) { return esp_timer_get_time(); }

void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx)
{
    static esp_timer_handle_t timer;
    if (timer) esp_timer_stop(timer);
    if (!microseconds) return;
    if (!timer) {
        esp_timer_create_args_t args = {.callback = ring, .arg = ctx, .name = "smalltalk"}; /* always the same */
        ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    }
    int64_t left = (int64_t)microseconds - esp_timer_get_time();
    ESP_ERROR_CHECK(esp_timer_start_once(timer, left > 0 ? left : 0));
}

static StaticSemaphore_t wakes_buffer;
static SemaphoreHandle_t wakes;
__attribute__((constructor)) static void init_wakes(void) { wakes = xSemaphoreCreateBinaryStatic(&wakes_buffer); }
void hal_wake(void)
{
    if (!xPortInIsrContext()) { xSemaphoreGive(wakes); return; }
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(wakes, &woken);
    portYIELD_FROM_ISR(woken);
}
void hal_idle(void) { xSemaphoreTake(wakes, portMAX_DELAY); }

/* ---- Not on this chip yet ------------------------------------------------ */

const char *hal_watchdog(uint32_t milliseconds) { return milliseconds ? "this board has no watchdog yet" : NULL; }
void hal_watchdog_feed(void) {}
void hal_watchdog_pause(bool paused) { (void)paused; }
bool hal_crash(uint32_t index, char *text, size_t size) { (void)index; (void)text; (void)size; return false; }
const uint8_t *hal_saved(int area, size_t *size) { (void)area; *size = 0; return NULL; }
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes) { (void)area; (void)offset; (void)words; (void)bytes; return false; }
bool hal_saved_erase(int area) { (void)area; return false; }
