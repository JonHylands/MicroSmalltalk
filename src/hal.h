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

/* Two lines for i2c.c: they are pulled up, and only ever pulled down. */
bool hal_line_open(uint32_t pin); /* and let go of it */
void hal_line(uint32_t pin, bool high);
bool hal_line_read(uint32_t pin);
void hal_pace(uint32_t ns); /* wait until so much time has passed since the last call returned */

/* I2C by the hardware, while the program goes on. HAL_I2C_NOT: this chip, or these pins,
 * or this transfer, cannot; or the lines are not both high. Then i2c.c does it. */
#define HAL_I2CS 2 /* bus numbers are below this */
#define HAL_I2C_MAX 256 /* bytes, for each direction */
typedef enum { HAL_I2C_NOT, HAL_I2C_BUSY, HAL_I2C_STARTED } HalI2cStart;
typedef struct { uint32_t scl, sda, hz, address; } HalI2c;
/* Send nout bytes, and then receive nin. done(ctx, *bus) is called, from anywhere, at the end. */
HalI2cStart hal_i2c_start(const HalI2c *i2c, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus);
/* False if it is still going on. *error: what went wrong, or NULL */
bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error);
bool hal_i2c_busy(uint32_t pin); /* is a transfer going on with it? */

/* These answer NULL, or what is wrong. */
/* High for high_ns out of each 1/hz second. hz 0: stop, low. */
const char *hal_pwm(uint32_t pin, uint32_t hz, uint32_t high_ns);
/* Have the hardware measure the pulses, high, that arrive at a pin. Those that are
 * shorter or longer than this are ignored. Until the pin is used for something else. */
const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us);
/* The last one: its width, and the time from the one before; 0 if there was none.
 * False if the pin does not do this. */
typedef struct { uint32_t width, period; uint64_t end; /* hal_microseconds */ } HalPulse;
bool hal_pulse(uint32_t pin, HalPulse *pulse);
/* Have the hardware count the edges of a quadrature encoder. It is known by pin a. */
const char *hal_encoder(uint32_t a, uint32_t b);
bool hal_encoder_read(uint32_t a, int32_t *count); /* false if there is none */
bool hal_encoder_set(uint32_t a, int32_t count);
/* 0 to 4095, or millivolts */
const char *hal_analog(uint32_t pin, bool millivolts, int32_t *value);
#define HAL_NO_PIN UINT32_MAX
typedef struct { uint32_t sck, mosi, miso, hz, mode, data2, data3; } HalSpi; /* one of mosi and miso may be HAL_NO_PIN */
/* Send and receive n bytes at once. out NULL: zeros; in NULL: ignore them. */
/* With n = 0 it only sets up the bus, so that the clock idles at the right level
 * before a device is selected. */
const char *hal_spi(const HalSpi *spi, const uint8_t *out, uint8_t *in, size_t n);
/* Send four bits at a time, the lowest on mosi, then miso, data2 and data3. All of them
 * have to be there. With such a bus hal_spi only sends, on mosi. */
const char *hal_spi_quad(const HalSpi *spi, const uint8_t *out, size_t n);
/* Sound for a chip on I2S: 16-bit samples of one channel, which it gets on both. There is one
 * such output at a time. rate 0: switch it off. */
typedef struct { uint32_t clock, frame, data, rate; } HalSound;
const char *hal_sound(const HalSound *sound);
/* Take what there is room for, and answer how many bytes that was. They are played in the
 * background, and after them silence. */
size_t hal_sound_write(const uint8_t *samples, size_t n);
/* rx HAL_NO_PIN: one wire, tx, for both. direction is high while the port sends,
 * or HAL_NO_PIN. With either, the port does not hear what it sends itself. */
typedef struct { uint32_t tx, rx, baud, direction; } HalUart;
/* Open, or change, the port with these pins. received(ctx, *port) is called,
 * from anywhere, whenever there is something new to read. */
#define HAL_UARTS 8 /* port numbers are below this */
const char *hal_uart_open(const HalUart *uart, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port);
void hal_uart_close(uint32_t port);
/* These do not wait, and answer how many bytes it was. 0 if the port is not open. */
size_t hal_uart_write(uint32_t port, const uint8_t *bytes, size_t n);
size_t hal_uart_read(uint32_t port, uint8_t *bytes, size_t n);
size_t hal_uart_available(uint32_t port);

/* Once started, the board restarts if it is not fed for that long; 0 stops it.
 * Answers what is wrong, or NULL. */
const char *hal_watchdog(uint32_t milliseconds);
void hal_watchdog_feed(void);
void hal_watchdog_pause(bool paused); /* afterwards it has all of its time again */
/* What made the board restart by itself, in words, the oldest first. It is kept
 * without power. False if there were not so many. */
bool hal_crash(uint32_t index, char *text, size_t size);

/* Two areas of flash of the same size, 0 and 1, for settings.c. NULL if there are
 * none. Writing takes whole words, to where it is erased; nothing runs while
 * an area is erased, which can take seconds. */
const uint8_t *hal_saved(int area, size_t *size);
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes);
bool hal_saved_erase(int area);

uint64_t hal_microseconds(void); /* since boot */
/* Have ring(ctx) called at that time, from anywhere, instead of at the one set
 * before. 0: do not. */
void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx);
void hal_idle(void); /* rest until hal_wake is called, or has been since the last time */
void hal_wake(void); /* from anywhere, including ring */

#endif
