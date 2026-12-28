/* PWM, analog inputs, SPI, serial ports, and the lines for i2c.c. The GPIO
 * matrix lets all of them, except for analog inputs, use any pin. */
#include "pins.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "hal/spi_ll.h"
#include "driver/uart.h"
#include "driver/uart_select.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"

#include <string.h>

/* ---- Lines that are only pulled down ------------------------------------- */

void hal_pace(uint32_t ns)
{
    static uint32_t paced;
    uint32_t cycles = esp_rom_get_cpu_ticks_per_us() * ns / 1000;
    while (esp_cpu_get_cycle_count() - paced < cycles) {}
    paced = esp_cpu_get_cycle_count();
}
bool hal_line_open(uint32_t pin)
{
    if (!hal_pin_mode(pin, HAL_INPUT_PULLUP)) return false;
    gpio_set_level(pin, 1);
    return gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD) == ESP_OK;
}
void hal_line(uint32_t pin, bool high) { gpio_set_level(pin, high); }
bool hal_line_read(uint32_t pin) { return gpio_get_level(pin); }

/* ---- PWM ------------------------------------------------------------------ */

#define APB 80000000u
static struct { uint32_t hz, bits; } timers[LEDC_TIMER_MAX];
static struct { bool on; uint32_t pin, timer; } channels[LEDC_CHANNEL_MAX];

static void pwm_release(uint32_t pin)
{
    for (int i = 0; i < LEDC_CHANNEL_MAX; i++) {
        if (!channels[i].on || channels[i].pin != pin) continue;
        ledc_stop(LEDC_LOW_SPEED_MODE, i, 0);
        channels[i].on = false;
    }
}

const char *hal_pwm(uint32_t pin, uint32_t hz, uint32_t high_ns)
{
    if (!pin_usable(pin) || !GPIO_IS_VALID_OUTPUT_GPIO(pin)) return "this pin cannot do PWM";
    if (!hz) {
        hal_pin_mode(pin, HAL_OUTPUT);
        hal_pin_write(pin, false);
        return NULL;
    }
    if (hz < 5 || hz > 10000000) return "PWM frequency must be 5 to 10000000 on this chip";
    int ch = -1, t = -1;
    for (int i = 0; i < LEDC_CHANNEL_MAX; i++)
        if (channels[i].on && channels[i].pin == pin) ch = i;
    if (ch < 0 || timers[channels[ch].timer].hz != hz) {
        if (ch >= 0) channels[ch].on = false;
        for (int i = 0; i < LEDC_CHANNEL_MAX && ch < 0; i++)
            if (!channels[i].on) ch = i;
        if (ch < 0) return "no more than 8 pins can do PWM";
        bool used[LEDC_TIMER_MAX] = {0};
        for (int i = 0; i < LEDC_CHANNEL_MAX; i++)
            if (channels[i].on) used[channels[i].timer] = true;
        for (int i = 0; i < LEDC_TIMER_MAX; i++)
            if (used[i] && timers[i].hz == hz) t = i;
        for (int i = 0; i < LEDC_TIMER_MAX && t < 0; i++) {
            if (used[i]) continue;
            t = i;
            uint32_t bits = ledc_find_suitable_duty_resolution(APB, hz);
            ledc_timer_config_t cfg = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = bits, .timer_num = t, .freq_hz = hz, .clk_cfg = LEDC_USE_APB_CLK};
            if (!bits || ledc_timer_config(&cfg) != ESP_OK) return "this chip cannot do this PWM frequency";
            timers[t].hz = hz;
            timers[t].bits = bits;
        }
        if (t < 0) return "no more than 4 different PWM frequencies are possible";
        hal_pin_mode(pin, HAL_OUTPUT);
        ledc_channel_config_t cfg = {.gpio_num = pin, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = ch, .timer_sel = t};
        if (ledc_channel_config(&cfg) != ESP_OK) return "this pin cannot do PWM";
        gpio_input_enable(pin); /* it stays readable */
        channels[ch].on = true;
        channels[ch].pin = pin;
        channels[ch].timer = t;
    }
    t = channels[ch].timer;
    uint64_t full = 1u << timers[t].bits, duty = (((uint64_t)high_ns * hz << timers[t].bits) + 500000000) / 1000000000;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, ch, duty > full ? full : duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, ch);
    return NULL;
}

/* ---- Analog --------------------------------------------------------------- */

/* The chip could, but nobody has written it yet. */
const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us) { (void)pin; (void)min_us; (void)max_us; return "pulses cannot be measured on the ESP32-S3 yet"; }
bool hal_pulse(uint32_t pin, HalPulse *pulse) { (void)pin; (void)pulse; return false; }
const char *hal_encoder(uint32_t a, uint32_t b) { (void)a; (void)b; return "encoders cannot be read on the ESP32-S3 yet"; }
bool hal_encoder_read(uint32_t a, int32_t *count) { (void)a; (void)count; return false; }
bool hal_encoder_set(uint32_t a, int32_t count) { (void)a; (void)count; return false; }

const char *hal_analog(uint32_t pin, bool millivolts, int32_t *value)
{
    static adc_oneshot_unit_handle_t units[2];
    static adc_cali_handle_t calibrations[2][10];
    static int8_t ready[2][10];
    adc_unit_t unit;
    adc_channel_t channel;
    int raw, mv;
    if (!pin_usable(pin) || adc_oneshot_io_to_channel(pin, &unit, &channel) != ESP_OK) return "this is not an analog pin";
    adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = unit};
    if (!units[unit] && adc_oneshot_new_unit(&unit_cfg, &units[unit]) != ESP_OK) return "the analog inputs do not work";
    pin_release(pin);
    adc_oneshot_chan_cfg_t cfg = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    if (adc_oneshot_config_channel(units[unit], channel, &cfg) != ESP_OK || adc_oneshot_read(units[unit], channel, &raw) != ESP_OK) return "the analog inputs do not work";
    *value = raw;
    if (!millivolts) return NULL;
    if (!ready[unit][channel]) {
        adc_cali_curve_fitting_config_t c = {.unit_id = unit, .chan = channel, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
        ready[unit][channel] = adc_cali_create_scheme_curve_fitting(&c, &calibrations[unit][channel]) == ESP_OK ? 1 : -1;
    }
    if (ready[unit][channel] < 0 || adc_cali_raw_to_voltage(calibrations[unit][channel], raw, &mv) != ESP_OK) return "this chip has not been calibrated for millivolts";
    *value = mv;
    return NULL;
}

/* ---- SPI ------------------------------------------------------------------ */

#define CHUNK 4092
static struct { bool on; HalSpi s; spi_device_handle_t device; uint32_t used; } buses[2]; /* SPI2 and SPI3 */

static void spi_close(int i)
{
    if (!buses[i].on) return;
    spi_device_release_bus(buses[i].device);
    spi_bus_remove_device(buses[i].device);
    spi_bus_free(SPI2_HOST + i);
    buses[i].on = false;
}
static bool spi_uses(const HalSpi *s, uint32_t pin) { return s->sck == pin || s->mosi == pin || s->miso == pin; }

const char *hal_spi(const HalSpi *s, const uint8_t *out, uint8_t *in, size_t n)
{
    static uint32_t uses;
    int i = 0;
    while (i < 2 && !(buses[i].on && memcmp(&buses[i].s, s, sizeof *s) == 0)) i++;
    if (i == 2) {
        if (!pin_usable(s->sck) || (s->mosi != HAL_NO_PIN && !pin_usable(s->mosi)) || (s->miso != HAL_NO_PIN && !pin_usable(s->miso))) return "these pins cannot do SPI together";
        pin_release(s->sck);
        if (s->mosi != HAL_NO_PIN) pin_release(s->mosi);
        if (s->miso != HAL_NO_PIN) pin_release(s->miso);
        i = !buses[0].on ? 0 : !buses[1].on ? 1 : buses[0].used < buses[1].used ? 0 : 1;
        spi_close(i);
        spi_bus_config_t bus = {
            .sclk_io_num = s->sck, .mosi_io_num = s->mosi == HAL_NO_PIN ? -1 : (int)s->mosi, .miso_io_num = s->miso == HAL_NO_PIN ? -1 : (int)s->miso,
            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = CHUNK,
        };
        spi_device_interface_config_t cfg = {.mode = s->mode, .clock_speed_hz = s->hz, .spics_io_num = -1, .queue_size = 1, .flags = SPI_DEVICE_NO_DUMMY};
        if (spi_bus_initialize(SPI2_HOST + i, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return "these pins cannot do SPI together";
        if (spi_bus_add_device(SPI2_HOST + i, &cfg, &buses[i].device) != ESP_OK) {
            spi_bus_free(SPI2_HOST + i);
            return "this chip cannot do this SPI frequency";
        }
        /* The clock goes to its idle level now, not at the first byte. */
        spi_device_acquire_bus(buses[i].device, portMAX_DELAY);
        spi_ll_apply_config(SPI_LL_GET_HW(SPI2_HOST + i));
        buses[i].on = true;
        buses[i].s = *s;
    }
    buses[i].used = ++uses;
    while (n) {
        size_t k = n < CHUNK ? n : CHUNK;
        spi_transaction_t t = {.length = k * 8, .tx_buffer = out, .rx_buffer = in};
        static const uint8_t zeros[256];
        if (!out) { /* or the line would carry anything */
            if (k > sizeof zeros) t.length = (k = sizeof zeros) * 8;
            t.tx_buffer = zeros;
        }
        if (s->mosi == HAL_NO_PIN) t.tx_buffer = NULL;
        if (s->miso == HAL_NO_PIN) t.rx_buffer = NULL;
        if (!t.tx_buffer && !t.rx_buffer) t.tx_buffer = zeros;
        if (spi_device_polling_transmit(buses[i].device, &t) != ESP_OK) return "the SPI transfer failed";
        if (out) out += k;
        if (in) in += k;
        n -= k;
    }
    return NULL;
}

/* ---- Serial ports --------------------------------------------------------- */

#define NUARTS 3
static struct { bool on; uint32_t tx, rx; void (*received)(void *, uint32_t); void *ctx; } ports[NUARTS];

static void notify(uart_port_t port, uart_select_notif_t what, BaseType_t *woken)
{
    if (what == UART_SELECT_READ_NOTIF && ports[port].received) ports[port].received(ports[port].ctx, port);
}

void hal_uart_close(uint32_t port)
{
    if (port >= NUARTS || !ports[port].on) return;
    uart_driver_delete(port);
    ports[port].on = false;
}

const char *hal_uart_open(const HalUart *u, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port)
{
    uint32_t tx = u->tx, rx = u->rx, baud = u->baud;
    if (rx == HAL_NO_PIN || u->direction != HAL_NO_PIN) return "this chip cannot do this yet: one wire, or a direction pin";
    if (!pin_usable(tx) || !pin_usable(rx)) return "these pins cannot be a serial port";
    int p = -1;
    for (int i = 0; i < NUARTS; i++)
        if (ports[i].on && ports[i].tx == tx && ports[i].rx == rx) hal_uart_close(i);
    for (int i = NUARTS - 1; i >= 0 && p < 0; i--)
        if (!ports[i].on) p = i;
    if (p < 0) return "no more than 3 serial ports can be open";
    pin_release(tx);
    pin_release(rx);
    uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1, .source_clk = UART_SCLK_DEFAULT};
    if (uart_driver_install(p, 2048, 0, 0, NULL, 0) != ESP_OK) return "not enough memory for the serial port";
    if (uart_param_config(p, &cfg) != ESP_OK || uart_set_pin(p, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        uart_driver_delete(p);
        return "this chip cannot do this baud rate";
    }
    /* Pass on what arrives soon: after a few bytes, or a pause as long as two. */
    uart_set_rx_full_threshold(p, baud <= 230400 ? 8 : 64);
    uart_set_rx_timeout(p, 2);
    ports[p].tx = tx;
    ports[p].rx = rx;
    ports[p].received = received;
    ports[p].ctx = ctx;
    ports[p].on = true;
    uart_set_select_notif_callback(p, notify);
    uart_flush_input(p);
    *port = p;
    return NULL;
}

size_t hal_uart_write(uint32_t port, const uint8_t *bytes, size_t n)
{
    if (port >= NUARTS || !ports[port].on) return 0;
    int sent = uart_tx_chars(port, (const char *)bytes, n);
    return sent > 0 ? sent : 0;
}
size_t hal_uart_available(uint32_t port)
{
    size_t n = 0;
    if (port < NUARTS && ports[port].on) uart_get_buffered_data_len(port, &n);
    return n;
}
size_t hal_uart_read(uint32_t port, uint8_t *bytes, size_t n)
{
    size_t have = hal_uart_available(port);
    if (n > have) n = have;
    int got = n ? uart_read_bytes(port, bytes, n, 0) : 0;
    return got > 0 ? got : 0;
}

/* ---- */

void pin_release(uint32_t pin)
{
    pwm_release(pin);
    for (int i = 0; i < 2; i++)
        if (buses[i].on && spi_uses(&buses[i].s, pin)) spi_close(i);
}

/* I2C: src/i2c.c does it. */
HalI2cStart hal_i2c_start(const HalI2c *i2c, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus)
{
    (void)i2c; (void)out; (void)nout; (void)nin; (void)done; (void)ctx; (void)bus;
    return HAL_I2C_NOT;
}
bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error)
{
    (void)bus; (void)in; (void)nin;
    *error = "there is no such bus";
    return true;
}
bool hal_i2c_busy(uint32_t pin) { (void)pin; return false; }
