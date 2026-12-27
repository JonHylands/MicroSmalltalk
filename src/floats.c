/* Floats: arithmetic, printing and reading.
 *
 * They live in the oop, like SmallIntegers: a 32-bit IEEE float without its last
 * two bits, so 22 significant bits. Results are rounded to that. There are no
 * infinities, NaNs or negative zeros; what would be one is an error, or 0.0. */
#include "vm.h"

#include <math.h>
#include <string.h>

/* False if the result is too large, or not a number, or a division by zero. At
 * least one of the two is a Float, and the other a number. */
bool float_op(SpecialSelector op, oop a, oop b, oop *result)
{
    if (op >= SP_LT && op <= SP_IDENT) {
        /* A float has not enough bits for all integers. */
        double x = is_int(a) ? oop_int(a) : (double)float_value(a), y = is_int(b) ? oop_int(b) : (double)float_value(b);
        bool yes = op == SP_LT ? x < y : op == SP_GT ? x > y : op == SP_LE ? x <= y : op == SP_GE ? x >= y : op == SP_NE ? x != y : op == SP_EQ ? x == y : a == b;
        *result = bool_oop(yes);
        return true;
    }
    float x = is_int(a) ? (float)oop_int(a) : float_value(a), y = is_int(b) ? (float)oop_int(b) : float_value(b);
    switch (op) {
    case SP_ADD: return float_oop(x + y, result);
    case SP_SUB: return float_oop(x - y, result);
    case SP_MUL: return float_oop(x * y, result);
    case SP_FLOORDIV:
        if (y == 0) return false;
        return float_to_int(floorf(x / y), result);
    case SP_FLOORMOD: {
        if (y == 0) return false;
        float r = fmodf(x, y);
        if (r != 0 && (r < 0) != (y < 0)) r += y;
        return float_oop(r, result);
    }
    default: return false;
    }
}

bool float_to_int(float v, oop *result) /* v has no fraction */
{
    if (!(v >= -1073741824.0f && v < 1073741824.0f)) return false;
    *result = int_oop((int32_t)v);
    return true;
}

/* ---- Text --------------------------------------------------------------- */

static double power_of_ten(int n)
{
    double p = 1, x = 10;
    for (; n > 0; n >>= 1, x *= x) if (n & 1) p *= x;
    return p;
}
static double scaled(double v, int by) { return by < 0 ? v / power_of_ten(-by) : v * power_of_ten(by); }

static char *digits(char *to, uint64_t v, uint32_t least) /* at least so many, with zeros in front */
{
    char d[24];
    uint32_t n = 0;
    while (v || n < least) { d[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) *to++ = d[--n];
    return to;
}

/* The shortest text that reads back as the same Float. */
void float_print(oop o, char *to)
{
    double v = float_value(o);
    if (v < 0) { *to++ = '-'; v = -v; }
    if (v == 0) { strcpy(to, "0.0"); return; }
    int e = (int)floor(log10(v)), k = 0; /* v is about n / 10^k */
    uint64_t n = 0;
    for (int p = 1; p <= 9; p++) {
        oop back;
        k = p - 1 - e;
        n = (uint64_t)(scaled(v, k) + 0.5);
        if (float_oop((float)scaled((double)n, -k), &back) && float_value(back) == (float)v) break;
    }
    while (n % 10 == 0) { n /= 10; k--; }
    char d[24];
    int len = (int)(digits(d, n, 1) - d), point = len - k; /* digits before the point */
    if (point > -4 && point <= 10) {
        if (point <= 0) {
            *to++ = '0'; *to++ = '.';
            for (int i = point; i < 0; i++) *to++ = '0';
            memcpy(to, d, (size_t)len);
            to += len;
        } else {
            for (int i = 0; i < len || i <= point; i++) {
                if (i == point) *to++ = '.';
                *to++ = i < len ? d[i] : '0';
            }
        }
    } else {
        *to++ = d[0]; *to++ = '.';
        if (len == 1) *to++ = '0';
        memcpy(to, d + 1, (size_t)len - 1);
        to += len - 1;
        *to++ = 'e';
        if (point < 1) *to++ = '-';
        to = digits(to, (uint64_t)(point < 1 ? 1 - point : point - 1), 1);
    }
    *to = 0;
}

/* With this many digits after the point, 0 to 9. False if it is too large for that. */
bool float_print_places(double v, uint32_t places, char *to)
{
    double s = scaled(v < 0 ? -v : v, (int)places) + 0.5;
    if (s >= 1e18) return false;
    uint64_t n = (uint64_t)s, unit = (uint64_t)power_of_ten((int)places);
    if (v < 0 && n) *to++ = '-';
    to = digits(to, n / unit, 1);
    if (places) {
        *to++ = '.';
        to = digits(to, n % unit, places);
    }
    *to = 0;
    return true;
}

static bool digit(const char *s, size_t n, size_t i) { return i < n && s[i] >= '0' && s[i] <= '9'; }

/* Reads digits, perhaps with a point or an exponent; a sign is for the caller.
 * Answers how many characters that was. *result is OOP_NONE if it is too large. */
size_t float_read(const char *s, size_t n, bool negative, oop *result)
{
    uint64_t m = 0;
    int e = 0;
    size_t i = 0;
    *result = OOP_NONE;
    for (bool point = false;; i++) {
        if (!point && i && i + 1 < n && s[i] == '.' && digit(s, n, i + 1)) { point = true; continue; }
        if (!digit(s, n, i)) break;
        if (m < 100000000000000000u) { m = m * 10 + (uint64_t)(s[i] - '0'); e -= point; }
        else e += !point;
    }
    if (i && i < n && s[i] == 'e' && (digit(s, n, i + 1) || (i + 1 < n && s[i + 1] == '-' && digit(s, n, i + 2)))) {
        bool minus = s[++i] == '-';
        int x = 0;
        for (i += minus; digit(s, n, i); i++) if (x < 1000) x = x * 10 + s[i] - '0';
        e += minus ? -x : x;
    }
    while (m && m % 10 == 0) { m /= 10; e++; } /* 1.50 is 1.5 */
    double v = !m || e < -80 ? 0 : e > 60 ? 1e60 : scaled((double)m, e);
    if (v < 1e39) float_oop((float)(negative ? -v : v), result);
    return i;
}
