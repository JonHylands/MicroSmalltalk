/* Named values and files that a program saves in flash.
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
#define IS_FILE 0x80     /* in the type. The other bits are 0 if this entry removes it */
#define FOR_REMOVALS 256 /* bytes kept free, to be able to remove something when it is full */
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
static bool next_entry(int a, uint32_t *at, Setting *s)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size);
    if (*at + sizeof(Entry) > size) { *at = size; return false; }
    uint32_t shape = word_at(p + *at);
    if (shape == FREE) return false;
    uint32_t n = shape >> 16 & 0xFF, v = shape & 0xFFFF;
    bool file = shape >> 24 & IS_FILE;
    if (!n || n > SETTINGS_NAME || (!file && v > SETTINGS_VALUE) || entry_size(shape) > size - *at) { *at = size; return false; }
    const uint8_t *data = p + *at + sizeof(Entry);
    *s = (Setting){.name = data, .value = data + n, .name_size = n, .value_size = v, .type = (uint8_t)(shape >> 24)};
    *at += entry_size(shape);
    return true;
}
/* Entries of which writing was interrupted stay behind, with a wrong checksum.
 * Reading a long one takes a while, so this is only asked when it matters. */
static bool is_good(const Setting *s)
{
    uint32_t shape = s->value_size | s->name_size << 16 | (uint32_t)s->type << 24;
    return word_at(s->name - 4) == checksum(shape, s->name, s->name_size + s->value_size);
}
static bool is_removal(const Setting *s) { return !(s->type & ~IS_FILE); }
static bool same_name(const Setting *s, const void *name, size_t n, uint8_t kind)
{
    return s->name_size == n && (s->type & IS_FILE) == kind && !memcmp(s->name, name, n);
}

static bool blank(int a, uint32_t from, uint32_t n)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size);
    if (from > size || n > size - from) return false;
    for (uint32_t i = 0; i < n; i++) if (p[from + i] != 0xFF) return false;
    return true;
}

/* Write bytes to anywhere. The others in those words stay as they are. */
static bool write_bytes(int a, uint32_t at, const uint8_t *from, uint32_t n)
{
    uint32_t words[16], size;
    const uint8_t *p = start_of(a, &size);
    while (n) {
        uint32_t skip = at % 4, now = sizeof words - skip;
        if (now > n) now = n;
        uint32_t bytes = (skip + now + 3) / 4 * 4;
        memcpy(words, p + at - skip, bytes);
        memcpy((uint8_t *)words + skip, from, now);
        if (!hal_saved_write(a, at - skip, words, bytes)) return false;
        at += now;
        from += now;
        n -= now;
    }
    return true;
}

/* An entry without its value and checksum, which makes it one that does not
 * count yet. *at moves on behind it. */
static bool begin(int a, uint32_t *at, const Setting *s)
{
    uint32_t shape = s->value_size | s->name_size << 16 | (uint32_t)s->type << 24, here = *at;
    if (!blank(a, here, entry_size(shape))) return false;
    *at += entry_size(shape);
    return hal_saved_write(a, here, &shape, 4) && write_bytes(a, here + sizeof(Entry), s->name, s->name_size);
}
/* Its value is there: let it count, if all of it arrived. */
static bool finish(int a, uint32_t here, const void *value)
{
    uint32_t size;
    const uint8_t *p = start_of(a, &size) + here;
    uint32_t shape = word_at(p), n = shape >> 16 & 0xFF, v = shape & 0xFFFF;
    if (v && memcmp(p + sizeof(Entry) + n, value, v)) return false;
    uint32_t sum = checksum(shape, p + sizeof(Entry), n + v);
    return hal_saved_write(a, here + 4, &sum, 4);
}
static bool append(int a, uint32_t *at, const Setting *s)
{
    uint32_t here = *at;
    return begin(a, at, s) && write_bytes(a, here + sizeof(Entry) + s->name_size, s->value, s->value_size) && finish(a, here, s->value);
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
    while (next_entry(a, &after, &t))
        if (same_name(&t, s->name, s->name_size, s->type & IS_FILE) && is_good(&t)) return false;
    return true;
}

/* Finds the end of the entries. Answers how many bytes are taken by what does
 * not count any more. */
static uint32_t find_end(void)
{
    Setting s;
    uint32_t old = 0;
    end = sizeof(Header);
    for (uint32_t at = end; next_entry(area, &end, &s); at = end)
        if (is_removal(&s) || !is_last(area, end, &s) || !is_good(&s)) old += end - at;
    return old;
}
/* Would the next start make room? */
static bool worth_moving(uint32_t old, uint32_t size) { return end == size || (end > size / 2 && old >= size / 8); }

/* Copy what counts to the other area. */
static void move(void)
{
    int to = !area;
    uint32_t size, sequence = 0, at = sizeof(Header), new_end = sizeof(Header);
    start_of(to, &size);
    if (!blank(to, 0, size) && !hal_saved_erase(to)) return;
    Setting s;
    while (next_entry(area, &at, &s))
        if (!is_removal(&s) && is_last(area, at, &s) && is_good(&s) && !append(to, &new_end, &s)) return;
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
    if (worth_moving(find_end(), size)) move();
}

static bool get(const void *name, size_t n, uint8_t kind, Setting *found)
{
    if (area < 0) return false;
    for (uint32_t before = end;;) {
        uint32_t at = sizeof(Header), here = 0;
        Setting s;
        for (uint32_t start = at; at < before && next_entry(area, &at, &s); start = at)
            if (same_name(&s, name, n, kind)) { *found = s; here = start; }
        if (!here) return false;
        if (is_good(found)) return !is_removal(found);
        before = here; /* the one before that, then */
    }
}
bool settings_get(const void *name, size_t n, Setting *found) { return get(name, n, 0, found); }
bool file_get(const void *name, size_t n, Setting *found) { return get(name, n, IS_FILE, found); }

static bool at_index(uint32_t index, uint8_t kind, Setting *s)
{
    if (area < 0) return false;
    uint32_t at = sizeof(Header);
    while (next_entry(area, &at, s))
        if ((s->type & IS_FILE) == kind && !is_removal(s) && is_last(area, at, s) && is_good(s) && !index--) return true;
    return false;
}
bool settings_at(uint32_t index, Setting *s) { return at_index(index, 0, s); }
bool file_at(uint32_t index, Setting *s) { return at_index(index, IS_FILE, s); }

#define NOT_TAKEN "the flash does not take it; restart the board"

/* Get ready for an entry of this size. */
static const char *make_ready(size_t name_size, size_t value_size, bool removal)
{
    uint32_t size;
    if (area < 0) {
        if (!write_header(0, 1)) return NOT_TAKEN;
        area = 0;
        end = sizeof(Header);
    }
    start_of(area, &size);
    uint32_t need = entry_size((uint32_t)(value_size | name_size << 16)) + (removal ? 0 : FOR_REMOVALS);
    if (end <= size && need <= size - end) return NULL;
    uint32_t was = end, old = find_end();
    end = was;
    if (worth_moving(old, size) && (end == size || end - old + need <= size)) return "there is no room until the board restarts, which clears out what is old";
    return "there is no room: remove something, and restart the board";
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
    const char *error = make_ready(n, size, !type);
    if (error) return error;
    Setting s = {.name = name, .value = value, .name_size = (uint32_t)n, .value_size = (uint32_t)size, .type = type};
    return append(area, &end, &s) ? NULL : NOT_TAKEN;
}

const char *file_begin(const void *name, size_t n, const void *data, size_t size, uint32_t *handle)
{
    uint32_t bytes;
    Setting old;
    *handle = 0;
    if (!start_of(0, &bytes)) return "this board cannot save files yet";
    if (!n || n > SETTINGS_NAME) return "the name must have 1 to 63 characters";
    if (size > FILE_LIMIT) return "a file can have at most 65535 bytes";
    if (data && file_get(name, n, &old) && old.value_size == size && !memcmp(old.value, data, size)) return NULL;
    const char *error = make_ready(n, size, false);
    if (error) return error;
    Setting s = {.name = name, .name_size = (uint32_t)n, .value_size = (uint32_t)size, .type = IS_FILE | 1};
    uint32_t here = end;
    if (!begin(area, &end, &s)) return NOT_TAKEN;
    *handle = here;
    return NULL;
}

bool file_unfinished(uint32_t handle, Setting *s)
{
    if (area < 0) return false;
    uint32_t here = sizeof(Header);
    while (here < handle && next_entry(area, &here, s)) {}
    return here == handle && next_entry(area, &here, s) && s->type & IS_FILE && word_at(s->name - 4) == FREE;
}
#define NOT_BEGUN "there is no such file being written"

const char *file_piece(uint32_t handle, uint32_t at, const void *data, size_t n)
{
    Setting s;
    if (!file_unfinished(handle, &s) || at > s.value_size || n > s.value_size - at) return NOT_BEGUN;
    return write_bytes(area, handle + (uint32_t)sizeof(Entry) + s.name_size + at, data, (uint32_t)n) ? NULL : NOT_TAKEN;
}
const char *file_finish(uint32_t handle)
{
    Setting s;
    if (!file_unfinished(handle, &s)) return NOT_BEGUN;
    return finish(area, handle, s.value) ? NULL : NOT_TAKEN;
}

const char *file_continue(uint32_t handle, const void *data, size_t size, uint32_t *at)
{
    Setting s;
    if (!file_unfinished(handle, &s) || s.value_size != size || *at > size) return NOT_BEGUN;
    size_t piece = size - *at < FILE_PIECE ? size - *at : FILE_PIECE;
    const char *error = file_piece(handle, *at, (const uint8_t *)data + *at, piece);
    if (error) return error;
    *at += (uint32_t)piece;
    return *at < size || finish(area, handle, data) ? NULL : NOT_TAKEN;
}

const char *file_remove(const void *name, size_t n)
{
    Setting s;
    if (!file_get(name, n, &s)) return NULL;
    const char *error = make_ready(n, 0, true);
    if (error) return error;
    s = (Setting){.name = name, .name_size = (uint32_t)n, .type = IS_FILE};
    return append(area, &end, &s) ? NULL : NOT_TAKEN;
}
