#include "pins.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "console.h"
#include <stdio.h>
#include "driver/rmt_tx.h"
#include "esp_private/esp_gpio_reserve.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_sig_map.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#ifdef MST_TEST_HOOKS
#include "soc/gpio_reg.h"
#include "soc/io_mux_reg.h"
#include "soc/gpio_periph.h"
#include <string.h>
#endif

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

#ifndef MST_TEST_HOOKS
bool hal_pin_named(const char *name, size_t n, uint32_t *pin) { return false; } /* they have numbers */
#else
/* For tests without wires. #copy0506 makes pin 6 carry what a device sends to pin 5, and
 * #also0006 makes pin 6 an output as well, while an input device goes on using it.
 * #crash000 and #crash001 do what they say. #fast0000 says how much
 * internal memory is free. */
bool hal_pin_named(const char *name, size_t n, uint32_t *pin)
{
    if (n == 8 && !memcmp(name, "crash000", 8)) { static int *volatile nowhere; *nowhere = 0; }
    if (n == 8 && !memcmp(name, "fast0000", 8)) {
        uint32_t kind = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        char line[80];
        int m = snprintf(line, sizeof line, "fast memory: %u KB free, %u in one piece, %u at least so far\r\n", (unsigned)heap_caps_get_free_size(kind) / 1024,
                         (unsigned)heap_caps_get_largest_free_block(kind) / 1024, (unsigned)heap_caps_get_minimum_free_size(kind) / 1024);
        console_put(line, (size_t)m);
        return false;
    }
    if (n == 8 && !memcmp(name, "crash001", 8)) { portDISABLE_INTERRUPTS(); for (;;) {} }
    if (n != 8 || (memcmp(name, "copy", 4) && memcmp(name, "also", 4))) return false;
    uint32_t from = (name[4] - '0') * 10 + name[5] - '0', to = (name[6] - '0') * 10 + name[7] - '0';
    REG_SET_BIT(GPIO_PIN_MUX_REG[to], FUN_IE);
    PIN_FUNC_SELECT(GPIO_PIN_MUX_REG[to], PIN_FUNC_GPIO);
    uint32_t signal = name[0] == 'a' ? SIG_GPIO_OUT_IDX : REG_READ(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * from);
    if (name[0] == 'a') outputs |= BIT64(to);
    else if ((signal & 0x1FF) == SIG_GPIO_OUT_IDX) return false; /* not a device */
    REG_WRITE(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * to, signal);
    REG_WRITE(GPIO_ENABLE_W1TS_REG, 1u << to);
    *pin = to;
    return true;
}
#endif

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
    /* Not what a driver sent there. This makes the pin an output, so it comes first. */
    esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false);
    if (gpio_config(&cfg) != ESP_OK) return false;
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
