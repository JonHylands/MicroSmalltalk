/* A pretend microcontroller with pins 0 to 47. */
#define _POSIX_C_SOURCE 200809L
#include "hal.h"
#include "i2c.h"
#include "hal_linux.h"

#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void (*hal_log)(const char *line);

#define PINS 48
static struct { HalPinMode mode; bool level, pulled_outside, outside; } pins[PINS];

static void report_text(const char *line) { if (hal_log) hal_log(line); }
static void report(const char *fmt, uint32_t pin, unsigned value)
{
    char line[80];
    snprintf(line, sizeof line, fmt, (unsigned)pin, value);
    report_text(line);
}

void hal_linux_drive(uint32_t pin, bool high)
{
    pins[pin].pulled_outside = true;
    pins[pin].outside = high;
}

/* B2 is 18, as on an STM32. */
bool hal_pin_named(const char *name, size_t n, uint32_t *pin)
{
    if (n >= 3 && n <= 4 && name[0] == 'G' && name[1] == 'P') { /* as on an RP2040 */
        *pin = 0;
        for (size_t i = 2; i < n; i++) {
            if (name[i] < '0' || name[i] > '9') return false;
            *pin = *pin * 10 + (uint32_t)(name[i] - '0');
        }
        return *pin < 30;
    }
    if (n < 2 || n > 3 || name[0] < 'A' || name[0] > 'C') return false;
    uint32_t bit = 0;
    for (size_t i = 1; i < n; i++) {
        if (name[i] < '0' || name[i] > '9') return false;
        bit = bit * 10 + (uint32_t)(name[i] - '0');
    }
    *pin = (uint32_t)(name[0] - 'A') * 16 + bit;
    return bit < 16;
}

bool hal_pin_mode(uint32_t pin, HalPinMode mode)
{
    if (pin >= PINS) return false;
    pins[pin].mode = mode;
    report("pin %u mode %u", pin, mode);
    return true;
}

bool hal_pin_write(uint32_t pin, bool high)
{
    if (pin >= PINS || pins[pin].mode != HAL_OUTPUT) return false;
    pins[pin].level = high;
    report("pin %u = %u", pin, high);
    return true;
}

bool hal_pin_read(uint32_t pin, bool *high)
{
    if (pin >= PINS) return false;
    if (pins[pin].mode == HAL_OUTPUT) *high = pins[pin].level;
    else if (pins[pin].pulled_outside) *high = pins[pin].outside;
    else *high = pins[pin].mode == HAL_INPUT_PULLUP;
    return true;
}

bool hal_neopixels(uint32_t pin, const uint8_t *bytes, size_t n)
{
    if (pin >= PINS) return false;
    for (size_t i = 0; i + 2 < n; i += 3)
        report("neopixel on %u: grb %06x", pin, (unsigned)bytes[i] << 16 | (unsigned)bytes[i + 1] << 8 | bytes[i + 2]);
    return true;
}

/* ---- I2C: a pretend device ----------------------------------------------- */

#define SCL 8
#define SDA 9
uint8_t hal_linux_i2c[128];
bool hal_linux_i2c_stuck;
static struct { bool scl, sda; } master = {true, true};
static struct {
    bool pull;    /* it holds SDA low */
    bool active, sending, chosen;
    int bit;      /* of the byte underway; 8: the acknowledgment */
    int bytes;    /* since the start */
    uint8_t byte, reg;
    char log[400]; /* [ start  hh byte  + accepted  - not  ] stop */
} device;
static void log_i2c(const char *fmt, unsigned v)
{
    size_t n = strlen(device.log);
    snprintf(device.log + n, sizeof device.log - n, fmt, v);
}

static bool sda_level(void) { return master.sda && !device.pull && !hal_linux_i2c_stuck; }

static void clock_rises(void)
{
    if (!device.active) return;
    bool level = sda_level();
    if (device.bit < 8) {
        device.byte = (uint8_t)(device.byte << 1 | level);
        if (device.bit == 7) log_i2c("%02x", device.byte);
    } else {
        log_i2c(level ? "- " : "+ ", 0);
        if (device.sending && level) device.active = false; /* it has had enough */
    }
}
static void clock_falls(void)
{
    if (!device.active) return;
    device.pull = false;
    if (++device.bit == 8 && !(device.sending && device.bytes)) { /* the end of a byte for us */
        if (!device.bytes) {
            device.chosen = device.byte >> 1 == 0x68;
            device.sending = device.byte & 1;
        } else if (device.bytes == 1) {
            device.reg = device.byte & 127;
        } else {
            hal_linux_i2c[device.reg++ & 127] = device.byte;
        }
        device.pull = device.chosen;
        if (!device.chosen) device.sending = false;
    }
    if (device.bit == 9) {
        device.bit = 0;
        device.bytes++;
    }
    if (device.sending && device.bytes && device.bit < 8) {
        if (device.bit == 0) device.byte = hal_linux_i2c[device.reg++ & 127];
        device.pull = !(device.byte >> 7); /* the clock shifts it, and reads it back in */
    }
}

static void line_changed(bool scl, bool sda)
{
    bool scl_was = master.scl, sda_was = sda_level();
    master.scl = scl;
    master.sda = sda;
    if (scl && scl_was && sda_was != sda_level()) {
        if (sda_was) { /* start */
            log_i2c("[", 0);
            device.active = true;
            device.sending = device.pull = false;
            device.bit = -1;
            device.bytes = 0;
        } else {
            log_i2c("]", 0);
            device.active = false;
            report_text(device.log);
            device.log[0] = 0;
        }
    }
    if (scl && !scl_was) clock_rises();
    if (!scl && scl_was) clock_falls();
}

bool hal_line_open(uint32_t pin)
{
    if (pin >= PINS) return false;
    if (pin == SCL) line_changed(true, master.sda);
    if (pin == SDA) line_changed(master.scl, true);
    return true;
}
void hal_line(uint32_t pin, bool high)
{
    if (pin == SCL) line_changed(high, master.sda);
    if (pin == SDA) line_changed(master.scl, high);
}
/* Pins 10 and 11 have nothing on them, pins 12 and 13 no pull-up resistors. */
bool hal_line_read(uint32_t pin) { return pin == SCL ? master.scl : pin == SDA ? sda_level() : pin < 12; }

/* As if the hardware did the transfer. It takes until the program has looked for the end
 * so many times, less one; 0: there is no such hardware. */
int hal_linux_i2c_hardware;
static struct { int left; bool busy; const char *error; uint8_t in[HAL_I2C_MAX]; void (*done)(void *, uint32_t); void *ctx; } transfer;
HalI2cStart hal_i2c_start(const HalI2c *i2c, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus)
{
    if (!hal_linux_i2c_hardware || i2c->scl != SCL || i2c->sda != SDA || hal_linux_i2c_stuck) return HAL_I2C_NOT;
    if (transfer.busy) {
        if (transfer.left > 1) transfer.left--; /* time goes by */
        else transfer.busy = false; /* nobody waits for this one any more */
        return HAL_I2C_BUSY;
    }
    bool there;
    transfer.error = i2c_transfer(i2c->scl, i2c->sda, i2c->hz, i2c->address, NULL, out, nout, transfer.in, nin, &there);
    transfer.busy = true;
    transfer.left = hal_linux_i2c_hardware;
    transfer.done = done;
    transfer.ctx = ctx;
    *bus = 0;
    done(ctx, 0);
    return HAL_I2C_STARTED;
}
bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error)
{
    if (--transfer.left > 0) {
        transfer.done(transfer.ctx, bus);
        return false;
    }
    transfer.busy = false;
    *error = transfer.error;
    memcpy(in, transfer.in, nin);
    return true;
}
bool hal_i2c_busy(uint32_t pin) { (void)pin; return false; }
void hal_pace(uint32_t ns) { (void)ns; }

/* ---- The others ---------------------------------------------------------- */

const char *hal_pwm(uint32_t pin, uint32_t hz, uint32_t high_ns)
{
    char line[80];
    if (pin >= PINS) return "this pin cannot do PWM";
    snprintf(line, sizeof line, "pin %u: %u ns at %u Hz", (unsigned)pin, (unsigned)high_ns, (unsigned)hz);
    report_text(line);
    return NULL;
}

static struct { bool on; uint32_t min, max; HalPulse last; } pulses[PINS];
const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us)
{
    if (pin >= PINS) return "this pin cannot measure pulses";
    memset(&pulses[pin], 0, sizeof pulses[pin]);
    pulses[pin].on = true;
    pulses[pin].min = min_us;
    pulses[pin].max = max_us;
    return NULL;
}
void hal_linux_pulse(uint32_t pin, uint32_t width, uint32_t period)
{
    if (pulses[pin].on && width >= pulses[pin].min && width <= pulses[pin].max) pulses[pin].last = (HalPulse){width, period, hal_microseconds()};
}
bool hal_pulse(uint32_t pin, HalPulse *pulse)
{
    if (pin >= PINS || !pulses[pin].on) return false;
    *pulse = pulses[pin].last;
    return true;
}

static struct { bool on; int32_t count; } encoders[PINS];
const char *hal_encoder(uint32_t a, uint32_t b)
{
    if (a >= PINS || b >= PINS || a == b) return "these pins cannot read an encoder";
    encoders[a].on = true;
    encoders[a].count = 0;
    return NULL;
}
bool hal_encoder_read(uint32_t a, int32_t *count)
{
    if (a >= PINS || !encoders[a].on) return false;
    *count = encoders[a].count;
    return true;
}
bool hal_encoder_set(uint32_t a, int32_t count)
{
    if (a >= PINS || !encoders[a].on) return false;
    encoders[a].count = count;
    return true;
}

static int32_t analog[PINS];
void hal_linux_analog(uint32_t pin, int32_t value) { analog[pin] = value; }
const char *hal_analog(uint32_t pin, bool millivolts, int32_t *value)
{
    if (pin >= PINS) return "this is not an analog pin";
    *value = millivolts ? analog[pin] : analog[pin] * 4095 / 3300;
    return NULL;
}

/* This one only says what it would do. */
const char *hal_watchdog(uint32_t milliseconds)
{
    report("watchdog after %u ms", milliseconds, 0);
    return NULL;
}
void hal_watchdog_feed(void) { report_text("watchdog fed"); }
bool hal_linux_watchdog_paused;
void hal_watchdog_pause(bool paused) { hal_linux_watchdog_paused = paused; }
const char *hal_linux_crash;
bool hal_crash(uint32_t index, char *text, size_t size)
{
    if (index || !hal_linux_crash) return false;
    snprintf(text, size, "%s", hal_linux_crash);
    return true;
}

/* Tests make it smaller, to be full soon. As in flash, writing only turns ones into zeros. */
uint32_t hal_linux_saved[2][32768];
size_t hal_linux_saved_size = sizeof hal_linux_saved[0];
int hal_linux_power = -1; /* words that can be written until it fails; -1: it does not */
static bool saved_ready;
const uint8_t *hal_saved(int area, size_t *size)
{
    if (!saved_ready) memset(hal_linux_saved, 0xFF, sizeof hal_linux_saved);
    saved_ready = true;
    *size = hal_linux_saved_size;
    return (const uint8_t *)hal_linux_saved[area];
}
static bool power_lasts(void) { return hal_linux_power < 0 || (hal_linux_power > 0 && hal_linux_power--); }
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes)
{
    const uint8_t *from = words;
    for (size_t i = 0; i < bytes; i += 4) {
        uint32_t w;
        memcpy(&w, from + i, 4);
        bool whole = power_lasts();
        if (!whole) w |= (uint32_t)rand() ^ (uint32_t)rand() << 16; /* some of the bits still got there */
        hal_linux_saved[area][(offset + i) / 4] &= w;
        if (!whole) return false;
    }
    return true;
}
bool hal_saved_erase(int area)
{
    report("saved area %u erased", (unsigned)area, 0);
    for (size_t i = 0; i < hal_linux_saved_size / 4; i += 128) { /* a failure leaves some of it */
        if (!power_lasts()) return false;
        memset(&hal_linux_saved[area][i], 0xFF, 128 * 4);
    }
    return true;
}

/* Everything that is sent comes back. */
const char *hal_spi(const HalSpi *spi, const uint8_t *out, uint8_t *in, size_t n)
{
    char line[200];
    if (spi->sck >= PINS) return "these pins cannot do SPI together";
    if (!n) return NULL;
    int at = snprintf(line, sizeof line, "spi %u at %u Hz, mode %u:", (unsigned)spi->sck, (unsigned)spi->hz, (unsigned)spi->mode);
    for (size_t i = 0; i < n; i++) {
        uint8_t byte = out ? out[i] : 0;
        if (in) in[i] = byte;
        if (i < 20) at += snprintf(line + at, sizeof line - (size_t)at, " %02x", byte);
    }
    report_text(line);
    return NULL;
}

const char *hal_spi_quad(const HalSpi *spi, const uint8_t *out, size_t n)
{
    char line[200];
    if (spi->sck >= PINS) return "these pins cannot do SPI together";
    int at = snprintf(line, sizeof line, "spi %u on 4 lines, %u bytes:", (unsigned)spi->sck, (unsigned)n);
    for (size_t i = 0; i < n && i < 20; i++) at += snprintf(line + at, sizeof line - (size_t)at, " %02x", out[i]);
    report_text(line);
    return NULL;
}

/* There is always room for 4096 bytes. */
static bool sound_on;
const char *hal_sound(const HalSound *s)
{
    char line[100];
    if (s->rate && (s->clock >= PINS || s->frame >= PINS || s->data >= PINS)) return "these pins cannot be used for sound";
    sound_on = s->rate > 0;
    snprintf(line, sizeof line, "sound on %u %u %u at %u", (unsigned)s->clock, (unsigned)s->frame, (unsigned)s->data, (unsigned)s->rate);
    report_text(sound_on ? line : "sound off");
    return NULL;
}
size_t hal_sound_write(const uint8_t *samples, size_t n)
{
    (void)samples;
    if (!sound_on) return 0;
    if (n > 4096) n = 4096;
    report("sound: %u bytes", (uint32_t)n, 0);
    return n;
}

/* The same. Only pins 0 to 7 are for this. */
static struct { bool open; uint8_t data[64]; size_t n; void (*received)(void *, uint32_t); void *ctx; } uarts[4];
const char *hal_uart_open(const HalUart *u, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port)
{
    if (u->tx > 7 || (u->rx != u->tx + 1 && u->rx != HAL_NO_PIN)) return "these pins cannot be a serial port";
    *port = u->tx / 2;
    report("uart on %u at %u baud", u->tx, u->baud);
    if (u->rx == HAL_NO_PIN) report_text("on one wire");
    if (u->direction != HAL_NO_PIN) report("direction on %u", u->direction, 0);
    uarts[*port].open = true;
    uarts[*port].n = 0;
    uarts[*port].received = received;
    uarts[*port].ctx = ctx;
    return NULL;
}
void hal_uart_close(uint32_t port) { if (port < 4) uarts[port].open = false; }
size_t hal_uart_write(uint32_t port, const uint8_t *bytes, size_t n)
{
    if (port >= 4 || !uarts[port].open) return 0;
    size_t room = sizeof uarts[port].data - uarts[port].n;
    if (n > room) n = room;
    memcpy(uarts[port].data + uarts[port].n, bytes, n);
    uarts[port].n += n;
    if (n) uarts[port].received(uarts[port].ctx, port);
    return n;
}
size_t hal_uart_available(uint32_t port) { return port < 4 && uarts[port].open ? uarts[port].n : 0; }
size_t hal_uart_read(uint32_t port, uint8_t *bytes, size_t n)
{
    size_t have = hal_uart_available(port);
    if (n > have) n = have;
    if (!n) return 0;
    memcpy(bytes, uarts[port].data, n);
    memmove(uarts[port].data, uarts[port].data + n, have - n);
    uarts[port].n -= n;
    return n;
}

uint64_t hal_microseconds(void)
{
    static struct timespec start;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (!start.tv_sec) start = now;
    return (uint64_t)((now.tv_sec - start.tv_sec) * 1000000 + (now.tv_nsec - start.tv_nsec) / 1000);
}

static pthread_mutex_t alarm_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t alarm_changed;
static uint64_t alarm_at;
static void (*alarm_ring)(void *ctx);
static void *alarm_ctx;

static void *alarm_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&alarm_lock);
    for (;;) {
        uint64_t now = hal_microseconds();
        if (!alarm_at) {
            pthread_cond_wait(&alarm_changed, &alarm_lock);
        } else if (now >= alarm_at) {
            alarm_at = 0;
            alarm_ring(alarm_ctx); /* with the lock, so that it can be cancelled for sure */
        } else {
            struct timespec t;
            clock_gettime(CLOCK_MONOTONIC, &t);
            uint64_t ns = (uint64_t)t.tv_nsec + (alarm_at - now) * 1000;
            t.tv_sec += (time_t)(ns / 1000000000);
            t.tv_nsec = (long)(ns % 1000000000);
            pthread_cond_timedwait(&alarm_changed, &alarm_lock, &t);
        }
    }
    return NULL;
}

static void start_alarm_thread(void)
{
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&alarm_changed, &attr);
    sigset_t all, old; /* signals are for the main thread */
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &old);
    pthread_t thread;
    if (pthread_create(&thread, NULL, alarm_thread, NULL) != 0) abort();
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, start_alarm_thread);
    pthread_mutex_lock(&alarm_lock);
    alarm_at = microseconds;
    alarm_ring = ring;
    alarm_ctx = ctx;
    pthread_cond_signal(&alarm_changed);
    pthread_mutex_unlock(&alarm_lock);
}

static sem_t wakes;
__attribute__((constructor)) static void init_wakes(void) { sem_init(&wakes, 0, 0); }
void hal_wake(void) { sem_post(&wakes); } /* fine in signal handlers */
void hal_idle(void)
{
    fflush(stdout);
    sem_wait(&wakes);
    while (sem_trywait(&wakes) == 0) {}
}
