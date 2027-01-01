/* Drawing on a canvas: an Array with a ByteArray, the width and the height. A pixel is
 * 16 bits, red in the upper 5, green in 6, blue in 5, with the high byte first, as displays
 * want it. Colors come as 16rRRGGBB, or as an Array with that and how much it covers in
 * percent. What is outside of the canvas is left out.
 * A pixel's middle is at a whole number, and edges are smoothed over one pixel. */
#include "prims.h"
#pragma GCC diagnostic push
#include "third_party/tjpgd.h"
#pragma GCC diagnostic pop

#include <math.h>
#include <string.h>

typedef struct { uint8_t *pixels; int32_t width, height; } Canvas;
typedef struct { uint32_t r, g, b, cover; uint8_t high, low; } Color; /* cover is 0 to 256 */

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
    c->cover = 256;
    if (class_of(vm, o) == vm->cls[C_Array] && om_size(vm, o) == 2) {
        oop percent = om_get(vm, o, 1);
        if (!is_int(percent) || oop_int(percent) < 0 || oop_int(percent) > 100) FAIL("a color covers 0 to 100 percent");
        c->cover = (uint32_t)(oop_int(percent) * 256 + 50) / 100;
        o = om_get(vm, o, 0);
    }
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
    if (c->cover < 256) cover = cover * c->cover >> 8;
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
    if (color->cover < 256) {
        for (int32_t x = from; x <= to; x++, p += 2) blend(p, color, 256);
        return;
    }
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

/* A disk, a ring or a part of one. Angles are degrees, clockwise from the top. With round ends
 * a part goes on for half the width of the ring at both. */
PRIM_DRAW(p_drawRing) /* canvas, {x. y. outer radius. inner radius. first angle. degrees. 1 for round ends}, color */
{
    Canvas c;
    Color color;
    float v[7];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 7) || !color_arg(vm, args[3], &color)) return false;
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
    float middle = (outer + (inner > 0 ? inner : 0)) / 2, end = (outer - (inner > 0 ? inner : 0)) / 2 + 0.5f;
    bool round = v[6] > 0;
    float reach = outer + 0.5f, reach2 = reach * reach, full2 = outer > 0.5f ? (outer - 0.5f) * (outer - 0.5f) : -1;
    float hole = inner - 0.5f, hole2 = hole > 0 ? hole * hole : -1, rim2 = inner >= 0 ? (inner + 0.5f) * (inner + 0.5f) : -1;
    /* The box around a part: its corners, and where it goes through the top, right, bottom or left. */
    float west = -reach, east = reach, north = -reach, south = reach;
    if (!whole) {
        float in = inner > 0 ? inner : 0, more = round ? end + 1 : 1.5f;
        west = fminf(fminf(ax * outer, bx * outer), fminf(ax * in, bx * in));
        east = fmaxf(fmaxf(ax * outer, bx * outer), fmaxf(ax * in, bx * in));
        north = fminf(fminf(ay * outer, by * outer), fminf(ay * in, by * in));
        south = fmaxf(fmaxf(ay * outer, by * outer), fmaxf(ay * in, by * in));
        float start = fmodf(fmodf(v[4], 360) + 360, 360);
        for (int k = 0; k < 8; k++) {
            if ((float)k * 90 < start || (float)k * 90 > start + degrees) continue;
            if (k % 4 == 0) north = -outer;
            if (k % 4 == 1) east = outer;
            if (k % 4 == 2) south = outer;
            if (k % 4 == 3) west = -outer;
        }
        west -= more;
        east += more;
        north -= more;
        south += more;
    }
    int32_t top = clip(ceilf(cy + fmaxf(north, -reach)), 0, c.height), bottom = clip(floorf(cy + fminf(south, reach)), -1, c.height - 1);
    for (int32_t y = top; y <= bottom; y++) {
        float py = (float)y - cy, rest = reach2 - py * py;
        if (rest < 0) continue;
        float half = sqrtf(rest), gap = hole2 - py * py > 0 ? sqrtf(hole2 - py * py) : -1;
        int32_t first = clip(ceilf(cx + fmaxf(west, -half)), 0, c.width), last = clip(floorf(cx + fminf(east, half)), -1, c.width - 1);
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
                if (round && part < cover) {
                    float qx = px - ax * middle, qy = py - ay * middle, rx = px - bx * middle, ry = py - by * middle;
                    float near = fminf(qx * qx + qy * qy, rx * rx + ry * ry);
                    if (near < end * end) part = fmaxf(part, end - sqrtf(near));
                }
                if (part < cover) cover = part;
            }
            blend_part(c.pixels + (size_t)(y * c.width + x) * 2, &color, cover);
        }
    }
    ANSWER(args[0]);
}

PRIM_DRAW(p_drawTriangle) /* canvas, {x1. y1. x2. y2. x3. y3}, color */
{
    Canvas c;
    Color color;
    float v[6], nx[3], ny[3], d[3];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 6) || !color_arg(vm, args[3], &color)) return false;
    float turn = (v[2] - v[0]) * (v[5] - v[1]) - (v[3] - v[1]) * (v[4] - v[0]);
    if (fabsf(turn) < 0.001f) ANSWER(args[0]);
    for (int i = 0; i < 3; i++) { /* how far a point is inside of each edge */
        const float *p = v + 2 * i, *q = v + 2 * ((i + 1) % 3);
        float ex = q[0] - p[0], ey = q[1] - p[1], length = sqrtf(ex * ex + ey * ey) * (turn > 0 ? 1 : -1);
        nx[i] = -ey / length;
        ny[i] = ex / length;
        d[i] = 0.5f - nx[i] * p[0] - ny[i] * p[1];
    }
    int32_t left = clip(floorf(fminf(v[0], fminf(v[2], v[4]))), 0, c.width), right = clip(ceilf(fmaxf(v[0], fmaxf(v[2], v[4]))), -1, c.width - 1);
    int32_t top = clip(floorf(fminf(v[1], fminf(v[3], v[5]))), 0, c.height), bottom = clip(ceilf(fmaxf(v[1], fmaxf(v[3], v[5]))), -1, c.height - 1);
    for (int32_t y = top; y <= bottom; y++) {
        for (int32_t x = left; x <= right; x++) {
            float cover = 1;
            for (int i = 0; i < 3; i++) cover = fminf(cover, nx[i] * (float)x + ny[i] * (float)y + d[i]);
            blend_part(c.pixels + (size_t)(y * c.width + x) * 2, &color, cover);
        }
    }
    ANSWER(args[0]);
}

/* From one color at the top to another at the bottom. 16 bits have only 32 steps of red and blue,
 * which would be visible as bands, so the pixels between two steps are mixed in a pattern. */
PRIM_DRAW(p_drawGradient) /* canvas, {x. y. width. height}, {color. color} */
{
    static const uint8_t order[8][8] = {
        {0, 32, 8, 40, 2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
        {3, 35, 11, 43, 1, 33, 9, 41}, {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}};
    static const uint8_t steps[3] = {31, 63, 31};
    Canvas c;
    float v[4];
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &c) || !numbers_arg(vm, args[2], v, 4)) return false;
    if (class_of(vm, args[3]) != vm->cls[C_Array] || om_size(vm, args[3]) != 2) FAIL("a gradient needs two colors");
    oop from = om_get(vm, args[3], 0), to = om_get(vm, args[3], 1);
    if (!is_int(from) || oop_int(from) < 0 || oop_int(from) > 0xFFFFFF || !is_int(to) || oop_int(to) < 0 || oop_int(to) > 0xFFFFFF) FAIL("a color is 0 to 16rFFFFFF");
    int32_t left = (int32_t)floorf(v[0] + 0.5f), top = (int32_t)floorf(v[1] + 0.5f), width = (int32_t)floorf(v[2] + 0.5f), height = (int32_t)floorf(v[3] + 0.5f);
    int32_t first = left < 0 ? 0 : left, last = left + width > c.width ? c.width - 1 : left + width - 1;
    for (int32_t y = top < 0 ? 0 : top; y < top + height && y < c.height && first <= last; y++) {
        /* The row is the same every 8 pixels. */
        uint8_t row[8][2];
        float part = height > 1 ? (float)(y - top) / (float)(height - 1) : 0;
        for (int x = 0; x < 8; x++) {
            uint32_t level[3];
            for (int i = 0; i < 3; i++) {
                float a = (float)(oop_int(from) >> (16 - 8 * i) & 255), b = (float)(oop_int(to) >> (16 - 8 * i) & 255);
                level[i] = (uint32_t)((a + (b - a) * part) * steps[i] / 255 + ((float)order[y & 7][x] + 0.5f) / 64);
                if (level[i] > steps[i]) level[i] = steps[i];
            }
            uint32_t pixel = level[0] << 11 | level[1] << 5 | level[2];
            row[x][0] = (uint8_t)(pixel >> 8);
            row[x][1] = (uint8_t)pixel;
        }
        uint8_t *p = c.pixels + (size_t)(y * c.width + first) * 2;
        int32_t x = first;
        for (; x <= last && x & 7; x++, p += 2) memcpy(p, row[x & 7], 2);
        for (; x + 7 <= last; x += 8, p += 16) memcpy(p, row, 16);
        for (; x <= last; x++, p += 2) memcpy(p, row[x & 7], 2);
    }
    ANSWER(args[0]);
}

typedef struct { const uint8_t *bytes; size_t size, at; Canvas canvas; int32_t x, y; } Picture;
static size_t picture_read(JDEC *decoder, uint8_t *to, size_t n)
{
    Picture *p = decoder->device;
    if (n > p->size - p->at) n = p->size - p->at;
    if (to) memcpy(to, p->bytes + p->at, n);
    p->at += n;
    return n;
}
static int picture_write(JDEC *decoder, void *pixels, JRECT *r)
{
    Picture *p = decoder->device;
    const uint8_t *from = pixels;
    for (int32_t y = p->y + r->top; y <= p->y + r->bottom; y++) {
        for (int32_t x = p->x + r->left; x <= p->x + r->right; x++, from += 3) {
            if (x < 0 || y < 0 || x >= p->canvas.width || y >= p->canvas.height) continue;
            uint8_t *to = p->canvas.pixels + (size_t)(y * p->canvas.width + x) * 2;
            to[0] = (uint8_t)((from[0] & 0xF8) | from[1] >> 5);
            to[1] = (uint8_t)((from[1] & 0x1C) << 3 | from[2] >> 3);
        }
    }
    return 1;
}
PRIM_DRAW(p_drawJpeg) /* canvas, {x. y}, bytes, a ByteArray to work in */
{
    Picture p;
    float v[2];
    if (!is_obj(args[3]) || om_format(vm, args[3]) != FMT_BYTES || !is_obj(args[4]) || om_format(vm, args[4]) != FMT_BYTES) FAIL("expected a ByteArray");
    om_unshare(vm, args[4]);
    if (!drawable(vm, args[1]) || !canvas_arg(vm, args[1], &p.canvas) || !numbers_arg(vm, args[2], v, 2)) return false;
    p.bytes = om_bytes(vm, args[3]);
    p.size = om_size(vm, args[3]);
    p.at = 0;
    p.x = (int32_t)floorf(v[0] + 0.5f);
    p.y = (int32_t)floorf(v[1] + 0.5f);
    JDEC decoder;
    JRESULT r = jd_prepare(&decoder, picture_read, om_bytes(vm, args[4]), om_size(vm, args[4]), &p);
    if (r == JDR_OK) r = jd_decomp(&decoder, picture_write, 0);
    if (r == JDR_MEM1 || r == JDR_MEM2) FAIL("a JPEG picture needs more room to work in");
    if (r == JDR_FMT3) FAIL("this kind of JPEG picture is not supported; it has to be baseline");
    if (r != JDR_OK) FAIL("this is not a JPEG picture, or it is damaged");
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
