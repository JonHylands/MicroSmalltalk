/* The hardware layer: what each port must provide besides vm->write.
 * hal_linux.c is a fake that logs what it is told. */
#ifndef MST_HAL_H
#define MST_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { HAL_INPUT, HAL_INPUT_PULLUP, HAL_INPUT_PULLDOWN, HAL_OUTPUT, HAL_MODES } HalPinMode;

/* The number of a pin that has a name, such as B2 on an STM32: a port and a bit. */
bool hal_pin_named(const char *name, size_t n, uint32_t *pin);
/* These return false if the pin does not exist or must not be touched. */
bool hal_pin_mode(uint32_t pin, HalPinMode mode);
bool hal_pin_write(uint32_t pin, bool high); /* it must be an output */
bool hal_pin_read(uint32_t pin, bool *high);
/* Send bytes to a string of WS2812 LEDs, in wire order: green, red, blue. */
bool hal_neopixels(uint32_t pin, const uint8_t *bytes, size_t n);

uint64_t hal_microseconds(void); /* since boot */
/* Have ring(ctx) called at that time, from anywhere, instead of at the one set
 * before. 0: do not. */
void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx);
void hal_idle(void); /* rest until hal_wake is called, or has been since the last time */
void hal_wake(void); /* from anywhere, including ring */

#endif
