/* PWM, analog inputs, SPI, I2C, serial ports, and the lines for i2c.c. The GPIO
 * matrix lets all of them, except for analog inputs, use any pin. */
#include "pins.h"

#include "i2c.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "driver/uart_select.h"
#include "esp_rom_gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/spi_ll.h"
#include "hal/uart_ll.h"
#include "soc/gpio_sig_map.h"
#include "soc/uart_periph.h"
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
static struct { uint32_t hz, bits, turn; } timers[LEDC_TIMER_MAX];
static struct { bool on; uint32_t pin, timer; } channels[LEDC_CHANNEL_MAX];

static bool set_timer(int t, uint32_t hz)
{
    uint32_t bits = ledc_find_suitable_duty_resolution(APB, hz);
    ledc_timer_config_t cfg = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = bits, .timer_num = t, .freq_hz = hz, .clk_cfg = LEDC_USE_APB_CLK};
    if (!bits || ledc_timer_config(&cfg) != ESP_OK) return false;
    timers[t].hz = hz;
    timers[t].bits = bits;
    return true;
}

/* A timer takes a new frequency only when its period ends, which can be 200 ms at
 * 5 Hz. So those that nobody needs any more go fast right away. */
static void speed_up_idle(void)
{
    bool used[LEDC_TIMER_MAX] = {0};
    for (int i = 0; i < LEDC_CHANNEL_MAX; i++) if (channels[i].on) used[channels[i].timer] = true;
    for (int i = 0; i < LEDC_TIMER_MAX; i++) if (!used[i] && timers[i].hz && timers[i].hz < 10000) set_timer(i, 10000);
}

static void pwm_release(uint32_t pin)
{
    for (int i = 0; i < LEDC_CHANNEL_MAX; i++) {
        if (!channels[i].on || channels[i].pin != pin) continue;
        ledc_stop(LEDC_LOW_SPEED_MODE, i, 0);
        channels[i].on = false;
    }
    speed_up_idle();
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
        hal_pin_mode(pin, HAL_OUTPUT); /* first: this ends the PWM that it had */
        for (int i = 0; i < LEDC_CHANNEL_MAX && ch < 0; i++)
            if (!channels[i].on) ch = i;
        if (ch < 0) return "no more than 8 pins can do PWM";
        bool used[LEDC_TIMER_MAX] = {0};
        for (int i = 0; i < LEDC_CHANNEL_MAX; i++)
            if (channels[i].on) used[channels[i].timer] = true;
        for (int i = 0; i < LEDC_TIMER_MAX; i++)
            if (used[i] && timers[i].hz == hz) t = i;
        if (t < 0) {
            static uint32_t turns; /* the one that was set longest ago is at the end of its old period */
            for (int i = 0; i < LEDC_TIMER_MAX; i++)
                if (!used[i] && (t < 0 || timers[i].turn < timers[t].turn)) t = i;
            if (t < 0) return "no more than 4 different PWM frequencies are possible";
            timers[t].turn = ++turns;
            if (!set_timer(t, hz)) return "this chip cannot do this PWM frequency";
        }
        ledc_channel_config_t cfg = {.gpio_num = pin, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = ch, .timer_sel = t};
        if (ledc_channel_config(&cfg) != ESP_OK) return "this pin cannot do PWM";
        gpio_input_enable(pin); /* it stays readable */
        channels[ch].on = true;
        channels[ch].pin = pin;
        channels[ch].timer = t;
        speed_up_idle(); /* the one it had before, perhaps */
    }
    t = channels[ch].timer;
    uint64_t full = 1u << timers[t].bits, duty = (((uint64_t)high_ns * hz << timers[t].bits) + 500000000) / 1000000000;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, ch, duty > full ? full : duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, ch);
    return NULL;
}

/* ---- Analog --------------------------------------------------------------- */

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
static bool spi_uses(const HalSpi *s, uint32_t pin) { return s->sck == pin || s->mosi == pin || s->miso == pin || s->data2 == pin || s->data3 == pin; }

/* Find the bus with these pins, or set it up. */
static const char *spi_bus(const HalSpi *s, int *which)
{
    static uint32_t uses;
    bool quad = s->data2 != HAL_NO_PIN;
    int i = 0;
    while (i < 2 && !(buses[i].on && memcmp(&buses[i].s, s, sizeof *s) == 0)) i++;
    if (i == 2) {
        if (!pin_usable(s->sck) || (s->mosi != HAL_NO_PIN && !pin_usable(s->mosi)) || (s->miso != HAL_NO_PIN && !pin_usable(s->miso)) ||
            (quad && (!pin_usable(s->data2) || !pin_usable(s->data3)))) return "these pins cannot do SPI together";
        pin_release(s->sck);
        if (s->mosi != HAL_NO_PIN) pin_release(s->mosi);
        if (s->miso != HAL_NO_PIN) pin_release(s->miso);
        if (quad) {
            pin_release(s->data2);
            pin_release(s->data3);
        }
        i = !buses[0].on ? 0 : !buses[1].on ? 1 : buses[0].used < buses[1].used ? 0 : 1;
        spi_close(i);
        spi_bus_config_t bus = {
            .sclk_io_num = s->sck, .mosi_io_num = s->mosi == HAL_NO_PIN ? -1 : (int)s->mosi, .miso_io_num = s->miso == HAL_NO_PIN ? -1 : (int)s->miso,
            .quadwp_io_num = quad ? (int)s->data2 : -1, .quadhd_io_num = quad ? (int)s->data3 : -1, .max_transfer_sz = CHUNK,
        };
        spi_device_interface_config_t cfg = {.mode = s->mode, .clock_speed_hz = s->hz, .spics_io_num = -1, .queue_size = 1, .flags = SPI_DEVICE_NO_DUMMY | (quad ? SPI_DEVICE_HALFDUPLEX : 0)};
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
    *which = i;
    return NULL;
}

const char *hal_spi_quad(const HalSpi *s, const uint8_t *out, size_t n)
{
    int i;
    const char *error = spi_bus(s, &i);
    if (error) return error;
    for (size_t k; n; n -= k, out += k) {
        k = n < CHUNK ? n : CHUNK;
        spi_transaction_t t = {.length = k * 8, .tx_buffer = out, .flags = SPI_TRANS_MODE_QIO};
        if (spi_device_polling_transmit(buses[i].device, &t) != ESP_OK) return "the SPI transfer failed";
    }
    return NULL;
}

const char *hal_spi(const HalSpi *s, const uint8_t *out, uint8_t *in, size_t n)
{
    int i;
    const char *error = spi_bus(s, &i);
    if (error) return error;
    while (n) {
        size_t k = n < CHUNK ? n : CHUNK;
        spi_transaction_t t = {.length = k * 8, .tx_buffer = out, .rx_buffer = in};
        static const uint8_t zeros[256];
        if (!out) { /* or the line would carry anything */
            if (k > sizeof zeros) t.length = (k = sizeof zeros) * 8;
            t.tx_buffer = zeros;
        }
        if (s->mosi == HAL_NO_PIN) t.tx_buffer = NULL;
        if (s->miso == HAL_NO_PIN || s->data2 != HAL_NO_PIN) t.rx_buffer = NULL;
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
static struct { bool on; uint32_t tx, rx, direction; void (*received)(void *, uint32_t); void *ctx; } ports[NUARTS];

static void notify(uart_port_t port, uart_select_notif_t what, BaseType_t *woken)
{
    if (what == UART_SELECT_READ_NOTIF && ports[port].received) ports[port].received(ports[port].ctx, port);
}

void hal_uart_close(uint32_t port)
{
    if (port >= NUARTS || !ports[port].on) return;
    uart_driver_delete(port);
    ports[port].on = false;
    if (ports[port].direction != HAL_NO_PIN) { /* leave the bus to the others */
        hal_pin_mode(ports[port].direction, HAL_OUTPUT);
        hal_pin_write(ports[port].direction, false);
    }
    if (ports[port].rx == HAL_NO_PIN) hal_pin_mode(ports[port].tx, HAL_INPUT_PULLUP);
}

const char *hal_uart_open(const HalUart *u, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port)
{
    static const uint8_t enables[NUARTS] = {U0DTR_OUT_IDX, U1DTR_OUT_IDX, U2DTR_OUT_IDX};
    uint32_t tx = u->tx, rx = u->rx, baud = u->baud, direction = u->direction;
    bool one_wire = rx == HAL_NO_PIN;
    if (!pin_usable(tx) || (!one_wire && !pin_usable(rx))) return "these pins cannot be a serial port";
    if (direction != HAL_NO_PIN && (!pin_usable(direction) || direction == tx || direction == rx)) return "this cannot be the direction pin";
    int p = -1;
    for (int i = 0; i < NUARTS; i++)
        if (ports[i].on && ports[i].tx == tx && ports[i].rx == rx) hal_uart_close(i);
    for (int i = NUARTS - 1; i >= 0 && p < 0; i--)
        if (!ports[i].on) p = i;
    if (p < 0) return "no more than 3 serial ports can be open";
    pin_release(tx);
    if (!one_wire) hal_pin_mode(rx, HAL_INPUT_PULLUP); /* it may have been an output */
    uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1, .source_clk = UART_SCLK_DEFAULT};
    if (uart_driver_install(p, 2048, 0, 0, NULL, 0) != ESP_OK) return "not enough memory for the serial port";
    if (uart_param_config(p, &cfg) != ESP_OK || uart_set_pin(p, tx, one_wire ? tx : rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        uart_driver_delete(p);
        return "this chip cannot do this baud rate";
    }
    if (one_wire) { /* only ever pulled down, so that the others can send too */
        gpio_set_level(tx, 1);
        gpio_set_direction(tx, GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_pullup_en(tx);
        esp_rom_gpio_connect_out_signal(tx, UART_PERIPH_SIGNAL(p, SOC_UART_TX_PIN_IDX), false, false);
    }
    if (one_wire || direction != HAL_NO_PIN) uart_ll_set_mode(UART_LL_GET_HW(p), UART_MODE_RS485_HALF_DUPLEX); /* deaf while it sends */
    if (direction != HAL_NO_PIN) { /* the hardware switches it, however busy the processor is */
        hal_pin_mode(direction, HAL_OUTPUT);
        hal_pin_write(direction, false);
        esp_rom_gpio_connect_out_signal(direction, enables[p], false, false);
    }
    /* Pass on what arrives soon: after a few bytes, or a pause as long as two. */
    uart_set_rx_full_threshold(p, baud <= 230400 ? 8 : 64);
    uart_set_rx_timeout(p, 2);
    ports[p].tx = tx;
    ports[p].rx = rx;
    ports[p].direction = direction;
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

/* ---- I2C -------------------------------------------------------------------
 * ESP-IDF's driver waits for the end of a transfer, so each bus has a task that
 * does the waiting. */

static struct Bus {
    bool on, ended;
    volatile bool busy;
    HalI2c s;
    TaskHandle_t task;
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t device;
    uint8_t out[1 + HAL_I2C_MAX], in[HAL_I2C_MAX];
    size_t nout, nin;
    const char *error;
    void (*done)(void *ctx, uint32_t bus);
    void *ctx;
} i2cs[HAL_I2CS];

static void i2c_worker(void *arg)
{
    uint32_t i = (uint32_t)arg;
    struct Bus *b = &i2cs[i];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* The longest there is, at this speed, and some time for a slow device */
        int limit = (int)((b->nout + b->nin + 4) * 9000 / b->s.hz) + 50;
        esp_err_t e = !b->nin ? i2c_master_transmit(b->device, b->out, b->nout, limit)
                    : !b->nout ? i2c_master_receive(b->device, b->in, b->nin, limit)
                    : i2c_master_transmit_receive(b->device, b->out, b->nout, b->in, b->nin, limit);
        b->error = NULL;
        if (e == ESP_ERR_TIMEOUT) b->error = i2c_stuck;
        else if (e != ESP_OK) b->error = i2c_master_probe(b->bus, b->s.address, 50) == ESP_OK ? i2c_refused : i2c_no_answer;
        if (e == ESP_ERR_TIMEOUT) i2c_master_bus_reset(b->bus);
        b->ended = true;
        __atomic_store_n(&b->busy, false, __ATOMIC_RELEASE);
        b->done(b->ctx, i);
    }
}

static void i2c_close(struct Bus *b)
{
    if (!b->on) return;
    while (__atomic_load_n(&b->busy, __ATOMIC_ACQUIRE)) vTaskDelay(1);
    i2c_master_bus_rm_device(b->device);
    i2c_del_master_bus(b->bus);
    b->on = false;
}
static bool i2c_uses(const struct Bus *b, uint32_t pin) { return b->on && (b->s.scl == pin || b->s.sda == pin); }
static void i2c_release(uint32_t pin)
{
    for (int i = 0; i < HAL_I2CS; i++) if (i2c_uses(&i2cs[i], pin)) i2c_close(&i2cs[i]);
}
bool hal_i2c_busy(uint32_t pin)
{
    for (int i = 0; i < HAL_I2CS; i++) if (i2c_uses(&i2cs[i], pin) && __atomic_load_n(&i2cs[i].busy, __ATOMIC_ACQUIRE)) return true;
    return false;
}

HalI2cStart hal_i2c_start(const HalI2c *want, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus)
{
    static uint32_t last;
    if (want->scl == want->sda || !pin_usable(want->scl) || !pin_usable(want->sda)) return HAL_I2C_NOT;
    uint32_t i = 0;
    while (i < HAL_I2CS && !(i2cs[i].on && i2cs[i].s.scl == want->scl && i2cs[i].s.sda == want->sda)) i++;
    if (i == HAL_I2CS) {
        if (hal_i2c_busy(want->scl) || hal_i2c_busy(want->sda)) return HAL_I2C_BUSY;
        i = !i2cs[0].on ? 0 : !i2cs[1].on ? 1 : !last; /* the one that was not used last */
        if (i2cs[i].busy) i = !i;
        if (i2cs[i].busy) return HAL_I2C_BUSY;
        i2c_close(&i2cs[i]);
        pin_release(want->scl);
        pin_release(want->sda);
        i2c_master_bus_config_t cfg = {
            .i2c_port = -1, .sda_io_num = (int)want->sda, .scl_io_num = (int)want->scl, .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
        };
        if (!i2cs[i].task && xTaskCreatePinnedToCore(i2c_worker, "i2c", 3072, (void *)i, 6, &i2cs[i].task, 0) != pdPASS) { i2cs[i].task = NULL; return HAL_I2C_NOT; }
        if (i2c_new_master_bus(&cfg, &i2cs[i].bus) != ESP_OK) return HAL_I2C_NOT;
        i2cs[i].on = true;
        i2cs[i].device = NULL;
        i2cs[i].s = (HalI2c){.scl = want->scl, .sda = want->sda};
        esp_rom_delay_us(20); /* the pull-ups need a moment */
    }
    struct Bus *b = &i2cs[i];
    if (b->busy) return HAL_I2C_BUSY;
    if (!gpio_get_level(want->scl) || !gpio_get_level(want->sda)) return HAL_I2C_NOT; /* i2c.c frees the bus, or says what is wrong */
    if (!b->device || b->s.hz != want->hz || b->s.address != want->address) {
        if (b->device) i2c_master_bus_rm_device(b->device);
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = (uint16_t)want->address, .scl_speed_hz = want->hz, .scl_wait_us = 25000};
        if (i2c_master_bus_add_device(b->bus, &cfg, &b->device) != ESP_OK) {
            i2c_del_master_bus(b->bus);
            b->on = false;
            return HAL_I2C_NOT;
        }
        b->s = *want;
    }
    memcpy(b->out, out, nout);
    b->nout = nout;
    b->nin = nin;
    b->done = done;
    b->ctx = ctx;
    b->ended = false;
    b->busy = true;
    last = i;
    *bus = i;
    xTaskNotifyGive(b->task);
    return HAL_I2C_STARTED;
}

bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error)
{
    struct Bus *b = &i2cs[bus];
    if (__atomic_load_n(&b->busy, __ATOMIC_ACQUIRE)) return false;
    *error = b->ended ? b->error : "there is no such bus";
    if (nin > b->nin) nin = b->nin;
    memcpy(in, b->in, nin);
    return true;
}

/* ---- */

void pin_release(uint32_t pin)
{
    pwm_release(pin);
    count_release(pin);
    sound_release(pin);
    i2c_release(pin);
    for (int i = 0; i < 2; i++)
        if (buses[i].on && spi_uses(&buses[i].s, pin)) spi_close(i);
}
