/* Extras of the fake hardware, for tests. */
#include <stdbool.h>
#include <stdint.h>

extern void (*hal_log)(const char *line); /* called for everything that happens */
void hal_linux_drive(uint32_t pin, bool high); /* pretend something outside sets an input */
