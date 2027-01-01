/* Primitives: methods implemented in C.
 *
 * See prims.h for how they answer.
 */
#include "settings.h"
#include "hal.h"
#include "i2c.h"
#include "prims.h"
#include "table.h"

#include <math.h>
#include <string.h>

#define PRIM(name) static bool name(VM *vm, const oop *args, oop *result)

/* ---- Object ------------------------------------------------------------ */

PRIM(p_identical) { (void)vm; ANSWER(bool_oop(args[0] == args[1])); }
PRIM(p_class) { ANSWER(class_of(vm, args[0])); }
PRIM(p_identityHash) { (void)vm; ANSWER(int_oop((int32_t)(args[0] >> 2))); }
PRIM(p_printString) { ANSWER(print_string(vm, args[0])); }

static bool indexable(const VM *vm, oop o)
{
    if (!is_obj(o)) return false;
    Format f = om_format(vm, o);
    return f == FMT_POINTERS || f == FMT_BYTES;
}

/* Named instance variables come before the indexed part. */
static uint32_t named(const VM *vm, oop o)
{
    return om_format(vm, o) == FMT_POINTERS ? class_fields(vm, class_of(vm, o)) : 0;
}
static uint32_t indexed_size(const VM *vm, oop o) { return om_size(vm, o) - named(vm, o); }
static bool is_byte_array(const VM *vm, oop o)
{
    oop cls = class_of(vm, o);
    return cls == vm->cls[C_ByteArray] || (cls != vm->cls[C_String] && inherits_from(vm, cls, vm->cls[C_ByteArray]));
}

PRIM(p_size) { ANSWER(int_oop(indexable(vm, args[0]) ? (int32_t)indexed_size(vm, args[0]) : 0)); }
PRIM(p_error)
{
    if (!inherits_from(vm, class_of(vm, args[1]), vm->cls[C_String])) FAIL("argument must be a String");
    vm_error(vm, "%.*s", (int)om_size(vm, args[1]), (const char *)om_bytes(vm, args[1]));
    (void)result;
}

static bool check_index(VM *vm, const oop *args, uint32_t *i)
{
    if (!indexable(vm, args[0])) FAIL("not indexable");
    if (!is_int(args[1])) FAIL("index must be an integer");
    int32_t n = oop_int(args[1]);
    if (n < 1 || (uint32_t)n > indexed_size(vm, args[0])) FAIL("index out of bounds");
    *i = (uint32_t)n - 1 + named(vm, args[0]);
    return true;
}

PRIM(p_at)
{
    uint32_t i;
    if (!check_index(vm, args, &i)) return false;
    if (om_format(vm, args[0]) == FMT_POINTERS) ANSWER(om_get(vm, args[0], i));
    uint8_t b = om_bytes(vm, args[0])[i];
    ANSWER(is_byte_array(vm, args[0]) ? int_oop(b) : char_oop(b));
}

PRIM(p_atPut)
{
    uint32_t i;
    if (!check_index(vm, args, &i)) return false;
    oop cls = class_of(vm, args[0]), v = args[2];
    if (cls == vm->cls[C_Symbol]) FAIL("symbols cannot be modified");
    om_unshare(vm, args[0]);
    if (om_format(vm, args[0]) == FMT_POINTERS) {
        om_store(vm, args[0], i, v);
    } else if (is_byte_array(vm, args[0])) {
        if (!is_int(v) || oop_int(v) < 0 || oop_int(v) > 255) FAIL("value must be 0 to 255");
        om_bytes(vm, args[0])[i] = (uint8_t)oop_int(v);
    } else {
        if (!is_char(v) || oop_char(v) > 255) FAIL("value must be a Character");
        om_bytes(vm, args[0])[i] = (uint8_t)oop_char(v);
    }
    ANSWER(v);
}

/* start, stop, source, where to begin in that */
PRIM(p_replaceFrom)
{
    oop to = args[0], from = args[3];
    if (!indexable(vm, to) || !indexable(vm, from) || om_format(vm, to) != om_format(vm, from)) FAIL("cannot copy between these");
    if (class_of(vm, to) == vm->cls[C_Symbol]) FAIL("symbols cannot be modified");
    if (!is_int(args[1]) || !is_int(args[2]) || !is_int(args[4])) FAIL("index must be an integer");
    int64_t start = oop_int(args[1]), n = oop_int(args[2]) - start + 1, first = oop_int(args[4]);
    if (n == 0) ANSWER(to);
    if (n < 0 || start < 1 || first < 1 || start + n - 1 > indexed_size(vm, to) || first + n - 1 > indexed_size(vm, from)) FAIL("index out of bounds");
    om_unshare(vm, to);
    if (om_format(vm, to) == FMT_BYTES) {
        memmove(om_bytes(vm, to) + start - 1, om_bytes(vm, from) + first - 1, (size_t)n);
    } else {
        uint32_t t = (uint32_t)start - 1 + named(vm, to), f = (uint32_t)first - 1 + named(vm, from);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t k = to == from && f < t ? (uint32_t)n - 1 - i : i; /* they may overlap */
            om_store(vm, to, t + k, om_get(vm, from, f + k));
        }
    }
    ANSWER(to);
}
PRIM(p_sumFrom)
{
    if (!is_int(args[1]) || !is_int(args[2])) FAIL("index must be an integer");
    int64_t start = oop_int(args[1]), stop = oop_int(args[2]), sum = 0;
    if (start < 1 || stop < start - 1 || stop > om_size(vm, args[0])) FAIL("index out of bounds");
    const uint8_t *b = om_bytes(vm, args[0]);
    for (int64_t i = start - 1; i < stop; i++) sum += b[i];
    if (!int_fits(sum)) FAIL("result too large (no LargeIntegers yet)");
    ANSWER(int_oop((int32_t)sum));
}
PRIM(p_indexOfFrom)
{
    if (!is_int(args[1]) || !is_int(args[2]) || oop_int(args[2]) < 1) FAIL("index out of bounds");
    uint32_t n = om_size(vm, args[0]), start = (uint32_t)oop_int(args[2]) - 1;
    const uint8_t *b = om_bytes(vm, args[0]), *at = NULL;
    if (start < n && oop_int(args[1]) >= 0 && oop_int(args[1]) <= 255) at = memchr(b + start, oop_int(args[1]), n - start);
    ANSWER(int_oop(at ? (int32_t)(at - b) + 1 : 0));
}

/* ---- Looking inside objects --------------------------------------------- */

/* Variables of these are what the VM goes by. */
static bool relied_on(const VM *vm, oop o)
{
    return o == OOP_NIL || o == OOP_TRUE || o == OOP_FALSE || is_class(vm, o) || om_format(vm, o) == FMT_METHOD ||
           class_of(vm, o) == vm->cls[C_Symbol] || class_of(vm, o) == vm->cls[C_Process] || inherits_from(vm, class_of(vm, o), vm->cls[C_Semaphore]) ||
           o == vm->symbols || o == vm->globals || o == vm->processes || o == vm->handles || o == vm->boot_list;
}

static bool can_become(VM *vm, oop o)
{
    if (!is_obj(o)) FAIL("integers and characters cannot become something else");
    if (relied_on(vm, o)) FAIL("the system relies on this object, so it cannot become another");
    return true;
}

/* Swap what two references mean, everywhere, by swapping table entries. */
PRIM(p_become)
{
    if (!can_become(vm, args[0]) || !can_become(vm, args[1])) return false;
    om_swap(vm, args[0], args[1]);
    ANSWER(args[0]);
}

/* Named variables first, then the indexed ones that are not bytes. */
static bool check_variable(VM *vm, const oop *args, uint32_t *i)
{
    if (!is_int(args[1])) FAIL("index must be an integer");
    int32_t n = oop_int(args[1]);
    bool some = is_obj(args[0]) && (om_format(vm, args[0]) == FMT_FIXED || om_format(vm, args[0]) == FMT_POINTERS);
    if (n < 1 || !some || (uint32_t)n > om_size(vm, args[0])) FAIL("there is no instance variable with this index");
    *i = (uint32_t)n - 1;
    return true;
}

PRIM(p_instVarAt)
{
    uint32_t i;
    if (!check_variable(vm, args, &i)) return false;
    oop v = om_get(vm, args[0], i);
    ANSWER(v == OOP_NONE ? OOP_NIL : v);
}

PRIM(p_instVarAtPut)
{
    uint32_t i;
    if (!check_variable(vm, args, &i)) return false;
    oop cls = class_of(vm, args[0]);
    if (relied_on(vm, args[0]) || cls == vm->cls[C_BlockClosure] || (i == EXCEPTION_CONTEXT && inherits_from(vm, cls, vm->cls[C_Exception]))) FAIL("the system relies on the variables of this object");
    om_unshare(vm, args[0]);
    om_store(vm, args[0], i, args[2]);
    ANSWER(args[2]);
}

PRIM(p_basicSize) { return p_size(vm, args, result); }
PRIM(p_basicAt) { return p_at(vm, args, result); }
PRIM(p_basicAtPut) { return p_atPut(vm, args, result); }

/* Those that nobody refers to any more are still there until everything is collected. */
PRIM(p_allInstances)
{
    uint32_t n = 0, k = 0;
    gc_collect(vm);
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) n += class_of(vm, o) == args[0];
    oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE && k < n; o = om_next(vm, o))
        if (o != a && class_of(vm, o) == args[0]) om_store(vm, a, k++, o);
    ANSWER(a);
}

PRIM(p_allClasses)
{
    uint32_t n = 0, k = 0, size = om_size(vm, vm->globals);
    (void)args;
    oop a = OOP_NIL;
    for (int fill = 0; fill < 2; fill++) {
        if (fill) a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
        for (uint32_t i = 1; i < size; i += 2) {
            oop name = om_get(vm, vm->globals, i);
            if (name == OOP_NIL) continue;
            oop c = om_get(vm, om_get(vm, vm->globals, i + 1), ASSOC_VALUE);
            /* A class may also be in a variable of another name. */
            if (!is_class(vm, c) || class_of(vm, c) == vm->cls[C_Metaclass] || om_get(vm, c, CLASS_NAME) != name) continue;
            if (fill) om_store(vm, a, k++, c);
            else n++;
        }
    }
    ANSWER(a);
}

/* ---- Sending computed messages ----------------------------------------- */

uint32_t selector_args(const uint8_t *s, uint32_t n)
{
    uint32_t count = 0;
    if (n && s[0] && strchr("+-*/\\~<>=@%|&?,", s[0])) return 1;
    for (uint32_t i = 0; i < n; i++) count += s[i] == ':';
    return count;
}

/* The receiver and argc arguments are already on the stack. */
static bool resend(VM *vm, oop selector, uint32_t argc)
{
    if (class_of(vm, selector) != vm->cls[C_Symbol]) FAIL("selector must be a Symbol");
    uint32_t want = selector_args(om_bytes(vm, selector), om_size(vm, selector));
    if (want != argc) vm_error(vm, "#%.*s takes %u argument%s, not %u", (int)om_size(vm, selector),
                               (const char *)om_bytes(vm, selector), want, want == 1 ? "" : "s", argc);
    vm->resend = selector;
    vm->resend_argc = argc;
    vm->prim_done = true;
    return true;
}

/* perform: aSymbol with: ... The selector comes out of the stack, and the
 * arguments move down. */
static bool perform(VM *vm, uint32_t argc)
{
    oop *slot = &vm->stack[vm->sp - argc - 1], selector = slot[0];
    for (uint32_t i = 0; i < argc; i++) slot[i] = slot[i + 1];
    vm->sp--;
    return resend(vm, selector, argc);
}
#define PERFORM(name, argc) PRIM(name) { (void)args; (void)result; return perform(vm, argc); }
PERFORM(p_perform0, 0)
PERFORM(p_perform1, 1)
PERFORM(p_perform2, 2)
PERFORM(p_perform3, 3)

PRIM(p_performWithArguments)
{
    oop selector = args[1], a = args[2];
    (void)result;
    if (class_of(vm, a) != vm->cls[C_Array]) FAIL("arguments must be an Array");
    uint32_t n = om_size(vm, a);
    if (n > 255) FAIL("too many arguments");
    vm->sp -= 2;
    for (uint32_t i = 0; i < n; i++) push(vm, om_get(vm, a, i));
    return resend(vm, selector, n);
}

/* What happens to a message nobody understands, unless a class overrides
 * doesNotUnderstand: to do something better. */
PRIM(p_doesNotUnderstand)
{
    char name[64];
    oop m = args[1];
    (void)result;
    if (class_of(vm, m) != vm->cls[C_Message]) FAIL("argument must be a Message");
    oop selector = om_get(vm, m, MESSAGE_SELECTOR);
    if (class_of(vm, selector) != vm->cls[C_Symbol]) FAIL("argument has no selector");
    class_name(vm, class_of(vm, args[0]), name, sizeof name);
    vm_raise(vm, C_MessageNotUnderstood, "%s doesNotUnderstand: #%.*s", name, (int)om_size(vm, selector), (const char *)om_bytes(vm, selector));
}

PRIM(p_canUnderstand)
{
    if (class_of(vm, args[1]) != vm->cls[C_Symbol]) FAIL("argument must be a Symbol");
    ANSWER(bool_oop(lookup(vm, args[0], args[1]) != OOP_NONE));
}

/* ---- Numbers ------------------------------------------------------------ */

static bool is_zero(oop o) { return o == int_oop(0) || (is_float(o) && float_value(o) == 0); }
static bool arith(VM *vm, SpecialSelector op, const oop *args, oop *result)
{
    if (!is_number(args[1])) FAIL("argument must be a number");
    if ((op == SP_FLOORDIV || op == SP_FLOORMOD) && is_zero(args[1])) RAISE(C_ZeroDivide, "division by zero");
    if (!is_int(args[0]) || !is_int(args[1])) {
        if (!float_op(op, args[0], args[1], result)) FAIL("result too large");
    } else if (!int_op(op, oop_int(args[0]), oop_int(args[1]), result)) {
        FAIL("result too large (no LargeIntegers yet)");
    }
    return true;
}
PRIM(p_numberEqual) { (void)vm; ANSWER(is_int(args[0]) && is_int(args[1]) ? bool_oop(args[0] == args[1]) : is_number(args[1]) ? (float_op(SP_EQ, args[0], args[1], result), *result) : OOP_FALSE); }
PRIM(p_add) { return arith(vm, SP_ADD, args, result); }
PRIM(p_sub) { return arith(vm, SP_SUB, args, result); }
PRIM(p_mul) { return arith(vm, SP_MUL, args, result); }
PRIM(p_lt) { return arith(vm, SP_LT, args, result); }
PRIM(p_gt) { return arith(vm, SP_GT, args, result); }
PRIM(p_le) { return arith(vm, SP_LE, args, result); }
PRIM(p_ge) { return arith(vm, SP_GE, args, result); }
PRIM(p_floorDiv) { return arith(vm, SP_FLOORDIV, args, result); }
PRIM(p_floorMod) { return arith(vm, SP_FLOORMOD, args, result); }

static float as_float(oop o) { return is_int(o) ? (float)oop_int(o) : float_value(o); }
PRIM(p_divide)
{
    if (!is_number(args[1])) FAIL("argument must be a number");
    if (is_zero(args[1])) RAISE(C_ZeroDivide, "division by zero");
    if (is_int(args[0]) && is_int(args[1]) && oop_int(args[0]) % oop_int(args[1]) == 0) return arith(vm, SP_FLOORDIV, args, result);
    if (!float_oop(as_float(args[0]) / as_float(args[1]), result)) FAIL("result too large");
    return true;
}

/* A number that equals an integer has the same hash. */
PRIM(p_floatHash)
{
    float v = float_value(args[0]);
    oop o = args[0];
    if (v == floorf(v)) float_to_int(v, &o);
    return p_identityHash(vm, &o, result);
}
PRIM(p_asFloat) { (void)vm; return float_oop((float)oop_int(args[0]), result); }
#define ROUNDING(name, expression) PRIM(name) { \
        float v = float_value(args[0]); \
        if (!float_to_int(expression, result)) FAIL("too large for an integer"); \
        return true; }
ROUNDING(p_truncated, truncf(v))
ROUNDING(p_floor, floorf(v))
ROUNDING(p_ceiling, ceilf(v))
ROUNDING(p_rounded, roundf(v))
static bool real(VM *vm, float v, oop *result)
{
    if (v != v) FAIL("there is no such real number");
    if (!float_oop(v, result)) FAIL("result too large");
    return true;
}
#define MATH(name, expression) PRIM(name) { float v = float_value(args[0]); return real(vm, expression, result); }
MATH(p_sqrt, sqrtf(v))
MATH(p_sin, sinf(v))
MATH(p_cos, cosf(v))
MATH(p_tan, tanf(v))
MATH(p_arcSin, asinf(v))
MATH(p_arcCos, acosf(v))
MATH(p_arcTan, atanf(v))
MATH(p_exp, expf(v))
MATH(p_ln, v > 0 ? logf(v) : NAN)
PRIM(p_arcTan2)
{
    if (!is_number(args[1])) FAIL("argument must be a number");
    return real(vm, atan2f(float_value(args[0]), as_float(args[1])), result);
}
PRIM(p_raisedTo)
{
    if (!is_number(args[1])) FAIL("argument must be a number");
    float x = float_value(args[0]), y = as_float(args[1]);
    if (x == 0 && y < 0) RAISE(C_ZeroDivide, "division by zero");
    return real(vm, powf(x, y), result);
}
PRIM(p_printPlaces)
{
    char text[FLOAT_TEXT];
    if (!is_int(args[1]) || oop_int(args[1]) < 0 || oop_int(args[1]) > 9) FAIL("decimal places must be 0 to 9");
    if (!float_print_places(is_int(args[0]) ? oop_int(args[0]) : (double)float_value(args[0]), (uint32_t)oop_int(args[1]), text)) FAIL("too large for so many decimal places");
    ANSWER(new_string(vm, C_String, text, (uint32_t)strlen(text)));
}
PRIM(p_asNumber) /* nil if it is none */
{
    const char *s = (const char *)om_bytes(vm, args[0]);
    size_t n = om_size(vm, args[0]);
    while (n && *s == ' ') { s++; n--; }
    while (n && s[n - 1] == ' ') n--;
    bool negative = n && *s == '-', whole = true;
    if (n && (*s == '-' || *s == '+')) { s++; n--; }
    int64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        whole = whole && s[i] >= '0' && s[i] <= '9';
        if (whole && v < (int64_t)1 << 40) v = v * 10 + s[i] - '0';
    }
    if (n && whole && int_fits(negative ? -v : v)) ANSWER(int_oop((int32_t)(negative ? -v : v)));
    if (!n || float_read(s, n, negative, result) != n || *result == OOP_NONE) *result = OOP_NIL;
    return true;
}

/* ---- SmallInteger ------------------------------------------------------ */

PRIM(p_quo)
{
    if (!is_int(args[1])) FAIL("argument must be an integer");
    if (oop_int(args[1]) == 0) RAISE(C_ZeroDivide, "division by zero");
    int32_t r = oop_int(args[0]) / oop_int(args[1]);
    if (!int_fits(r)) FAIL("result too large (no LargeIntegers yet)");
    ANSWER(int_oop(r));
}

PRIM(p_rem)
{
    if (!is_int(args[1])) FAIL("argument must be an integer");
    if (oop_int(args[1]) == 0) RAISE(C_ZeroDivide, "division by zero");
    ANSWER(int_oop(oop_int(args[0]) % oop_int(args[1])));
}

#define BITOP(name, op) PRIM(name) { \
        if (!is_int(args[1])) FAIL("argument must be an integer"); \
        ANSWER(int_oop(oop_int(args[0]) op oop_int(args[1]))); }
BITOP(p_bitAnd, &)
BITOP(p_bitOr, |)
BITOP(p_bitXor, ^)

PRIM(p_bitShift)
{
    if (!is_int(args[1])) FAIL("argument must be an integer");
    int32_t v = oop_int(args[0]), n = oop_int(args[1]);
    if (n <= 0) ANSWER(int_oop(v >> (n < -31 ? 31 : -n)));
    if (v == 0) ANSWER(args[0]);
    if (n > 30) FAIL("result too large (no LargeIntegers yet)");
    int64_t r = (int64_t)v * ((int64_t)1 << n);
    if (!int_fits(r)) FAIL("result too large (no LargeIntegers yet)");
    ANSWER(int_oop((int32_t)r));
}

PRIM(p_asCharacter)
{
    int32_t v = oop_int(args[0]);
    if (v < 0 || v > 0x10FFFF) FAIL("not a character code");
    ANSWER(char_oop((uint32_t)v));
}
PRIM(p_charValue) { (void)vm; ANSWER(int_oop((int32_t)oop_char(args[0]))); }

/* ---- Strings and arrays ------------------------------------------------ */

PRIM(p_bytesEqual)
{
    oop a = args[0], b = args[1];
    if (class_of(vm, a) != class_of(vm, b)) ANSWER(OOP_FALSE);
    uint32_t n = om_size(vm, a);
    ANSWER(bool_oop(n == om_size(vm, b) && memcmp(om_bytes(vm, a), om_bytes(vm, b), n) == 0));
}

PRIM(p_bytesHash)
{
    ANSWER(int_oop((int32_t)(hash_bytes(om_bytes(vm, args[0]), om_size(vm, args[0])) & 0x3FFFFFFF)));
}

PRIM(p_concat)
{
    oop a = args[0], b = args[1];
    if (!indexable(vm, a) || !indexable(vm, b) || om_format(vm, a) != om_format(vm, b) ||
        is_byte_array(vm, a) != is_byte_array(vm, b) || named(vm, a) || named(vm, b))
        FAIL("argument is the wrong kind of collection");
    uint32_t na = om_size(vm, a), nb = om_size(vm, b);
    oop cls = class_of(vm, a);
    if (cls == vm->cls[C_Symbol]) cls = vm->cls[C_String];
    oop r = om_alloc(vm, cls, om_format(vm, a), na + nb);
    if (om_format(vm, a) == FMT_POINTERS) {
        for (uint32_t i = 0; i < na; i++) om_store(vm, r, i, om_get(vm, a, i));
        for (uint32_t i = 0; i < nb; i++) om_store(vm, r, na + i, om_get(vm, b, i));
    } else {
        memcpy(om_bytes(vm, r), om_bytes(vm, a), na);
        memcpy(om_bytes(vm, r) + na, om_bytes(vm, b), nb);
    }
    ANSWER(r);
}

PRIM(p_asSymbol)
{
    char buf[128];
    uint32_t n = om_size(vm, args[0]);
    if (n > sizeof buf) FAIL("too long for a symbol");
    memcpy(buf, om_bytes(vm, args[0]), n);
    ANSWER(intern(vm, buf, n));
}

PRIM(p_symbolAsString)
{
    uint32_t n = om_size(vm, args[0]);
    oop r = om_alloc(vm, vm->cls[C_String], FMT_BYTES, n);
    memcpy(om_bytes(vm, r), om_bytes(vm, args[0]), n);
    ANSWER(r);
}

PRIM(p_associate)
{
    oop a = om_alloc(vm, vm->cls[C_Association], FMT_FIXED, ASSOC_SIZE);
    om_store(vm, a, ASSOC_KEY, args[0]);
    om_store(vm, a, ASSOC_VALUE, args[1]);
    ANSWER(a);
}

/* ---- Classes ----------------------------------------------------------- */

static bool instantiate(VM *vm, oop cls, int32_t n, oop *result)
{
    uint32_t spec = (uint32_t)oop_int(om_get(vm, cls, CLASS_FORMAT));
    Format fmt = (Format)(spec & 0xF);
    if (fmt == FMT_NONE || fmt == FMT_METHOD) FAIL("this class cannot be instantiated with new");
    if (fmt == FMT_FIXED && n != 0) FAIL("this class is not indexable");
    if (n < 0) FAIL("size must not be negative");
    ANSWER(om_alloc(vm, cls, fmt, (spec >> 4) + (uint32_t)n));
}
PRIM(p_new) { return instantiate(vm, args[0], 0, result); }
PRIM(p_newSize)
{
    if (!is_int(args[1])) FAIL("size must be an integer");
    return instantiate(vm, args[0], oop_int(args[1]), result);
}
PRIM(p_basicNew) { return p_new(vm, args, result); }
PRIM(p_basicNewSize) { return p_newSize(vm, args, result); }

PRIM(p_subclass)
{
    char vars[MAX_NAMES];
    oop s = args[2];
    if (class_of(vm, args[1]) != vm->cls[C_Symbol]) FAIL("class name must be a Symbol");
    if (class_of(vm, s) != vm->cls[C_String]) FAIL("instance variable names must be a String");
    uint32_t n = om_size(vm, s);
    if (n > sizeof vars) FAIL("too many instance variable names");
    memcpy(vars, om_bytes(vm, s), n);
    ANSWER(new_class(vm, args[1], args[0], vars, n));
}

PRIM(p_subclassKeeping)
{
    if (class_of(vm, args[1]) != vm->cls[C_Symbol]) FAIL("class name must be a Symbol");
    ANSWER(new_class(vm, args[1], args[0], NULL, 0));
}

/* The compiler reads the source in place, so it must not move. Memory freed
 * below a pinned object is out of reach until the next collection, so make
 * room first; that also slides the source down, next to the other objects. */
PRIM(p_compile)
{
    oop s = args[1];
    if (class_of(vm, s) != vm->cls[C_String]) FAIL("source must be a String");
    if (vm->heap_size - vm->heap_used < vm->heap_size / 4) gc_collect(vm);
    vm->pinned = s;
    oop m = compile_method(vm, args[0], (const char *)om_bytes(vm, s), om_size(vm, s));
    vm->pinned = OOP_NONE;
    ANSWER(om_get(vm, m, METHOD_SELECTOR));
}

PRIM(p_methodAt)
{
    if (class_of(vm, args[1]) != vm->cls[C_Symbol]) FAIL("argument must be a Symbol");
    oop dict = om_get(vm, args[0], CLASS_METHODS);
    oop m = dict == OOP_NIL ? OOP_NONE : idict_get(vm, dict, args[1]);
    if (m == OOP_NONE) FAIL("the class does not define this method itself");
    ANSWER(m);
}

/* The selectors a class defines itself. */
PRIM(p_selectors)
{
    oop dict = om_get(vm, args[0], CLASS_METHODS);
    uint32_t n = dict == OOP_NIL ? 0 : (uint32_t)oop_int(om_get(vm, dict, 0)), k = 0;
    oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
    for (uint32_t i = 1; k < n; i += 2)
        if (om_get(vm, dict, i) != OOP_NIL) om_store(vm, a, k++, om_get(vm, dict, i));
    ANSWER(a);
}

PRIM(p_methodSelector) { ANSWER(om_get(vm, args[0], METHOD_SELECTOR)); }
PRIM(p_methodClass) { ANSWER(om_get(vm, args[0], METHOD_CLASS)); }
PRIM(p_source) { ANSWER(method_source(vm, args[0])); }

PRIM(p_removeSelector)
{
    if (class_of(vm, args[1]) != vm->cls[C_Symbol]) FAIL("argument must be a Symbol");
    oop dict = om_get(vm, args[0], CLASS_METHODS);
    if (dict == OOP_NIL || idict_get(vm, dict, args[1]) == OOP_NONE) FAIL("the class does not define this method itself");
    remove_method(vm, args[0], args[1]);
    ANSWER(args[0]);
}

/* ---- Blocks ------------------------------------------------------------ */

#define VALUE(name, argc) PRIM(name) { (void)args; (void)result; activate_block(vm, argc); return true; }
VALUE(p_value0, 0)
VALUE(p_value1, 1)
VALUE(p_value2, 2)
VALUE(p_value3, 3)
VALUE(p_value4, 4)

PRIM(p_valueWithArguments)
{
    oop a = args[1];
    (void)result;
    if (class_of(vm, a) != vm->cls[C_Array]) FAIL("argument must be an Array");
    uint32_t n = om_size(vm, a);
    if (n > 255) FAIL("too many arguments");
    vm->sp--;
    for (uint32_t i = 0; i < n; i++) push(vm, om_get(vm, a, i));
    activate_block(vm, n);
    return true;
}

PRIM(p_numArgs) { ANSWER(int_oop(oop_int(om_get(vm, args[0], BLOCK_SHAPE)) >> 16)); }

/* ---- Transcript -------------------------------------------------------- */

PRIM(p_show)
{
    oop s = args[1];
    if (class_of(vm, s) != vm->cls[C_String] && class_of(vm, s) != vm->cls[C_Symbol])
        FAIL("argument must be a String");
    vm->write(vm->write_ctx, (const char *)om_bytes(vm, s), om_size(vm, s));
    ANSWER(args[0]);
}

/* ---- Smalltalk --------------------------------------------------------- */

PRIM(p_garbageCollect)
{
    (void)args;
    gc_collect(vm);
    ANSWER(int_oop((int32_t)om_bytes_free(vm)));
}
PRIM(p_bytesFree) { (void)args; ANSWER(int_oop((int32_t)om_bytes_free(vm))); }
PRIM(p_objectCount) { (void)args; ANSWER(int_oop((int32_t)vm->ot_live)); }

/* ---- Hardware ----------------------------------------------------------- */

static bool pin_arg(VM *vm, oop o, uint32_t *pin)
{
    if (is_obj(o) && om_format(vm, o) == FMT_BYTES) {
        if (!board_pin((const char *)om_bytes(vm, o), om_size(vm, o), pin)) FAIL("there is no pin of that name");
        return true;
    }
    if (!is_int(o) || oop_int(o) < 0) FAIL("pin must be a number, or a name such as #B2");
    *pin = (uint32_t)oop_int(o);
    return true;
}
#define NO_PIN "there is no such pin, or it is needed by the system"

PRIM(p_boardValue) /* a String, or nil */
{
    size_t n;
    if (!is_obj(args[1]) || om_format(vm, args[1]) != FMT_BYTES) FAIL("expected a name");
    const char *value = board_value((const char *)om_bytes(vm, args[1]), om_size(vm, args[1]), &n);
    ANSWER(value ? new_string(vm, C_String, value, (uint32_t)n) : OOP_NIL);
}
PRIM(p_boardTable)
{
    size_t n;
    (void)args;
    const char *text = board_text(&n);
    ANSWER(new_string(vm, C_String, text, (uint32_t)n));
}
PRIM(p_pinMode)
{
    uint32_t pin;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!is_int(args[2]) || oop_int(args[2]) < 0 || oop_int(args[2]) >= HAL_MODES) FAIL("no such mode");
    if (!hal_pin_mode(pin, (HalPinMode)oop_int(args[2]))) FAIL(NO_PIN);
    ANSWER(args[0]);
}
PRIM(p_pinPut)
{
    uint32_t pin;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (args[2] != OOP_TRUE && args[2] != OOP_FALSE) FAIL("value must be a Boolean");
    if (!hal_pin_write(pin, args[2] == OOP_TRUE)) FAIL("this pin is not an output");
    ANSWER(args[0]);
}
PRIM(p_pinAt)
{
    uint32_t pin;
    bool high;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!hal_pin_read(pin, &high)) FAIL(NO_PIN);
    ANSWER(bool_oop(high));
}
PRIM(p_neoPixels)
{
    uint32_t pin;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!is_obj(args[2]) || !is_byte_array(vm, args[2])) FAIL("colors must be a ByteArray");
    if (!hal_neopixels(pin, om_bytes(vm, args[2]), om_size(vm, args[2]))) FAIL(NO_PIN);
    ANSWER(args[0]);
}

/* An Array of pins and numbers describes a connection. */
static bool number_in(VM *vm, oop a, uint32_t i, int32_t low, int32_t high, uint32_t *n)
{
    oop o = om_get(vm, a, i);
    if (!is_int(o) || oop_int(o) < low || oop_int(o) > high) return false;
    *n = (uint32_t)oop_int(o);
    return true;
}
static bool is_array(const VM *vm, oop o, uint32_t size) { return class_of(vm, o) == vm->cls[C_Array] && om_size(vm, o) == size; }
static bool is_bytes(const VM *vm, oop o) { return is_obj(o) && om_format(vm, o) == FMT_BYTES; }
#define NOT_BYTES "expected a ByteArray or String"
#define NOT_CONNECTION "this does not describe a connection"
#define MAX_TRANSFER 65536

static bool i2c_args(VM *vm, const oop *args, uint32_t *scl, uint32_t *sda, uint32_t *hz)
{
    if (!is_array(vm, args[1], 3)) FAIL(NOT_CONNECTION);
    if (!pin_arg(vm, om_get(vm, args[1], 0), scl) || !pin_arg(vm, om_get(vm, args[1], 1), sda)) return false;
    if (!number_in(vm, args[1], 2, 1000, 1000000, hz)) FAIL("I2C frequency must be 1000 to 1000000");
    if (!is_int(args[2]) || oop_int(args[2]) < 0 || oop_int(args[2]) > 127) FAIL("an I2C address is 0 to 127");
    return true;
}
PRIM(p_i2cHasDeviceAt)
{
    uint32_t scl, sda, hz;
    bool there = true;
    if (!i2c_args(vm, args, &scl, &sda, &hz)) return false;
    const char *error = i2c_transfer(scl, sda, hz, (uint32_t)oop_int(args[2]), NULL, NULL, 0, NULL, 0, &there);
    if (error && there) RAISE(C_DeviceError, error);
    ANSWER(bool_oop(there));
}
PRIM(p_i2c) /* connection, address, register or nil, bytes or nil, count */
{
    uint32_t scl, sda, hz;
    bool there = true;
    if (!i2c_args(vm, args, &scl, &sda, &hz)) return false;
    if (args[3] != OOP_NIL && (!is_int(args[3]) || oop_int(args[3]) < 0 || oop_int(args[3]) > 255)) FAIL("a register number is 0 to 255");
    if (args[4] != OOP_NIL && !is_bytes(vm, args[4])) FAIL(NOT_BYTES);
    if (!is_int(args[5]) || oop_int(args[5]) < 0 || oop_int(args[5]) > MAX_TRANSFER) FAIL("count must be 0 to 65536");
    uint8_t reg = args[3] == OOP_NIL ? 0 : (uint8_t)oop_int(args[3]);
    size_t nin = (size_t)oop_int(args[5]);
    oop in = om_alloc(vm, vm->cls[C_ByteArray], FMT_BYTES, (uint32_t)nin);
    /* From here on nothing moves. */
    const char *error = i2c_transfer(scl, sda, hz, (uint32_t)oop_int(args[2]), args[3] == OOP_NIL ? NULL : &reg,
                                     args[4] == OOP_NIL ? NULL : om_bytes(vm, args[4]), args[4] == OOP_NIL ? 0 : om_size(vm, args[4]),
                                     om_bytes(vm, in), nin, &there);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(in);
}
/* The same by the hardware, while other processes run. */
static void i2c_done(void *vm, uint32_t bus) { vm_event(vm, HAL_UARTS + bus); }
PRIM(p_i2cStart) /* {connection. address. register or nil. bytes or nil. count}, semaphore -> bus, false if it is busy, nil if this needs i2c:... */
{
    _Static_assert(HAL_UARTS + HAL_I2CS <= MAX_EVENTS, "an event for each");
    static uint8_t out[1 + HAL_I2C_MAX];
    if (!is_array(vm, args[1], 5)) FAIL(NOT_CONNECTION);
    if (class_of(vm, args[2]) != vm->cls[C_Semaphore]) FAIL("expected a Semaphore");
    oop request = args[1], reg = om_get(vm, request, 2), bytes = om_get(vm, request, 3), count = om_get(vm, request, 4);
    oop connection[3] = {args[0], om_get(vm, request, 0), om_get(vm, request, 1)};
    HalI2c i2c;
    if (!i2c_args(vm, connection, &i2c.scl, &i2c.sda, &i2c.hz)) return false;
    i2c.address = (uint32_t)oop_int(connection[2]);
    *result = OOP_NIL;
    /* i2c:address:... says what is wrong with these. */
    if (reg != OOP_NIL && (!is_int(reg) || oop_int(reg) < 0 || oop_int(reg) > 255)) return true;
    if (bytes != OOP_NIL && (!is_bytes(vm, bytes) || om_size(vm, bytes) > HAL_I2C_MAX)) return true;
    if (!is_int(count) || oop_int(count) < 0 || oop_int(count) > HAL_I2C_MAX) return true;
    size_t n = 0;
    if (reg != OOP_NIL) out[n++] = (uint8_t)oop_int(reg);
    if (bytes != OOP_NIL) {
        memcpy(out + n, om_bytes(vm, bytes), om_size(vm, bytes));
        n += om_size(vm, bytes);
    }
    if (!n && !oop_int(count)) return true;
    uint32_t bus;
    HalI2cStart how = hal_i2c_start(&i2c, out, n, (size_t)oop_int(count), i2c_done, vm, &bus);
    if (how == HAL_I2C_NOT) return true;
    if (how == HAL_I2C_BUSY) ANSWER(OOP_FALSE);
    /* If it has ended already, the event is noticed after this. */
    vm->event_semaphores[HAL_UARTS + bus] = args[2];
    ANSWER(int_oop((int32_t)bus));
}
PRIM(p_i2cFinish) /* bus, count -> what was received, nil if it is still going on */
{
    if (!is_int(args[1]) || oop_int(args[1]) < 0 || oop_int(args[1]) >= HAL_I2CS) FAIL("there is no such bus");
    if (!is_int(args[2]) || oop_int(args[2]) < 0 || oop_int(args[2]) > HAL_I2C_MAX) FAIL("count must be 0 to 256");
    static uint8_t in[HAL_I2C_MAX];
    size_t n = (size_t)oop_int(args[2]);
    const char *error = NULL;
    if (!hal_i2c_finish((uint32_t)oop_int(args[1]), in, n, &error)) ANSWER(OOP_NIL);
    if (error) RAISE(C_DeviceError, error);
    oop o = om_alloc(vm, vm->cls[C_ByteArray], FMT_BYTES, (uint32_t)n);
    memcpy(om_bytes(vm, o), in, n);
    ANSWER(o);
}
/* The second element is the pin to send on, or an Array with four data pins. */
static bool spi_args(VM *vm, oop connection, HalSpi *s)
{
    *s = (HalSpi){.mosi = HAL_NO_PIN, .miso = HAL_NO_PIN, .data2 = HAL_NO_PIN, .data3 = HAL_NO_PIN};
    if (!is_array(vm, connection, 5)) FAIL(NOT_CONNECTION);
    if (!pin_arg(vm, om_get(vm, connection, 0), &s->sck)) return false;
    oop out = om_get(vm, connection, 1), in = om_get(vm, connection, 2);
    if (is_array(vm, out, 4)) {
        uint32_t *pins[4] = {&s->mosi, &s->miso, &s->data2, &s->data3};
        for (uint32_t i = 0; i < 4; i++)
            if (!pin_arg(vm, om_get(vm, out, i), pins[i])) return false;
    } else {
        if (out != OOP_NIL && !pin_arg(vm, out, &s->mosi)) return false;
        if (in != OOP_NIL && !pin_arg(vm, in, &s->miso)) return false;
    }
    if (!number_in(vm, connection, 3, 1000, 80000000, &s->hz)) FAIL("SPI frequency must be 1000 to 80000000");
    if (!number_in(vm, connection, 4, 0, 3, &s->mode)) FAIL("SPI mode must be 0 to 3");
    return true;
}
PRIM(p_spiQuad) /* connection, bytes, first, last */
{
    HalSpi s;
    if (!spi_args(vm, args[1], &s)) return false;
    if (s.data2 == HAL_NO_PIN) FAIL("this needs four data pins");
    if (!is_bytes(vm, args[2])) FAIL(NOT_BYTES);
    if (!is_int(args[3]) || !is_int(args[4]) || oop_int(args[3]) < 1 || oop_int(args[4]) > (int64_t)om_size(vm, args[2])) FAIL("index out of bounds");
    if (oop_int(args[4]) < oop_int(args[3])) ANSWER(args[0]);
    const char *error = hal_spi_quad(&s, om_bytes(vm, args[2]) + oop_int(args[3]) - 1, (size_t)(oop_int(args[4]) - oop_int(args[3]) + 1));
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
PRIM(p_spi) /* connection, bytes or count, whether to answer what was received */
{
    HalSpi s;
    if (!spi_args(vm, args[1], &s)) return false;
    if (s.data2 != HAL_NO_PIN && args[3] == OOP_TRUE) FAIL("with four data pins SPI can only send");
    bool send = !is_int(args[2]);
    if (send && !is_bytes(vm, args[2])) FAIL(NOT_BYTES);
    if (!send && (oop_int(args[2]) < 0 || oop_int(args[2]) > MAX_TRANSFER)) FAIL("count must be 0 to 65536");
    uint32_t n = send ? om_size(vm, args[2]) : (uint32_t)oop_int(args[2]);
    oop in = args[3] == OOP_TRUE ? om_alloc(vm, vm->cls[C_ByteArray], FMT_BYTES, n) : OOP_NIL;
    const char *error = hal_spi(&s, send ? om_bytes(vm, args[2]) : NULL, in == OOP_NIL ? NULL : om_bytes(vm, in), n);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(in == OOP_NIL ? args[0] : in);
}

PRIM(p_soundOn) /* clock, frame and data pin, and rate; or nil */
{
    HalSound s = {.clock = 0};
    if (args[1] != OOP_NIL) {
        if (class_of(vm, args[1]) != vm->cls[C_Array] || om_size(vm, args[1]) != 4) FAIL("this needs three pins and a sample rate");
        if (!pin_arg(vm, om_get(vm, args[1], 0), &s.clock) || !pin_arg(vm, om_get(vm, args[1], 1), &s.frame) || !pin_arg(vm, om_get(vm, args[1], 2), &s.data)) return false;
        if (!number_in(vm, args[1], 3, 16000, 48000, &s.rate)) FAIL("sample rate must be 16000 to 48000");
    }
    const char *error = hal_sound(&s);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
PRIM(p_sound) /* bytes, index of the first -> how many were taken */
{
    if (!is_bytes(vm, args[1])) FAIL(NOT_BYTES);
    uint32_t n = om_size(vm, args[1]);
    if (!is_int(args[2]) || oop_int(args[2]) < 1 || (uint32_t)oop_int(args[2]) > n + 1) FAIL("index out of bounds");
    uint32_t from = (uint32_t)oop_int(args[2]) - 1, count = (n - from) & ~1u;
    ANSWER(int_oop(count ? (int32_t)hal_sound_write(om_bytes(vm, args[1]) + from, count) : 0));
}
/* Fill bytes with a tone. It begins and ends softly, over 5 ms, since a step is heard as a click. */
PRIM(p_tone) /* bytes, hertz, rate, percent */
{
    if (!is_bytes(vm, args[1])) FAIL(NOT_BYTES);
    if (!is_int(args[2]) || oop_int(args[2]) < 0 || oop_int(args[2]) > 20000) FAIL("frequency must be 0 to 20000");
    if (!is_int(args[3]) || oop_int(args[3]) < 16000 || oop_int(args[3]) > 48000) FAIL("sample rate must be 16000 to 48000");
    if (!is_int(args[4]) || oop_int(args[4]) < 0 || oop_int(args[4]) > 100) FAIL("volume must be 0 to 100 percent");
    om_unshare(vm, args[1]);
    uint8_t *p = om_bytes(vm, args[1]);
    uint32_t n = om_size(vm, args[1]) / 2, rate = (uint32_t)oop_int(args[3]), soft = rate / 200;
    float turn = 6.2831853f / (float)rate, loud = (float)oop_int(args[4]) * 327.67f;
    for (uint32_t i = 0, phase = 0; i < n; i++, phase = (phase + (uint32_t)oop_int(args[2])) % rate) {
        uint32_t edge = i < n - 1 - i ? i : n - 1 - i;
        int32_t v = (int32_t)(sinf((float)phase * turn) * loud * (edge < soft ? (float)edge / (float)soft : 1));
        p[2 * i] = (uint8_t)v;
        p[2 * i + 1] = (uint8_t)(v >> 8);
    }
    ANSWER(args[1]);
}

static bool port_arg(VM *vm, oop o, uint32_t *port)
{
    if (!is_int(o) || oop_int(o) < 0 || oop_int(o) >= HAL_UARTS) FAIL("this serial port is not open");
    *port = (uint32_t)oop_int(o);
    return true;
}
PRIM(p_uartOpen) /* connection, semaphore to signal when something arrives */
{
    _Static_assert(HAL_UARTS <= MAX_EVENTS, "an event for each");
    uint32_t port;
    HalUart u = {.rx = HAL_NO_PIN, .direction = HAL_NO_PIN};
    if (!is_array(vm, args[1], 4)) FAIL(NOT_CONNECTION);
    if (!pin_arg(vm, om_get(vm, args[1], 0), &u.tx)) return false;
    if (om_get(vm, args[1], 1) != OOP_NIL && !pin_arg(vm, om_get(vm, args[1], 1), &u.rx)) return false;
    if (om_get(vm, args[1], 3) != OOP_NIL && !pin_arg(vm, om_get(vm, args[1], 3), &u.direction)) return false;
    if (!number_in(vm, args[1], 2, 300, 5000000, &u.baud)) FAIL("baud must be 300 to 5000000");
    if (class_of(vm, args[2]) != vm->cls[C_Semaphore]) FAIL("expected a Semaphore");
    const char *error = hal_uart_open(&u, vm_event, vm, &port);
    if (error) RAISE(C_DeviceError, error);
    vm->event_semaphores[port] = args[2];
    ANSWER(int_oop((int32_t)port));
}
PRIM(p_uartClose)
{
    uint32_t port;
    if (!port_arg(vm, args[1], &port)) return false;
    hal_uart_close(port);
    vm->event_semaphores[port] = OOP_NONE;
    ANSWER(args[0]);
}
PRIM(p_uartWrite) /* port, bytes, index of the first -> how many there was room for */
{
    uint32_t port;
    if (!port_arg(vm, args[1], &port)) return false;
    if (!is_bytes(vm, args[2])) FAIL(NOT_BYTES);
    uint32_t n = om_size(vm, args[2]);
    if (!is_int(args[3]) || oop_int(args[3]) < 1 || (uint32_t)oop_int(args[3]) > n + 1) FAIL("index out of bounds");
    uint32_t from = (uint32_t)oop_int(args[3]) - 1;
    ANSWER(int_oop((int32_t)hal_uart_write(port, om_bytes(vm, args[2]) + from, n - from)));
}
PRIM(p_uartRead) /* port, at most this many -> what has arrived */
{
    uint32_t port;
    if (!port_arg(vm, args[1], &port)) return false;
    if (!is_int(args[2]) || oop_int(args[2]) < 0) FAIL("count must not be negative");
    size_t n = hal_uart_available(port);
    if (n > (size_t)oop_int(args[2])) n = (size_t)oop_int(args[2]);
    oop in = om_alloc(vm, vm->cls[C_ByteArray], FMT_BYTES, (uint32_t)n);
    hal_uart_read(port, om_bytes(vm, in), n);
    ANSWER(in);
}
PRIM(p_uartNext) /* port -> a byte, or nil */
{
    uint32_t port;
    uint8_t byte;
    if (!port_arg(vm, args[1], &port)) return false;
    ANSWER(hal_uart_read(port, &byte, 1) ? int_oop(byte) : OOP_NIL);
}
PRIM(p_uartAvailable)
{
    uint32_t port;
    if (!port_arg(vm, args[1], &port)) return false;
    ANSWER(int_oop((int32_t)hal_uart_available(port)));
}

PRIM(p_pwm) /* pin, frequency, nanoseconds */
{
    uint32_t pin;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!is_int(args[2]) || oop_int(args[2]) < 0) FAIL("frequency must be a positive number");
    if (!is_int(args[3]) || oop_int(args[3]) < 0) FAIL("a pulse cannot be shorter than 0");
    const char *error = hal_pwm(pin, (uint32_t)oop_int(args[2]), (uint32_t)oop_int(args[3]));
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
PRIM(p_pulses) /* pin, shortest, longest */
{
    uint32_t pin;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!is_int(args[2]) || !is_int(args[3]) || oop_int(args[2]) < 1 || oop_int(args[3]) < oop_int(args[2])) FAIL("the widths of pulses must be positive integers");
    const char *error = hal_pulses(pin, (uint32_t)oop_int(args[2]), (uint32_t)oop_int(args[3]));
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
/* nil if there was none so recently, or no two for the period */
static bool pulse(VM *vm, const oop *args, oop *result, bool period)
{
    uint32_t pin;
    HalPulse p;
    if (!pin_arg(vm, args[1], &pin)) return false;
    if (!is_int(args[2]) || oop_int(args[2]) < 0) FAIL("milliseconds must be a positive integer");
    if (!hal_pulse(pin, &p)) RAISE(C_DeviceError, "this pin is used for something else now");
    uint32_t value = period ? p.period : p.width;
    bool good = value && value <= INT_MAX_ST && hal_microseconds() - p.end <= (uint64_t)oop_int(args[2]) * 1000;
    ANSWER(good ? int_oop((int32_t)value) : OOP_NIL);
}
PRIM(p_pulseAt) { return pulse(vm, args, result, false); }
PRIM(p_periodAt) { return pulse(vm, args, result, true); }

PRIM(p_encoder)
{
    uint32_t a, b;
    if (!pin_arg(vm, args[1], &a) || !pin_arg(vm, args[2], &b)) return false;
    const char *error = hal_encoder(a, b);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
PRIM(p_encoderAt)
{
    uint32_t a;
    int32_t count;
    if (!pin_arg(vm, args[1], &a)) return false;
    if (!hal_encoder_read(a, &count)) RAISE(C_DeviceError, "this pin is used for something else now");
    ANSWER(int_oop((int32_t)((uint32_t)count << 1) >> 1)); /* it wraps: a SmallInteger has 31 bits */
}
PRIM(p_encoderAtPut)
{
    uint32_t a;
    if (!pin_arg(vm, args[1], &a)) return false;
    if (!is_int(args[2])) FAIL("the count must be an integer");
    if (!hal_encoder_set(a, oop_int(args[2]))) RAISE(C_DeviceError, "this pin is used for something else now");
    ANSWER(args[2]);
}
static bool analog(VM *vm, const oop *args, oop *result, bool millivolts)
{
    uint32_t pin;
    int32_t value = 0;
    if (!pin_arg(vm, args[1], &pin)) return false;
    const char *error = hal_analog(pin, millivolts, &value);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(int_oop(value));
}
PRIM(p_analogAt) { return analog(vm, args, result, false); }
PRIM(p_millivoltsAt) { return analog(vm, args, result, true); }

/* Clocks wrap to 0 when they would no longer fit a SmallInteger: after 12
 * days and 17 minutes. */
PRIM(p_milliseconds) { (void)vm; (void)args; ANSWER(int_oop((int32_t)(hal_microseconds() / 1000 & 0x3FFFFFFF))); }
PRIM(p_microseconds) { (void)vm; (void)args; ANSWER(int_oop((int32_t)(hal_microseconds() & 0x3FFFFFFF))); }

/* ---- Processes ---------------------------------------------------------- */

static bool did(VM *vm, const oop *args, oop *result, const char *why)
{
    if (why) FAIL(why);
    ANSWER(args[0]);
}
PRIM(p_newProcess)
{
    if (oop_int(om_get(vm, args[0], BLOCK_SHAPE)) >> 16) FAIL("the block of a process cannot take arguments");
    ANSWER(process_for_block(vm, args));
}
PRIM(p_resume) { return did(vm, args, result, process_resume(vm, args[0])); }
PRIM(p_suspend) { return did(vm, args, result, process_suspend(vm, args[0])); }
PRIM(p_terminate) { return did(vm, args, result, process_terminate(vm, args[0])); }
PRIM(p_halt)
{
    if (!process_halt(vm)) RAISE(ERROR_FINAL, "no debugger is connected to this process");
    ANSWER(args[0]);
}
PRIM(p_unwindTo) /* only for ensure: and ifCurtailed: */
{
    if (!is_int(args[1]) || !is_int(args[2]) || oop_int(args[1]) < 0) FAIL("this is for the system");
    uint32_t home = (uint32_t)oop_int(args[1]);
    int32_t goal = oop_int(args[2]);
    bool prompt = vm->active == vm->prompt, ok = goal > 0;
    if (goal == UNWIND_FAIL || goal == UNWIND_TERMINATE) ok = !prompt;
    else if (goal == UNWIND_ABORT) ok = prompt;
    else if (goal == UNWIND_RESTART) ok = home < vm->nframes && !vm->frames[home].is_block && (!prompt || handles(vm, home));
    else if (goal == UNWIND_HANDLE) ok = home < vm->nframes && handles(vm, home) && inherits_from(vm, class_of(vm, args[3]), vm->cls[C_Exception]);
    if (!ok) FAIL("this is for the system");
    (void)result;
    vm->prim_done = true;
    unwind(vm, home, goal, args[3]);
    return true;
}
PRIM(p_findHandler) /* only for signal */
{
    if (!((uint32_t)oop_int(om_get(vm, vm->frames[vm->nframes - 1].method, METHOD_SHAPE)) & METHOD_SIGNAL)) FAIL("this is for the system");
    ANSWER(find_handler(vm, args[0], result) ? *result : OOP_NIL);
}
/* Whether the frame an exception refers to is still there. */
static bool frame_there(VM *vm, const oop *args)
{
    if (is_int(args[1]) && is_int(args[2]) && oop_int(args[1]) >= 0 && (uint32_t)oop_int(args[1]) < vm->nframes) {
        const Frame *f = &vm->frames[oop_int(args[1])];
        if (!f->is_block && f->home_id && f->home_id == (uint32_t)oop_int(args[2])) return true;
    }
    FAIL("this exception is not being handled any more");
}
PRIM(p_leaveTo) /* frame, id, what it returns */
{
    if (!frame_there(vm, args)) return false;
    (void)result;
    vm->prim_done = true;
    unwind(vm, (uint32_t)oop_int(args[1]), oop_int(args[2]), args[3]);
    return true;
}
PRIM(p_retryAt) /* frame, id, block or nil for the same */
{
    if (!frame_there(vm, args)) return false;
    uint32_t home = (uint32_t)oop_int(args[1]);
    if (!handles(vm, home)) FAIL("this is for the system");
    (void)result;
    vm->prim_done = true;
    unwind(vm, home, UNWIND_RESTART, args[3] == OOP_NIL ? vm->stack[vm->frames[home].base] : args[3]);
    return true;
}
PRIM(p_failWith) /* nobody handles this exception */
{
    if (!is_bytes(vm, args[1])) FAIL("argument must be a String");
    (void)result;
    vm_raise(vm, ERROR_FINAL, "%.*s", (int)om_size(vm, args[1]), (const char *)om_bytes(vm, args[1]));
}
PRIM(p_setPriority) { return did(vm, args, result, process_set_priority(vm, args[0], args[1])); }
PRIM(p_processState) { ANSWER(intern_z(vm, process_state(vm, args[0]))); }
PRIM(p_activeProcess) { (void)args; ANSWER(vm->active); }
PRIM(p_processes) { (void)args; ANSWER(process_list(vm)); }
PRIM(p_yield) { process_yield(vm); ANSWER(args[0]); }
PRIM(p_semaphoreWait) { semaphore_wait(vm, args[0]); ANSWER(args[0]); }
PRIM(p_semaphoreSignal) { semaphore_signal(vm, args[0]); ANSWER(args[0]); }
PRIM(p_wait)
{
    if (!is_int(args[1]) || oop_int(args[1]) < 0) FAIL("milliseconds must be a positive integer");
    process_sleep(vm, (uint32_t)oop_int(args[1]));
    ANSWER(args[0]);
}

/* Ticks are a period apart, and one was at that time of the clock. Waits for the
 * next one and answers its time. The clock starts again at 0 after 12 days. */
PRIM(p_waitForTick)
{
    if (!is_int(args[1]) || oop_int(args[1]) < 1) FAIL("the period must be a positive integer");
    if (!is_int(args[2])) FAIL("the time must be an integer");
    uint64_t now = hal_microseconds() / 1000;
    uint32_t period = (uint32_t)oop_int(args[1]), since = ((uint32_t)now - (uint32_t)oop_int(args[2])) & 0x3FFFFFFF;
    uint64_t at = now + period - since % period;
    process_sleep_until(vm, at * 1000);
    ANSWER(int_oop((int32_t)(at & 0x3FFFFFFF)));
}

PRIM(p_watchdog)
{
    if (!is_int(args[1]) || oop_int(args[1]) < 0 || oop_int(args[1]) > 3600000) FAIL("the time must be from 0 to 3600000 milliseconds");
    const char *error = hal_watchdog((uint32_t)oop_int(args[1]));
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
PRIM(p_feedWatchdog) { (void)vm; hal_watchdog_feed(); ANSWER(args[0]); }
PRIM(p_crashAt)
{
    char text[200];
    if (!is_int(args[1])) FAIL("the number must be an integer");
    if (oop_int(args[1]) < 1 || !hal_crash((uint32_t)oop_int(args[1]) - 1, text, sizeof text)) ANSWER(OOP_NIL);
    ANSWER(new_string(vm, C_String, text, (uint32_t)strlen(text)));
}

/* Settings: what can be saved, and its type in flash */
enum { SAVED_INTEGER = 1, SAVED_FLOAT, SAVED_STRING, SAVED_SYMBOL, SAVED_BYTES, SAVED_TRUE, SAVED_FALSE };
static bool setting_name(const VM *vm, oop name) { return is_obj(name) && om_format(vm, name) == FMT_BYTES && om_header(vm, name)->cls != vm->cls[C_ByteArray]; }
PRIM(p_settingAt)
{
    Setting s;
    int32_t i;
    float f;
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    if (!settings_get(om_bytes(vm, args[1]), om_size(vm, args[1]), &s)) ANSWER(OOP_NIL);
    if (s.type == SAVED_INTEGER && s.value_size == 4) {
        memcpy(&i, s.value, 4);
        ANSWER(int_oop(i));
    }
    if (s.type == SAVED_FLOAT && s.value_size == 4) {
        memcpy(&f, s.value, 4);
        if (float_oop(f, result)) return true;
    }
    if (s.type == SAVED_SYMBOL) ANSWER(intern(vm, (const char *)s.value, s.value_size));
    if (s.type == SAVED_STRING || s.type == SAVED_BYTES) ANSWER(new_string(vm, s.type == SAVED_STRING ? C_String : C_ByteArray, (const char *)s.value, s.value_size));
    if (s.type == SAVED_TRUE || s.type == SAVED_FALSE) ANSWER(bool_oop(s.type == SAVED_TRUE));
    FAIL("this setting is damaged");
}
PRIM(p_settingAtPut)
{
    uint8_t name[SETTINGS_NAME + 1], type = 0, value[SETTINGS_VALUE];
    size_t n, size = 0;
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    n = om_size(vm, args[1]);
    memcpy(name, om_bytes(vm, args[1]), n < sizeof name ? n : sizeof name);
    oop v = args[2];
    if (is_int(v)) {
        int32_t i = oop_int(v);
        type = SAVED_INTEGER;
        memcpy(value, &i, size = 4);
    } else if (is_float(v)) {
        float f = float_value(v);
        type = SAVED_FLOAT;
        memcpy(value, &f, size = 4);
    } else if (v == OOP_TRUE || v == OOP_FALSE) {
        type = v == OOP_TRUE ? SAVED_TRUE : SAVED_FALSE;
    } else if (is_obj(v) && v != OOP_NIL) {
        oop cls = om_header(vm, v)->cls;
        type = cls == vm->cls[C_String] ? SAVED_STRING : cls == vm->cls[C_Symbol] ? SAVED_SYMBOL : cls == vm->cls[C_ByteArray] ? SAVED_BYTES : 0;
        if (!type) FAIL("only numbers, Strings, Symbols, ByteArrays and Booleans can be saved");
        size = om_size(vm, v);
        memcpy(value, om_bytes(vm, v), size < sizeof value ? size : sizeof value);
    } else if (v != OOP_NIL) FAIL("only numbers, Strings, Symbols, ByteArrays and Booleans can be saved");
    const char *error = settings_put(name, n, type, value, size);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(v);
}
PRIM(p_settingName)
{
    Setting s;
    if (!is_int(args[1])) FAIL("the number must be an integer");
    if (oop_int(args[1]) < 1 || !settings_at((uint32_t)oop_int(args[1]) - 1, &s)) ANSWER(OOP_NIL);
    ANSWER(intern(vm, (const char *)s.name, s.name_size));
}

/* Files, in the same flash */
static bool bytes_or_string(const VM *vm, oop o) { return is_obj(o) && om_format(vm, o) == FMT_BYTES; }
PRIM(p_fileAt)
{
    Setting s;
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    ANSWER(file_get(om_bytes(vm, args[1]), om_size(vm, args[1]), &s) ? new_string(vm, C_String, (const char *)s.value, s.value_size) : OOP_NIL);
}
PRIM(p_fileSize)
{
    Setting s;
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    ANSWER(file_get(om_bytes(vm, args[1]), om_size(vm, args[1]), &s) ? int_oop((int32_t)s.value_size) : OOP_NIL);
}
PRIM(p_fileName)
{
    Setting s;
    if (!is_int(args[1])) FAIL("the number must be an integer");
    if (oop_int(args[1]) < 1 || !file_at((uint32_t)oop_int(args[1]) - 1, &s)) ANSWER(OOP_NIL);
    ANSWER(new_string(vm, C_String, (const char *)s.name, s.name_size));
}
PRIM(p_beginFile) /* nil if there is nothing to do */
{
    uint32_t handle;
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    if (!bytes_or_string(vm, args[2])) FAIL("only a String or a ByteArray can be saved in a file");
    const char *error = file_begin(om_bytes(vm, args[1]), om_size(vm, args[1]), om_bytes(vm, args[2]), om_size(vm, args[2]), &handle);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(handle ? int_oop((int32_t)handle) : OOP_NIL);
}
PRIM(p_continueFile) /* where to go on, or nil if that was all */
{
    if (!is_int(args[1]) || oop_int(args[1]) < 0 || !is_int(args[3]) || oop_int(args[3]) < 1) FAIL("expected a file being written, and an index");
    if (!bytes_or_string(vm, args[2])) FAIL("only a String or a ByteArray can be saved in a file");
    uint32_t at = (uint32_t)oop_int(args[3]) - 1, size = om_size(vm, args[2]);
    const char *error = file_continue((uint32_t)oop_int(args[1]), om_bytes(vm, args[2]), size, &at);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(at < size ? int_oop((int32_t)at + 1) : OOP_NIL);
}
PRIM(p_removeFile)
{
    if (!setting_name(vm, args[1])) FAIL("expected a name");
    const char *error = file_remove(om_bytes(vm, args[1]), om_size(vm, args[1]));
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}

/* ---- Table -------------------------------------------------------------
 * A method's primitive number is its position here plus one. */

static const struct { uint8_t cls; const char *selector; PrimFn fn; } table[] = {
    {C_ProtoObject, "==", p_identical},
    {C_ProtoObject, "class", p_class},
    {C_ProtoObject, "identityHash", p_identityHash},
    {C_ProtoObject, "doesNotUnderstand:", p_doesNotUnderstand},
    {C_ProtoObject, "become:", p_become},
    {C_ProtoObject, "instVarAt:", p_instVarAt},
    {C_ProtoObject, "instVarAt:put:", p_instVarAtPut},
    {C_Object, "basicSize", p_basicSize},
    {C_Object, "basicAt:", p_basicAt},
    {C_Object, "basicAt:put:", p_basicAtPut},
    {C_Object, "perform:", p_perform0},
    {C_Object, "perform:with:", p_perform1},
    {C_Object, "perform:with:with:", p_perform2},
    {C_Object, "perform:with:with:with:", p_perform3},
    {C_Object, "perform:withArguments:", p_performWithArguments},
    {C_Behavior, "canUnderstand:", p_canUnderstand},
    {C_Object, "=", p_identical},
    {C_Object, "hash", p_identityHash},
    {C_Object, "printString", p_printString},
    {C_Object, "size", p_size},
    {C_Object, "at:", p_at},
    {C_Object, "at:put:", p_atPut},
    {C_Object, "->", p_associate},
    {C_SmallInteger, "+", p_add},
    {C_SmallInteger, "-", p_sub},
    {C_SmallInteger, "*", p_mul},
    {C_SmallInteger, "/", p_divide},
    {C_SmallInteger, "//", p_floorDiv},
    {C_SmallInteger, "\\\\", p_floorMod},
    {C_SmallInteger, "quo:", p_quo},
    {C_SmallInteger, "=", p_numberEqual},
    {C_SmallInteger, "asFloat", p_asFloat},
    {C_SmallInteger, "printShowingDecimalPlaces:", p_printPlaces},
    {C_Float, "+", p_add},
    {C_Float, "-", p_sub},
    {C_Float, "*", p_mul},
    {C_Float, "/", p_divide},
    {C_Float, "//", p_floorDiv},
    {C_Float, "\\\\", p_floorMod},
    {C_Float, "<", p_lt},
    {C_Float, ">", p_gt},
    {C_Float, "<=", p_le},
    {C_Float, ">=", p_ge},
    {C_Float, "=", p_numberEqual},
    {C_Float, "hash", p_floatHash},
    {C_Float, "truncated", p_truncated},
    {C_Float, "floor", p_floor},
    {C_Float, "ceiling", p_ceiling},
    {C_Float, "rounded", p_rounded},
    {C_Float, "sqrt", p_sqrt},
    {C_Float, "sin", p_sin},
    {C_Float, "cos", p_cos},
    {C_Float, "tan", p_tan},
    {C_Float, "arcSin", p_arcSin},
    {C_Float, "arcCos", p_arcCos},
    {C_Float, "arcTan", p_arcTan},
    {C_Float, "arcTan:", p_arcTan2},
    {C_Float, "exp", p_exp},
    {C_Float, "ln", p_ln},
    {C_Float, "raisedTo:", p_raisedTo},
    {C_Float, "printShowingDecimalPlaces:", p_printPlaces},
    {C_String, "asNumber", p_asNumber},
    {C_SmallInteger, "rem:", p_rem},
    {C_SmallInteger, "<", p_lt},
    {C_SmallInteger, ">", p_gt},
    {C_SmallInteger, "<=", p_le},
    {C_SmallInteger, ">=", p_ge},
    {C_SmallInteger, "bitAnd:", p_bitAnd},
    {C_SmallInteger, "bitOr:", p_bitOr},
    {C_SmallInteger, "bitXor:", p_bitXor},
    {C_SmallInteger, "bitShift:", p_bitShift},
    {C_SmallInteger, "asCharacter", p_asCharacter},
    {C_Character, "value", p_charValue},
    {C_ArrayedCollection, ",", p_concat},
    {C_ArrayedCollection, "replaceFrom:to:with:startingAt:", p_replaceFrom},
    {C_ByteArray, "sumFrom:to:", p_sumFrom},
    {C_ByteArray, "indexOf:from:", p_indexOfFrom},
    {C_ByteArray, "=", p_bytesEqual},
    {C_ByteArray, "hash", p_bytesHash},
    {C_String, "=", p_bytesEqual},
    {C_String, "hash", p_bytesHash},
    {C_String, "asSymbol", p_asSymbol},
    {C_Symbol, "asString", p_symbolAsString},
    {C_Object, "error:", p_error},
    {C_Behavior, "new", p_new},
    {C_Behavior, "new:", p_newSize},
    {C_Behavior, "basicNew", p_basicNew},
    {C_Behavior, "basicNew:", p_basicNewSize},
    {C_Behavior, "allInstances", p_allInstances},
    {C_Behavior, "compile:", p_compile},
    {C_Class, "subclass:", p_subclassKeeping},
    {C_Class, "subclass:instanceVariableNames:", p_subclass},
    {C_Behavior, ">>", p_methodAt},
    {C_Behavior, "selectors", p_selectors},
    {C_Behavior, "removeSelector:", p_removeSelector},
    {C_CompiledMethod, "source", p_source},
    {C_CompiledMethod, "selector", p_methodSelector},
    {C_CompiledMethod, "methodClass", p_methodClass},
    {C_SystemDictionary, "allClasses", p_allClasses},
    {C_BlockClosure, "value", p_value0},
    {C_BlockClosure, "value:", p_value1},
    {C_BlockClosure, "value:value:", p_value2},
    {C_BlockClosure, "value:value:value:", p_value3},
    {C_BlockClosure, "value:value:value:value:", p_value4},
    {C_BlockClosure, "valueWithArguments:", p_valueWithArguments},
    {C_BlockClosure, "numArgs", p_numArgs},
    {C_TranscriptStream, "show:", p_show},
    {C_SystemDictionary, "garbageCollect", p_garbageCollect},
    {C_SystemDictionary, "boardValueOf:", p_boardValue},
    {C_SystemDictionary, "boardTable", p_boardTable},
    {C_SystemDictionary, "pin:mode:", p_pinMode},
    {C_SystemDictionary, "pin:put:", p_pinPut},
    {C_SystemDictionary, "pinAt:", p_pinAt},
    {C_SystemDictionary, "neoPixels:put:", p_neoPixels},
    {C_SystemDictionary, "milliseconds", p_milliseconds},
    {C_SystemDictionary, "microseconds", p_microseconds},
    {C_SystemDictionary, "wait:", p_wait},
    {C_SystemDictionary, "waitForTick:after:", p_waitForTick},
    {C_BlockClosure, "newProcess", p_newProcess},
    {C_BlockClosure, "unwindTo:id:with:", p_unwindTo},
    {C_Object, "halt", p_halt},
    {C_Process, "resume", p_resume},
    {C_Process, "suspend", p_suspend},
    {C_Process, "terminate", p_terminate},
    {C_Process, "priority:", p_setPriority},
    {C_Process, "state", p_processState},
    {C_ProcessorScheduler, "activeProcess", p_activeProcess},
    {C_ProcessorScheduler, "processes", p_processes},
    {C_ProcessorScheduler, "yield", p_yield},
    {C_Semaphore, "wait", p_semaphoreWait},
    {C_Semaphore, "signal", p_semaphoreSignal},
    {C_SystemDictionary, "bytesFree", p_bytesFree},
    {C_SystemDictionary, "objectCount", p_objectCount},
    {C_SystemDictionary, "i2c:hasDeviceAt:", p_i2cHasDeviceAt},
    {C_SystemDictionary, "i2c:address:register:write:read:", p_i2c},
    {C_SystemDictionary, "spi:send:receive:", p_spi},
    {C_SystemDictionary, "spi:sendQuad:from:to:", p_spiQuad},
    {C_SystemDictionary, "soundOn:", p_soundOn},
    {C_SystemDictionary, "sound:from:", p_sound},
    {C_SystemDictionary, "tone:hertz:rate:volume:", p_tone},
    {C_SystemDictionary, "canvas:rectangle:color:", p_drawRectangle},
    {C_SystemDictionary, "canvas:line:color:", p_drawLine},
    {C_SystemDictionary, "canvas:ring:color:", p_drawRing},
    {C_SystemDictionary, "canvas:triangle:color:", p_drawTriangle},
    {C_SystemDictionary, "canvas:gradient:colors:", p_drawGradient},
    {C_SystemDictionary, "canvas:at:jpeg:workspace:", p_drawJpeg},
    {C_SystemDictionary, "canvas:at:color:text:font:", p_drawText},
    {C_SystemDictionary, "widthOf:font:", p_widthOfText},
    {C_SystemDictionary, "canvas:copy:from:", p_drawCanvas},
    {C_SystemDictionary, "uartOpen:signal:", p_uartOpen},
    {C_SystemDictionary, "uartClose:", p_uartClose},
    {C_SystemDictionary, "uart:write:from:", p_uartWrite},
    {C_SystemDictionary, "uart:read:", p_uartRead},
    {C_SystemDictionary, "uartNext:", p_uartNext},
    {C_SystemDictionary, "uartAvailable:", p_uartAvailable},
    {C_SystemDictionary, "pwm:frequency:nanoseconds:", p_pwm},
    {C_SystemDictionary, "pulsesOn:from:to:", p_pulses},
    {C_SystemDictionary, "pulseAt:within:", p_pulseAt},
    {C_SystemDictionary, "pulsePeriodAt:within:", p_periodAt},
    {C_SystemDictionary, "encoderOn:and:", p_encoder},
    {C_SystemDictionary, "encoderAt:", p_encoderAt},
    {C_SystemDictionary, "encoderAt:put:", p_encoderAtPut},
    {C_SystemDictionary, "analogAt:", p_analogAt},
    {C_SystemDictionary, "millivoltsAt:", p_millivoltsAt},
    {C_Exception, "findHandler", p_findHandler},
    {C_Exception, "leaveTo:id:with:", p_leaveTo},
    {C_Exception, "retryAt:id:with:", p_retryAt},
    {C_Exception, "failWith:", p_failWith},
    {C_SystemDictionary, "watchdog:", p_watchdog},
    {C_SystemDictionary, "feedWatchdog", p_feedWatchdog},
    {C_SystemDictionary, "crashAt:", p_crashAt},
    {C_SystemDictionary, "settingAt:", p_settingAt},
    {C_SystemDictionary, "settingAt:put:", p_settingAtPut},
    {C_SystemDictionary, "settingName:", p_settingName},
    {C_SystemDictionary, "fileAt:", p_fileAt},
    {C_SystemDictionary, "fileSize:", p_fileSize},
    {C_SystemDictionary, "fileName:", p_fileName},
    {C_SystemDictionary, "beginFile:with:", p_beginFile},
    {C_SystemDictionary, "continueFile:with:from:", p_continueFile},
    {C_SystemDictionary, "removeFile:", p_removeFile},
    {C_SystemDictionary, "i2cStart:signal:", p_i2cStart},
    {C_SystemDictionary, "i2cFinish:read:", p_i2cFinish},
    {C_SystemDictionary, "socketOpen:readable:writable:", p_socketOpen},
    {C_SystemDictionary, "socketAccept:readable:writable:", p_socketAccept},
    {C_SystemDictionary, "socketState:", p_socketState},
    {C_SystemDictionary, "socket:read:", p_socketRead},
    {C_SystemDictionary, "socket:write:from:", p_socketWrite},
    {C_SystemDictionary, "socketReceive:", p_socketReceive},
    {C_SystemDictionary, "socket:send:to:port:", p_socketSend},
    {C_SystemDictionary, "socketEnds:", p_socketEnds},
    {C_SystemDictionary, "socketClose:", p_socketClose},
    {C_SystemDictionary, "wifiMode:signal:", p_wifiMode},
    {C_SystemDictionary, "wifiJoin:password:", p_wifiJoin},
    {C_SystemDictionary, "wifiHost:password:channel:", p_wifiHost},
    {C_SystemDictionary, "wifiFixAddress:", p_wifiFixAddress},
    {C_SystemDictionary, "wifiLeave", p_wifiLeave},
    {C_SystemDictionary, "wifiChannel:", p_wifiChannel},
    {C_SystemDictionary, "wifiState", p_wifiState},
    {C_SystemDictionary, "wifiProblem", p_wifiProblem},
    {C_SystemDictionary, "wifiAddresses:", p_wifiAddresses},
    {C_SystemDictionary, "wifiScan", p_wifiScan},
    {C_SystemDictionary, "wifiFound", p_wifiFound},
    {C_SystemDictionary, "espNowArrived:sent:", p_espNowStart},
    {C_SystemDictionary, "espNowPeer:key:add:", p_espNowPeer},
    {C_SystemDictionary, "espNowSend:to:", p_espNowSend},
    {C_SystemDictionary, "espNowSent", p_espNowSent},
    {C_SystemDictionary, "espNowReceive", p_espNowReceive},
    {C_SystemDictionary, "bluetoothStart:services:signal:", p_bleStart},
    {C_SystemDictionary, "bluetoothStop", p_bleStop},
    {C_SystemDictionary, "bluetoothNext", p_bleNext},
    {C_SystemDictionary, "bluetoothAddress", p_bleAddress},
    {C_SystemDictionary, "bluetoothAdvertise:", p_bleAdvertise},
    {C_SystemDictionary, "bluetoothScan:active:", p_bleScan},
    {C_SystemDictionary, "bluetoothConnectTo:within:", p_bleConnect},
    {C_SystemDictionary, "bluetoothDisconnect:", p_bleDisconnect},
    {C_SystemDictionary, "bluetoothSet:to:", p_bleSet},
    {C_SystemDictionary, "bluetoothNotify:at:with:", p_bleNotify},
    {C_SystemDictionary, "bluetoothAsk:", p_bleAsk},
    {C_SystemDictionary, "bluetoothRoom:", p_bleRoom},
};
#define NPRIMS (sizeof table / sizeof table[0])

PrimFn prim_lookup(uint32_t n) { return table[n - 1].fn; }

void prim_init(VM *vm)
{
    for (uint32_t i = 0; i < NPRIMS; i++) {
        if (table[i].fn == p_at) vm->prim_at = i + 1;
        if (table[i].fn == p_atPut) vm->prim_at_put = i + 1;
    }
}

uint32_t prim_table_hash(uint32_t h)
{
    for (uint32_t i = 0; i < NPRIMS; i++) {
        h = (h ^ table[i].cls) * 16777619u;
        for (const char *s = table[i].selector; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    }
    return h;
}

void install_method(VM *vm, oop cls, oop selector, oop method)
{
    push(vm, method);
    om_unshare(vm, cls);
    oop dict = om_get(vm, cls, CLASS_METHODS);
    if (dict == OOP_NIL) dict = idict_new(vm);
    vm->sp--;
    om_store(vm, cls, CLASS_METHODS, idict_put(vm, dict, selector, method));
    flush_cache(vm);
}

void install_primitives(VM *vm)
{
    for (uint32_t i = 0; i < NPRIMS; i++) {
        oop cls = vm->cls[table[i].cls];
        oop sel = intern_z(vm, table[i].selector);
        uint32_t argc = selector_args((const uint8_t *)table[i].selector, (uint32_t)strlen(table[i].selector));
        oop m = om_alloc(vm, vm->cls[C_CompiledMethod], FMT_METHOD, METHOD_FIXED * 4);
        om_store(vm, m, METHOD_SHAPE, int_oop((int32_t)(argc << 8 | argc)));
        om_store(vm, m, METHOD_LIMITS, int_oop((int32_t)((i + 1) << 8)));
        om_store(vm, m, METHOD_SELECTOR, sel);
        om_store(vm, m, METHOD_CLASS, cls);
        om_store(vm, m, METHOD_SOURCE, OOP_NIL);
        install_method(vm, cls, sel, m);
    }
}
