/* Extras of the fake hardware, for tests. */
#include <stdbool.h>
#include <stdint.h>

extern void (*hal_log)(const char *line); /* called for everything that happens */
void hal_linux_analog(uint32_t pin, int32_t value); /* what hal_analog reads, in millivolts */
extern uint32_t hal_linux_saved[2][32768];
extern size_t hal_linux_saved_size; /* the areas for settings */
extern int hal_linux_power;
extern bool hal_linux_watchdog_paused;
extern const char *hal_linux_crash; /* the only one there was, or NULL */
void hal_linux_pulse(uint32_t pin, uint32_t width, uint32_t period); /* one that ends now */
extern uint8_t hal_linux_i2c[128]; /* registers of the device at 0x68, whose lines are pins 8 (SCL) and 9 (SDA) */
extern bool hal_linux_i2c_stuck; /* it holds SDA */
extern int hal_linux_i2c_hardware; /* does it, and is done when it is asked for the so-manieth time; 0: there is none */
void hal_linux_drive(uint32_t pin, bool high); /* pretend something outside sets an input */
