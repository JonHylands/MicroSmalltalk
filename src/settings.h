/* Named values and files that a program saves in flash, see settings.c. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SETTINGS_NAME 63   /* the longest name, and */
#define SETTINGS_VALUE 512 /* value, in bytes */
#define FILE_LIMIT 65535   /* the longest file */
#define FILE_PIECE 256     /* how much of it is written at once */

typedef struct { const uint8_t *name, *value; uint32_t name_size, value_size; uint8_t type; } Setting;

void settings_start(void); /* once, at power-up. Can take seconds, but hardly ever does */
bool settings_get(const void *name, size_t n, Setting *s); /* its pointers go to flash */
bool file_get(const void *name, size_t n, Setting *s); /* the same for files, which have names of their own */
bool file_at(uint32_t index, Setting *s);
bool settings_at(uint32_t index, Setting *s); /* one after the other, from 0 */
/* Type 0 removes it. Answers what is wrong, or NULL. */
const char *settings_put(const void *name, size_t n, uint8_t type, const void *value, size_t size);

/* A file is written in pieces, so that other processes can run in between:
 * begin once, which answers a handle, or 0 if it is like that already, and then
 * continue until *at is size. The new contents count from then on. Whatever
 * else is saved meanwhile does no harm. */
const char *file_begin(const void *name, size_t n, const void *data, size_t size, uint32_t *handle);
const char *file_continue(uint32_t handle, const void *data, size_t size, uint32_t *at);
const char *file_remove(const void *name, size_t n);
/* The same for contents that come from elsewhere, bit by bit: file_begin with
 * data NULL, each piece, and then the end. All but the first can be repeated. */
bool file_unfinished(uint32_t handle, Setting *s); /* is this one being written? */
const char *file_piece(uint32_t handle, uint32_t at, const void *data, size_t n);
const char *file_finish(uint32_t handle);

#endif
