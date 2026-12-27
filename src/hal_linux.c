/* A pretend microcontroller with pins 0 to 47. */
#define _POSIX_C_SOURCE 200809L
#include "hal.h"
#include "hal_linux.h"

#include <stdio.h>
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

void hal_sleep(uint32_t milliseconds)
{
    struct timespec t = {milliseconds / 1000, (long)(milliseconds % 1000) * 1000000};
    nanosleep(&t, NULL);
}
