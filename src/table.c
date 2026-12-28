#include "table.h"

#include "hal.h"
#include "vm.h"

#include <stdio.h>
#include <string.h>

static const char *text = "";
static size_t text_size;

bool board_use(const void *flash, size_t size)
{
    const BoardHeader *h = flash;
    text = "";
    text_size = 0;
    if (!h || size < sizeof *h || h->magic != BOARD_MAGIC || h->size > size - sizeof *h) return false;
    if (hash_bytes((const uint8_t *)(h + 1), h->size) != h->hash) return false;
    text = (const char *)(h + 1);
    text_size = h->size;
    return true;
}

const char *board_text(size_t *n)
{
    *n = text_size;
    return text;
}

const char *board_value(const char *name, size_t n, size_t *size)
{
    for (const char *line = text, *end = text + text_size, *next; line < end; line = next + 1) {
        next = memchr(line, '\n', (size_t)(end - line));
        if (!next) return NULL;
        if ((size_t)(next - line) <= n || line[n] != '=' || memcmp(line, name, n) != 0) continue;
        *size = (size_t)(next - line) - n - 1;
        return line + n + 1;
    }
    return NULL;
}

bool board_pin(const char *name, size_t n, uint32_t *pin)
{
    if (hal_pin_named(name, n, pin)) return true;
    const char *value = board_value(name, n, &n);
    if (!value) return false;
    if (hal_pin_named(value, n, pin)) return true;
    *pin = 0;
    for (size_t i = 0; i < n; i++) {
        if (value[i] < '0' || value[i] > '9' || n > 3) return false;
        *pin = *pin * 10 + (uint32_t)(value[i] - '0');
    }
    return n > 0;
}

const char *board_title(const char *chip)
{
    static char title[80];
    size_t n;
    const char *name = board_value("name", 4, &n);
    if (!name) return chip;
    snprintf(title, sizeof title, "%.*s (%s)", n > 40 ? 40 : (int)n, name, chip);
    return title;
}

bool board_button_down(void)
{
    uint32_t pin;
    size_t n;
    bool high;
    if (!board_pin("button", 6, &pin)) return false;
    const char *pressed = board_value("buttonPressed", 13, &n);
    bool when_high = pressed && n == 4 && memcmp(pressed, "high", 4) == 0;
    if (!hal_pin_mode(pin, when_high ? HAL_INPUT_PULLDOWN : HAL_INPUT_PULLUP)) return false;
    for (uint64_t end = hal_microseconds() + 10000; hal_microseconds() < end;) {} /* until the pull has worked */
    return hal_pin_read(pin, &high) && high == when_high;
}
