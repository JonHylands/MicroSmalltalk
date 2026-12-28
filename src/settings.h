/* Named values that a program saves in flash, see settings.c. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SETTINGS_NAME 63   /* the longest name, and */
#define SETTINGS_VALUE 512 /* value, in bytes */

typedef struct { const uint8_t *name, *value; uint32_t name_size, value_size; uint8_t type; } Setting;

void settings_start(void); /* once, at power-up. Can take seconds, but hardly ever does */
bool settings_get(const void *name, size_t n, Setting *s); /* its pointers go to flash */
bool settings_at(uint32_t index, Setting *s); /* one after the other, from 0 */
/* Type 0 removes it. Answers what is wrong, or NULL. */
const char *settings_put(const void *name, size_t n, uint8_t type, const void *value, size_t size);

#endif
