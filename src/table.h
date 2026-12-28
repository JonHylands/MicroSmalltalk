/* The table that says what this board is and what is connected to it. It is
 * in flash, apart from the firmware and the application, and made by mstc. */
#ifndef MST_TABLE_H
#define MST_TABLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOARD_MAGIC 0x5442534Du /* "MSBT" */
#define BOARD_MAX 4096          /* bytes, with the header */
#define BOARD_NAME_MAX 31
/* What follows is text: lines "name=value\n", each name once. */
typedef struct { uint32_t magic, size, hash; } BoardHeader;

/* From now on use this table, which has to stay where it is. False, and no
 * table, if there is none or it is damaged. */
bool board_use(const void *flash, size_t size);
const char *board_text(size_t *n); /* all of it, perhaps nothing */
const char *board_value(const char *name, size_t n, size_t *size); /* NULL: not there */
/* A name of the chip, such as B2, or one of the table's. */
bool board_pin(const char *name, size_t n, uint32_t *pin);
/* Such as "TinyS3 (ESP32-S3)", or only the chip if there is no name */
const char *board_title(const char *chip);
/* The pin button is held down. That is low, unless buttonPressed is high. */
bool board_button_down(void);

#endif
