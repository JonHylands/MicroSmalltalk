/* Drawing on a canvas: an Array with a ByteArray, the width and the height. A pixel is
 * 16 bits, red in the upper 5, green in 6, blue in 5, with the high byte first, as displays
 * want it. Colors come as 16rRRGGBB. What is outside of the canvas is left out.
 * A pixel's middle is at a whole number, and edges are smoothed over one pixel. */
#include "prims.h"

#include <math.h>
#include <string.h>

typedef struct { uint8_t *pixels; int32_t width, height; } Canvas;
typedef struct { uint32_t r, g, b; uint8_t high, low; } Color;

#define FAR 100000 /* keeps the arithmetic within bounds */

static bool canvas_arg(VM *vm, oop o, Canvas *c)
{
    if (class_of(vm, o) != vm->cls[C_Array] || om_size(vm, o) != 3) FAIL("this is not a canvas");
    oop pixels = om_get(vm, o, 0), width = om_get(vm, o, 1), height = om_get(vm, o, 2);
    if (!is_obj(pixels) || om_format(vm, pixels) != FMT_BYTES || !is_int(width) || !is_int(height)) FAIL("this is not a canvas");
    c->width = oop_int(width);
    c->height = oop_int(height);
    if (c->width < 1 || c->height < 1 || c->width > 4096 || c->height > 4096 || om_size(vm, pixels) != (uint32_t)(c->width * c->height * 2)) FAIL("this is not a canvas");
    c->pixels = om_bytes(vm, pixels);
    return true;
}
/* Before canvas_arg, since the pixels may still be in flash, or shared. */
static bool drawable(VM *vm, oop o)
{
    if (class_of(vm, o) != vm->cls[C_Array] || om_size(vm, o) != 3 || !is_obj(om_get(vm, o, 0))) FAIL("this is not a canvas");
    om_unshare(vm, om_get(vm, o, 0));
    return true;
}
static bool color_arg(VM *vm, oop o, Color *c)
{
    if (!is_int(o) || oop_int(o) < 0 || oop_int(o) > 0xFFFFFF) FAIL("a color is 0 to 16rFFFFFF");
    uint32_t v = (uint32_t)oop_int(o);
    c->r = v >> 19;
    c->g = v >> 10 & 63;
    c->b = v >> 3 & 31;
    c->high = (uint8_t)(c->r << 3 | c->g >> 3);
    c->low = (uint8_t)(c->g << 5 | c->b);
    return true;
}
/* n numbers from an Array, which may be Floats */
static bool numbers_arg(VM *vm, oop o, float *v, uint32_t n)
{
    if (class_of(vm, o) != vm->cls[C_Array] || om_size(vm, o) != n) FAIL("this shape needs other numbers");
    for (uint32_t i = 0; i < n; i++) {
        oop x = om_get(vm, o, i);
        if (!is_number(x)) FAIL("expected numbers");
        v[i] = is_int(x) ? (float)oop_int(x) : float_value(x);
        if (!(v[i] >= -FAR && v[i] <= FAR)) FAIL("this is too far away");
    }
    return true;
}

static inline void blend(uint8_t *p, const Color *c, uint32_t cover) /* 0 to 256 */
{
    if (cover >= 256) {
        p[0] = c->high;
        p[1] = c->low;
        return;
    }
    uint32_t old = (uint32_t)(p[0] << 8 | p[1]), rest = 256 - cover;
    uint32_t r = (c->r * cover + (old >> 11) * rest + 128) >> 8;
    uint32_t g = (c->g * cover + (old >> 5 & 63) * rest + 128) >> 8;
    uint32_t b = (c->b * cover + (old & 31) * rest + 128) >> 8;
    old = r << 11 | g << 5 | b;
    p[0] = (uint8_t)(old >> 8);
    p[1] = (uint8_t)old;
}
static inline void blend_part(uint8_t *p, const Color *c, float cover)
{
    if (cover > 0) blend(p, c, cover >= 1 ? 256 : (uint32_t)(cover * 256));
}
static void span(const Canvas *c, int32_t y, int32_t from, int32_t to, const Color *color) /* both included */
{
    if (y < 0 || y >= c->height) return;
    if (from < 0) from = 0;
    if (to >= c->width) to = c->width - 1;
    uint8_t *p = c->pixels + (size_t)(y * c->width + from) * 2;
    for (int32_t x = from; x <= to; x++, p += 2) {
        p[0] = color->high;
        p[1] = color->low;
    }
}
static int32_t clip(float v, int32_t low, int32_t high) { return v <= (float)low ? low : v >= (float)high ? high : (int32_t)v; }

PRIM_DRAW(p_drawRectangle) /* canvas, {x. y. width. height}, color */
{
    Canvas c;
    Color color;
    float v[4];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 4) || !color_arg(vm, args[3], &color)) return false;
    int32_t left = (int32_t)floorf(v[0] + 0.5f), top = (int32_t)floorf(v[1] + 0.5f);
    int32_t right = (int32_t)floorf(v[0] + v[2] + 0.5f) - 1, bottom = (int32_t)floorf(v[1] + v[3] + 0.5f) - 1;
    if (top < 0) top = 0;
    if (bottom >= c.height) bottom = c.height - 1;
    for (int32_t y = top; y <= bottom; y++) span(&c, y, left, right, &color);
    ANSWER(args[0]);
}

/* A line with round ends: all that is no farther than half its thickness from it. */
PRIM_DRAW(p_drawLine) /* canvas, {x1. y1. x2. y2. thickness}, color */
{
    Canvas c;
    Color color;
    float v[5];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 5) || !color_arg(vm, args[3], &color)) return false;
    if (v[4] <= 0) ANSWER(args[0]);
    float x1 = v[0], y1 = v[1], dx = v[2] - x1, dy = v[3] - y1, radius = v[4] / 2, reach = radius + 0.5f, square = dx * dx + dy * dy;
    float length = sqrtf(square), inside = radius > 0.5f ? (radius - 0.5f) * (radius - 0.5f) : -1;
    int32_t top = clip(floorf(fminf(y1, v[3]) - reach), 0, c.height), bottom = clip(ceilf(fmaxf(y1, v[3]) + reach), -1, c.height - 1);
    for (int32_t y = top; y <= bottom; y++) {
        /* Where the row can meet the line at all */
        float from = fminf(x1, v[2]) - reach, to = fmaxf(x1, v[2]) + reach;
        if (fabsf(dy) > 0.01f) {
            float middle = x1 + ((float)y - y1) * dx / dy, half = reach * length / fabsf(dy) + 1;
            /* Beyond an end it is the round end that counts. */
            float t = ((float)y - y1) / dy;
            if (t >= 0 && t <= 1) {
                from = fmaxf(from, middle - half);
                to = fminf(to, middle + half);
            }
        }
        int32_t first = clip(floorf(from), 0, c.width), last = clip(ceilf(to), -1, c.width - 1);
        uint8_t *p = c.pixels + (size_t)(y * c.width + first) * 2;
        for (int32_t x = first; x <= last; x++, p += 2) {
            float px = (float)x - x1, py = (float)y - y1, t = square > 0 ? (px * dx + py * dy) / square : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            px -= t * dx;
            py -= t * dy;
            float d = px * px + py * py;
            if (d <= inside) blend(p, &color, 256);
            else if (d < reach * reach) blend_part(p, &color, reach - sqrtf(d));
        }
    }
    ANSWER(args[0]);
}

/* A disk, a ring or a part of one. Angles are degrees, clockwise from the top. */
PRIM_DRAW(p_drawRing) /* canvas, {x. y. outer radius. inner radius. first angle. degrees}, color */
{
    Canvas c;
    Color color;
    float v[6];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 6) || !color_arg(vm, args[3], &color)) return false;
    float cx = v[0], cy = v[1], outer = v[2], inner = v[3] > 0 ? v[3] : -1, degrees = v[5];
    if (degrees < 0) {
        v[4] += degrees;
        degrees = -degrees;
    }
    if (outer <= 0 || !(degrees > 0)) ANSWER(args[0]);
    bool whole = degrees >= 360;
    /* The unit vectors along both edges */
    const float radian = 3.14159265f / 180;
    float a = fmodf(v[4], 360) * radian, b = a + degrees * radian;
    float ax = sinf(a), ay = -cosf(a), bx = sinf(b), by = -cosf(b);
    float reach = outer + 0.5f, reach2 = reach * reach, full2 = outer > 0.5f ? (outer - 0.5f) * (outer - 0.5f) : -1;
    float hole = inner - 0.5f, hole2 = hole > 0 ? hole * hole : -1, rim2 = inner >= 0 ? (inner + 0.5f) * (inner + 0.5f) : -1;
    int32_t top = clip(ceilf(cy - reach), 0, c.height), bottom = clip(floorf(cy + reach), -1, c.height - 1);
    for (int32_t y = top; y <= bottom; y++) {
        float py = (float)y - cy, rest = reach2 - py * py;
        if (rest < 0) continue;
        float half = sqrtf(rest), gap = hole2 - py * py > 0 ? sqrtf(hole2 - py * py) : -1;
        int32_t first = clip(ceilf(cx - half), 0, c.width), last = clip(floorf(cx + half), -1, c.width - 1);
        /* A disk is full between its edges. */
        for (int32_t x = first; x <= last; x++) {
            float px = (float)x - cx, d2 = px * px + py * py, cover = 1;
            if (gap >= 0 && px > -gap && px < gap) { /* skip the hole */
                x = clip(floorf(cx + gap), x, c.width);
                continue;
            }
            if (d2 > full2) cover = reach - sqrtf(d2);
            if (d2 < rim2) {
                float in = sqrtf(d2) - inner + 0.5f;
                if (in < cover) cover = in;
            }
            if (!whole) {
                float from = ax * py - ay * px + 0.5f, to = by * px - bx * py + 0.5f; /* how far past the first edge, and before the second */
                float part = degrees <= 180 ? fminf(from, to) : fmaxf(from, to);
                if (part < cover) cover = part;
            }
            blend_part(c.pixels + (size_t)(y * c.width + x) * 2, &color, cover);
        }
    }
    ANSWER(args[0]);
}

/* A font is a ByteArray: height, first character, count; then 8 bytes for each: advance, left, top, width
 * and height of its picture, and where that begins, in 3 bytes, the high one first. The pictures have 4 bits for
 * each pixel, rows begin with a new byte. left is signed. */
#define FONT_HEAD 3
#define GLYPH 8
static bool font_arg(VM *vm, oop o, const uint8_t **font, uint32_t *size)
{
    if (!is_obj(o) || om_format(vm, o) != FMT_BYTES || om_size(vm, o) < FONT_HEAD || om_size(vm, o) < FONT_HEAD + (uint32_t)GLYPH * om_bytes(vm, o)[2]) FAIL("this is not a font");
    *font = om_bytes(vm, o);
    *size = om_size(vm, o);
    return true;
}
static const uint8_t *glyph(const uint8_t *font, uint8_t ch) /* or NULL */
{
    return ch >= font[1] && ch - font[1] < font[2] ? font + FONT_HEAD + GLYPH * (ch - font[1]) : NULL;
}
PRIM_DRAW(p_drawText) /* canvas, {x. y}, color, text, font */
{
    Canvas c;
    Color color;
    float v[2];
    const uint8_t *font;
    uint32_t size;
    if (!is_obj(args[4]) || om_format(vm, args[4]) != FMT_BYTES) FAIL("expected a String");
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 2) || !color_arg(vm, args[3], &color) || !font_arg(vm, args[5], &font, &size)) return false;
    const uint8_t *text = om_bytes(vm, args[4]);
    int32_t left = (int32_t)floorf(v[0] + 0.5f), top = (int32_t)floorf(v[1] + 0.5f);
    for (uint32_t i = 0; i < om_size(vm, args[4]) && left < c.width; i++) {
        const uint8_t *g = glyph(font, text[i]);
        if (!g) continue;
        uint32_t at = (uint32_t)(g[5] << 16 | g[6] << 8 | g[7]), row = (uint32_t)(g[3] + 1) / 2;
        if (at + row * g[4] > size) FAIL("this is not a font");
        int32_t gx = left + (int8_t)g[1], gy = top + g[2];
        for (int32_t y = 0; y < g[4]; y++, at += row) {
            if (gy + y < 0 || gy + y >= c.height) continue;
            for (int32_t x = 0; x < g[3]; x++) {
                uint32_t level = x & 1 ? font[at + (uint32_t)x / 2] & 15u : font[at + (uint32_t)x / 2] >> 4;
                if (level && gx + x >= 0 && gx + x < c.width) blend(c.pixels + (size_t)((gy + y) * c.width + gx + x) * 2, &color, (level * 256 + 7) / 15);
            }
        }
        left += g[0];
    }
    ANSWER(args[0]);
}
PRIM_DRAW(p_widthOfText) /* text, font -> pixels */
{
    const uint8_t *font;
    uint32_t size;
    int32_t width = 0;
    if (!is_obj(args[1]) || om_format(vm, args[1]) != FMT_BYTES) FAIL("expected a String");
    if (!font_arg(vm, args[2], &font, &size)) return false;
    for (uint32_t i = 0; i < om_size(vm, args[1]); i++) {
        const uint8_t *g = glyph(font, om_bytes(vm, args[1])[i]);
        if (g) width += g[0];
    }
    ANSWER(int_oop(width));
}

PRIM_DRAW(p_drawCanvas) /* canvas, {x. y. left. top. width. height}, other canvas: copy this part of the other to x, y */
{
    Canvas c, from;
    float v[6];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !canvas_arg(vm, args[3], &from) || !numbers_arg(vm, args[2], v, 6)) return false;
    int32_t n[6];
    for (int i = 0; i < 6; i++) n[i] = (int32_t)floorf(v[i] + 0.5f);
    for (int i = 0; i < 2; i++) { /* first across, then down */
        int32_t skip = n[2 + i] < 0 ? -n[2 + i] : 0;
        if (n[i] + skip < 0) skip = -n[i];
        n[i] += skip;
        n[2 + i] += skip;
        n[4 + i] -= skip;
        int32_t room = i ? c.height - n[1] : c.width - n[0], there = i ? from.height - n[3] : from.width - n[2];
        if (n[4 + i] > room) n[4 + i] = room;
        if (n[4 + i] > there) n[4 + i] = there;
        if (n[4 + i] <= 0) ANSWER(args[0]);
    }
    /* A canvas can be moved within itself. */
    bool up = n[1] > n[3];
    for (int32_t i = 0; i < n[5]; i++) {
        int32_t y = up ? n[5] - 1 - i : i;
        memmove(c.pixels + (size_t)((n[1] + y) * c.width + n[0]) * 2, from.pixels + (size_t)((n[3] + y) * from.width + n[2]) * 2, (size_t)n[4] * 2);
    }
    ANSWER(args[0]);
}
