/* A pretend microcontroller with pins 0 to 47. */
#define _POSIX_C_SOURCE 200809L
#include "hal.h"
#include "hal_linux.h"

#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void (*hal_log)(const char *line);

#define PINS 48
static struct { HalPinMode mode; bool level, pulled_outside, outside; } pins[PINS];

static void report(const char *fmt, uint32_t pin, unsigned value)
{
    char line[80];
    snprintf(line, sizeof line, fmt, (unsigned)pin, value);
    if (hal_log) hal_log(line);
}

void hal_linux_drive(uint32_t pin, bool high)
{
    pins[pin].pulled_outside = true;
    pins[pin].outside = high;
}

/* B2 is 18, as on an STM32. */
bool hal_pin_named(const char *name, size_t n, uint32_t *pin)
{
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
