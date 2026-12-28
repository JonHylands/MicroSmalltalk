/* Named values that a program saves in flash.
 *
 * Flash can only be erased in large pieces, which takes a second or two during
 * which nothing runs. So a new value goes behind the others, and the last one
 * of a name counts. There are two areas. At power-up, if one is more than half
 * full and part of that is old, what counts is copied to the other, which is erased for that. An area
 * counts once its header is there, which is written last. So if the power
 * fails at any time, either the old values or the new ones are there.
 *
 * An entry is a word with sizes and type, a checksum, the name and the value,
 * filled up to whole words. */
#include "settings.h"
#include "hal.h"

#include <string.h>

#define MAGIC 0x31544553u /* SET1 */
#define FREE 0xFFFFFFFFu
typedef struct { uint32_t sequence, inverse, magic; } Header;
typedef struct { uint32_t shape, checksum; } Entry; /* shape: value size | name size << 16 | type << 24 */

static int area = -1; /* the one that counts, or -1 */
static uint32_t end;  /* of its entries; the size of the area if there is no telling */

static const uint8_t *start_of(int a, uint32_t *size)
{
    size_t n = 0;
    const uint8_t *p = hal_saved(a, &n);
    *size = (uint32_t)n;
    return p;
}
static uint32_t word_at(const uint8_t *p) { uint32_t w; memcpy(&w, p, 4); return w; }

static uint32_t entry_size(uint32_t shape) { return (uint32_t)sizeof(Entry) + ((shape & 0xFFFF) + (shape >> 16 & 0xFF) + 3) / 4 * 4; }
static uint32_t checksum(uint32_t shape, const uint8_t *data, uint32_t n)
{
    uint32_t h = (2166136261u ^ shape) * 16777619u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ data[i]) * 16777619u;
    return h == FREE ? 0 : h;
}

/* The entry at *at, and move on behind it. False at the end; *at is the size
 * of the area then if what is there makes no sense. */
static bool next_entry(int a, uint32_t *at, Setting *s, bool *good)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size);
    if (*at + sizeof(Entry) > size) { *at = size; return false; }
    uint32_t shape = word_at(p + *at);
    if (shape == FREE) return false;
    uint32_t n = shape >> 16 & 0xFF, v = shape & 0xFFFF;
    if (!n || n > SETTINGS_NAME || v > SETTINGS_VALUE || entry_size(shape) > size - *at) { *at = size; return false; }
    const uint8_t *data = p + *at + sizeof(Entry);
    *s = (Setting){.name = data, .value = data + n, .name_size = n, .value_size = v, .type = (uint8_t)(shape >> 24)};
    *good = word_at(p + *at + 4) == checksum(shape, data, n + v);
    *at += entry_size(shape);
    return true;
}

static bool blank(int a, uint32_t from, uint32_t n)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size);
    if (from > size || n > size - from) return false;
    for (uint32_t i = 0; i < n; i++) if (p[from + i] != 0xFF) return false;
    return true;
}

/* Entries of which writing was interrupted stay behind, with a wrong checksum. */
static bool append(int a, uint32_t *at, const Setting *s)
{
    struct { Entry e; uint8_t data[SETTINGS_NAME + SETTINGS_VALUE + 4]; } b;
    memset(&b, 0, sizeof b);
    uint32_t n = s->name_size + s->value_size, shape = s->value_size | s->name_size << 16 | (uint32_t)s->type << 24;
    uint32_t bytes = entry_size(shape), here = *at;
    memcpy(b.data, s->name, s->name_size);
    if (s->value_size) memcpy(b.data + s->name_size, s->value, s->value_size);
    b.e.shape = shape;
    b.e.checksum = checksum(shape, b.data, n);
    if (!blank(a, here, bytes)) return false;
    *at += bytes;
    return hal_saved_write(a, here, &b.e.shape, 4) && hal_saved_write(a, here + 8, b.data, bytes - 8) && hal_saved_write(a, here + 4, &b.e.checksum, 4);
}

static bool write_header(int a, uint32_t sequence)
{
    Header h = {sequence, ~sequence, MAGIC};
    return blank(a, 0, sizeof h) && hal_saved_write(a, 0, &h, 8) && hal_saved_write(a, 8, &h.magic, 4);
}
static bool has_header(int a, uint32_t *sequence)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size);
    if (!p) return false;
    *sequence = word_at(p);
    return word_at(p + 8) == MAGIC && word_at(p + 4) == ~*sequence;
}

/* Is there no later one of the same name? */
static bool is_last(int a, uint32_t after, const Setting *s)
{
    Setting t;
    bool good;
    while (next_entry(a, &after, &t, &good))
        if (good && t.name_size == s->name_size && !memcmp(t.name, s->name, s->name_size)) return false;
    return true;
}

/* Also answers how many bytes are taken by what does not count any more. */
static uint32_t find_end(void)
{
    Setting s;
    bool good;
    uint32_t old = 0;
    end = sizeof(Header);
    for (uint32_t at = end; next_entry(area, &end, &s, &good); at = end)
        if (!good || !s.type || !is_last(area, end, &s)) old += end - at;
    return old;
}

/* Copy what counts to the other area. */
static void move(void)
{
    int to = !area;
    uint32_t size, sequence = 0, at = sizeof(Header), new_end = sizeof(Header);
    start_of(to, &size);
    if (!blank(to, 0, size) && !hal_saved_erase(to)) return;
    Setting s;
    bool good;
    while (next_entry(area, &at, &s, &good))
        if (good && s.type && is_last(area, at, &s) && !append(to, &new_end, &s)) return;
    has_header(area, &sequence);
    if (!write_header(to, sequence + 1)) return;
    area = to;
    end = new_end;
}

void settings_start(void)
{
    uint32_t s0 = 0, s1 = 0, size;
    area = -1;
    if (!start_of(0, &size)) return;
    bool h0 = has_header(0, &s0), h1 = has_header(1, &s1);
    if (!h0 && !h1) { /* never used, or not for this */
        if (!blank(0, 0, size)) hal_saved_erase(0);
        return;
    }
    area = h0 && h1 ? (int32_t)(s1 - s0) > 0 : h1;
    uint32_t old = find_end();
    if (end == size || (end > size / 2 && old >= size / 8)) move();
}

bool settings_get(const void *name, size_t n, Setting *found)
{
    if (area < 0) return false;
    uint32_t at = sizeof(Header);
    Setting s;
    bool good;
    found->type = 0;
    while (next_entry(area, &at, &s, &good))
        if (good && s.name_size == n && !memcmp(s.name, name, n)) *found = s;
    return found->type != 0;
}

bool settings_at(uint32_t index, Setting *s)
{
    if (area < 0) return false;
    uint32_t at = sizeof(Header);
    bool good;
    while (next_entry(area, &at, s, &good))
        if (good && s->type && is_last(area, at, s) && !index--) return true;
    return false;
}

const char *settings_put(const void *name, size_t n, uint8_t type, const void *value, size_t size)
{
    uint32_t bytes;
    Setting old;
    if (!start_of(0, &bytes)) return "this board cannot save settings yet";
    if (!n || n > SETTINGS_NAME) return "the name must have 1 to 63 characters";
    if (size > SETTINGS_VALUE) return "a setting can have at most 512 bytes";
    bool is_there = settings_get(name, n, &old);
    if (type ? is_there && old.type == type && old.value_size == size && !memcmp(old.value, value, size) : !is_there) return NULL; /* as it is */
    if (area < 0) {
        if (!write_header(0, 1)) return "the flash does not take it; restart the board";
        area = 0;
        end = sizeof(Header);
    }
    Setting s = {.name = name, .value = value, .name_size = (uint32_t)n, .value_size = (uint32_t)size, .type = type};
    uint32_t shape = s.value_size | s.name_size << 16;
    if (end > bytes || entry_size(shape) > bytes - end) return "there is no room for more settings; restart the board";
    return append(area, &end, &s) ? NULL : "the flash does not take it; restart the board";
}
