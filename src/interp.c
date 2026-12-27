/* The bytecode interpreter.
 *
 * Activations live on vm->stack and vm->frames, not in the heap. A frame's
 * slice of the stack is: receiver, arguments, temporaries, then the
 * evaluation stack. A send leaves receiver and arguments exactly where the
 * new frame wants them, so calling copies nothing.
 */
#include "vm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char *const special_names[SP_COUNT] = {
    "+", "-", "*", "<", ">", "<=", ">=", "=", "~=", "==", "//", "\\\\",
};

/* Must agree with the operands described in vm.h. */
const uint8_t operand_bytes[OP_COUNT] = {
    [OP_PUSH_LIT] = 1, [OP_PUSH_INT8] = 1, [OP_PUSH_TEMP] = 1, [OP_STORE_TEMP] = 1,
    [OP_PUSH_GLOBAL] = 1, [OP_STORE_GLOBAL] = 1, [OP_SEND] = 2, [OP_SEND_SPECIAL] = 1,
    [OP_SEND_SUPER] = 2, [OP_PUSH_FIELD] = 1, [OP_STORE_FIELD] = 1, [OP_NEW_ENV] = 1,
    [OP_PUSH_ENV] = 2, [OP_STORE_ENV] = 2, [OP_PUSH_BLOCK] = 5, [OP_JUMP] = 2,
    [OP_JUMP_TRUE] = 2, [OP_JUMP_FALSE] = 2, [OP_JUMP_NIL] = 2, [OP_JUMP_NOT_NIL] = 2,
    [OP_MAKE_ARRAY] = 1,
};

/* Abandon what is running and return to vm_eval / vm_define / vm_new. */
void vm_error(VM *vm, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(vm->error, sizeof vm->error, fmt, ap);
    va_end(ap);
    vm->pinned = OOP_NONE;
    vm->compiler_lits = NULL;
    longjmp(vm->trap, 1);
}

void push(VM *vm, oop o)
{
    if (vm->sp >= STACK_OOPS) vm_error(vm, "stack overflow");
    vm->stack[vm->sp++] = o;
}

MethodInfo method_info(const VM *vm, oop m)
{
    uint32_t shape = (uint32_t)oop_int(om_get(vm, m, METHOD_SHAPE));
    uint32_t limits = (uint32_t)oop_int(om_get(vm, m, METHOD_LIMITS));
    return (MethodInfo){
        .nlits = shape >> 12, .nargs = shape >> 8 & 0xF, .ntemps = shape & 0xFF,
        .prim = limits >> 8, .maxstack = limits & 0xFF,
    };
}

/* Integer arithmetic shared by the fast path and the primitives. Returns
 * false if the result is not a SmallInteger. */
bool int_op(SpecialSelector op, int32_t a, int32_t b, oop *result)
{
    int64_t r;
    switch (op) {
    case SP_ADD: r = (int64_t)a + b; break;
    case SP_SUB: r = (int64_t)a - b; break;
    case SP_MUL: r = (int64_t)a * b; break;
    case SP_FLOORDIV:
        if (b == 0) return false;
        r = a / b;
        if (a % b != 0 && (a < 0) != (b < 0)) r--;
        break;
    case SP_FLOORMOD:
        if (b == 0) return false;
        r = a % b;
        if (r != 0 && (r < 0) != (b < 0)) r += b;
        break;
    case SP_LT: *result = bool_oop(a < b); return true;
    case SP_GT: *result = bool_oop(a > b); return true;
    case SP_LE: *result = bool_oop(a <= b); return true;
    case SP_GE: *result = bool_oop(a >= b); return true;
    case SP_EQ: case SP_IDENT: *result = bool_oop(a == b); return true;
    case SP_NE: *result = bool_oop(a != b); return true;
    default: return false;
    }
    if (!int_fits(r)) return false;
    *result = int_oop((int32_t)r);
    return true;
}

void flush_cache(VM *vm) { memset(vm->cache, 0, sizeof vm->cache); }

oop lookup(VM *vm, oop start, oop selector)
{
    CacheEntry *e = &vm->cache[((start >> 2) * 31 ^ (selector >> 2)) & (CACHE_ENTRIES - 1)];
    if (e->cls == start && e->selector == selector) return e->method;
    vm->cache_misses++;
    for (oop cls = start; cls != OOP_NIL; cls = om_get(vm, cls, CLASS_SUPER)) {
        oop dict = om_get(vm, cls, CLASS_METHODS);
        if (dict == OOP_NIL) continue;
        oop m = idict_get(vm, dict, selector);
        if (m == OOP_NONE) continue;
        *e = (CacheEntry){start, selector, m};
        return m;
    }
    return OOP_NONE;
}

/* Bytecodes start after the literals; frame ips are offsets from there. */
static uint32_t code_offset(const MethodInfo *mi) { return (METHOD_FIXED + mi->nlits) * 4; }

static void check_interrupt(VM *vm)
{
    if (!vm->interrupt) return;
    vm->interrupt = false;
    vm_error(vm, "interrupted");
}

static Frame *push_frame(VM *vm, oop method, uint32_t nargs, uint32_t ntemps, uint32_t maxstack)
{
    check_interrupt(vm);
    if (vm->nframes >= MAX_FRAMES || vm->sp + ntemps + maxstack > STACK_OOPS)
        vm_error(vm, "stack overflow (recursion too deep)");
    Frame *f = &vm->frames[vm->nframes];
    *f = (Frame){.method = method, .env = OOP_NIL, .home = (uint16_t)vm->nframes,
                 .base = (uint16_t)(vm->sp - nargs - 1)};
    vm->nframes++;
    for (uint32_t i = nargs; i < ntemps; i++) vm->stack[vm->sp++] = OOP_NIL;
    return f;
}

static void activate(VM *vm, oop method, const MethodInfo *mi)
{
    push_frame(vm, method, mi->nargs, mi->ntemps, mi->maxstack);
}

/* The block's stack slot becomes self, so its code runs like a method's. */
void activate_block(VM *vm, uint32_t argc)
{
    oop *slot = &vm->stack[vm->sp - argc - 1];
    const oop *b = om_fields(vm, *slot);
    uint32_t shape = (uint32_t)oop_int(b[BLOCK_SHAPE]), nargs = shape >> 16;
    if (nargs != argc)
        vm_error(vm, "block takes %u argument%s, not %u", nargs, nargs == 1 ? "" : "s", argc);
    Frame *f = push_frame(vm, b[BLOCK_METHOD], nargs, shape >> 8 & 0xFF, shape & 0xFF);
    f->is_block = true;
    f->env = b[BLOCK_ENV];
    f->ip = (uint16_t)oop_int(b[BLOCK_START]);
    f->home = (uint16_t)oop_int(b[BLOCK_HOME_INDEX]);
    f->home_id = (uint32_t)oop_int(b[BLOCK_HOME_ID]);
    vm->prim_done = true;
    *slot = b[BLOCK_RECEIVER];
}

static oop make_block(VM *vm, Frame *f, const uint8_t *operands, uint32_t start)
{
    /* Ids are only spent on frames that make blocks. They wrap after 2^30,
     * by which time a stale block would also have to find the same id at
     * the same frame index to be fooled. */
    if (f->home_id == 0) {
        vm->last_home_id = vm->last_home_id >= 0x3FFFFFFF ? 1 : vm->last_home_id + 1;
        f->home_id = vm->last_home_id;
    }
    int32_t shape = operands[0] << 16 | operands[1] << 8 | operands[2];
    oop b = om_alloc(vm, vm->cls[C_BlockClosure], FMT_FIXED, BLOCK_SIZE);
    om_store(vm, b, BLOCK_METHOD, f->method);
    om_store(vm, b, BLOCK_RECEIVER, vm->stack[f->base]);
    om_store(vm, b, BLOCK_ENV, f->env);
    om_store(vm, b, BLOCK_START, int_oop((int32_t)start));
    om_store(vm, b, BLOCK_SHAPE, int_oop(shape));
    om_store(vm, b, BLOCK_HOME_INDEX, int_oop(f->home));
    om_store(vm, b, BLOCK_HOME_ID, int_oop((int32_t)f->home_id));
    return b;
}

static _Noreturn void not_boolean(VM *vm, oop o)
{
    char name[64];
    class_name(vm, class_of(vm, o), name, sizeof name);
    vm_error(vm, "%s is not a Boolean", name);
}

/* Turn the message on the stack into doesNotUnderstand: aMessage. */
static void make_message(VM *vm, oop selector, uint32_t argc)
{
    oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, argc);
    for (uint32_t i = 0; i < argc; i++) om_store(vm, a, i, vm->stack[vm->sp - argc + i]);
    vm->sp -= argc;
    push(vm, a);
    oop m = om_alloc(vm, vm->cls[C_Message], FMT_FIXED, MESSAGE_SIZE);
    om_store(vm, m, MESSAGE_SELECTOR, selector);
    om_store(vm, m, MESSAGE_ARGUMENTS, a);
    vm->stack[vm->sp - 1] = m;
}

/* cls is where lookup starts: the receiver's class, except for super.
 * Loops when one message turns into another, so that no chain of perform:
 * can use up the C stack. */
static void send(VM *vm, oop cls, oop selector, uint32_t argc)
{
    for (;;) {
        oop method = lookup(vm, cls, selector);
        if (method == OOP_NONE) {
            /* ProtoObject implements it, so this happens only once. */
            make_message(vm, selector, argc);
            selector = vm->dnu_selector;
            argc = 1;
            cls = class_of(vm, vm->stack[vm->sp - 2]);
            continue;
        }
        MethodInfo mi = method_info(vm, method);
        if (!mi.prim) {
            activate(vm, method, &mi);
            return;
        }
        oop *args = &vm->stack[vm->sp - argc - 1], result = OOP_NIL;
        vm->prim_error = "primitive failed";
        vm->prim_done = false;
        vm->resend = OOP_NONE;
        if (!prim_lookup(mi.prim)(vm, args, &result)) {
            char name[64];
            class_name(vm, cls, name, sizeof name);
            vm_error(vm, "%s>>#%.*s: %s", name, (int)om_size(vm, selector),
                     (const char *)om_bytes(vm, selector), vm->prim_error);
        }
        if (!vm->prim_done) {
            args[0] = result;
            vm->sp -= argc;
            return;
        }
        if (vm->resend == OOP_NONE) return; /* it pushed a frame */
        check_interrupt(vm);
        selector = vm->resend;
        argc = vm->resend_argc;
        cls = class_of(vm, vm->stack[vm->sp - argc - 1]);
    }
}

/* Usually the field exists, but the receiver of a running method can lose
 * it: its class is changed, or it becomes another object. */
static void check_field(VM *vm, oop o, uint32_t i)
{
    Format f = om_format(vm, o);
    if ((f != FMT_FIXED && f != FMT_POINTERS) || i >= om_size(vm, o))
        vm_error(vm, "this method uses an instance variable that was removed");
}

/* Run until the bottom frame returns. */
static oop interpret(VM *vm)
{
    MethodInfo mi;
    /* Cached from the top frame. Reloaded after anything that can switch
     * frames or allocate, because allocation can move method bodies. */
    Frame *f;
    const uint8_t *ip;
    const oop *lits;
    oop *temps;
    const uint8_t *code;
#define LOAD() do { \
        f = &vm->frames[vm->nframes - 1]; \
        mi = method_info(vm, f->method); \
        lits = om_fields(vm, f->method) + METHOD_FIXED; \
        code = om_bytes(vm, f->method) + code_offset(&mi); \
        ip = code + f->ip; \
        temps = &vm->stack[f->base + 1]; \
    } while (0)
#define SAVE() (f->ip = (uint16_t)(ip - code))
    /* activate() reserved maxstack slots, so these need no check. */
#define PUSH(x) (vm->stack[vm->sp] = (x), vm->sp++)
#define TOP (vm->stack[vm->sp - 1])

    LOAD();
    for (;;) {
        switch ((Opcode)*ip++) {
        case OP_PUSH_LIT: PUSH(lits[*ip++]); break;
        case OP_PUSH_INT8: PUSH(int_oop((int8_t)*ip++)); break;
        case OP_PUSH_NIL: PUSH(OOP_NIL); break;
        case OP_PUSH_TRUE: PUSH(OOP_TRUE); break;
        case OP_PUSH_FALSE: PUSH(OOP_FALSE); break;
        case OP_PUSH_SELF: PUSH(vm->stack[f->base]); break;
        case OP_PUSH_TEMP: PUSH(temps[*ip++]); break;
        case OP_STORE_TEMP: temps[*ip++] = TOP; break;
        case OP_PUSH_GLOBAL: PUSH(om_get(vm, lits[*ip++], ASSOC_VALUE)); break;
        case OP_STORE_GLOBAL: {
            oop assoc = lits[*ip++];
            if (!om_in_ram(vm, assoc >> 2)) {
                SAVE();
                om_unshare(vm, assoc);
                LOAD();
            }
            om_store(vm, assoc, ASSOC_VALUE, TOP);
            break;
        }
        case OP_DUP: { oop t = TOP; PUSH(t); break; }
        case OP_POP: vm->sp--; break;
        case OP_SEND: {
            oop selector = lits[ip[0]];
            uint32_t argc = ip[1];
            ip += 2;
            SAVE();
            send(vm, class_of(vm, vm->stack[vm->sp - argc - 1]), selector, argc);
            LOAD();
            break;
        }
        case OP_SEND_SUPER: {
            oop selector = lits[ip[0]];
            uint32_t argc = ip[1];
            ip += 2;
            SAVE();
            send(vm, om_get(vm, om_get(vm, f->method, METHOD_CLASS), CLASS_SUPER), selector, argc);
            LOAD();
            break;
        }
        case OP_SEND_SPECIAL: {
            SpecialSelector op = (SpecialSelector)*ip++;
            oop *a = &vm->stack[vm->sp - 2];
            oop r;
            if (op == SP_IDENT) {
                a[0] = bool_oop(a[0] == a[1]);
                vm->sp--;
            } else if (is_int(a[0]) && is_int(a[1]) && int_op(op, oop_int(a[0]), oop_int(a[1]), &r)) {
                a[0] = r;
                vm->sp--;
            } else {
                SAVE();
                send(vm, class_of(vm, a[0]), vm->special[op], 1);
                LOAD();
            }
            break;
        }
        case OP_PUSH_FIELD: case OP_STORE_FIELD: {
            oop self = vm->stack[f->base];
            check_field(vm, self, *ip);
            uint32_t field = *ip++;
            if (ip[-2] == OP_PUSH_FIELD) {
                PUSH(om_get(vm, self, field));
                break;
            }
            if (!om_in_ram(vm, self >> 2)) {
                SAVE();
                om_unshare(vm, self);
                LOAD();
            }
            om_store(vm, self, field, TOP);
            break;
        }
        case OP_MAKE_ARRAY: {
            uint32_t n = *ip++;
            SAVE();
            oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
            for (uint32_t i = 0; i < n; i++) om_store(vm, a, i, vm->stack[vm->sp - n + i]);
            vm->sp -= n;
            PUSH(a);
            LOAD();
            break;
        }
        case OP_NEW_ENV: {
            uint32_t n = *ip++;
            SAVE();
            oop env = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n + 1);
            om_store(vm, env, 0, f->env);
            f->env = env;
            LOAD();
            break;
        }
        case OP_POP_ENV: f->env = om_get(vm, f->env, 0); break;
        case OP_PUSH_ENV: case OP_STORE_ENV: {
            oop env = f->env;
            for (uint32_t n = ip[0]; n > 0; n--) env = om_get(vm, env, 0);
            if (ip[-1] == OP_PUSH_ENV) PUSH(om_get(vm, env, ip[1]));
            else om_store(vm, env, ip[1], TOP);
            ip += 2;
            break;
        }
        case OP_PUSH_BLOCK: {
            uint32_t start = (uint32_t)(ip + 5 - code);
            const uint8_t *operands = ip;
            ip += 5 + (ip[3] | ip[4] << 8);
            SAVE();
            oop b = make_block(vm, f, operands, start);
            PUSH(b);
            LOAD();
            break;
        }
        case OP_JUMP: case OP_JUMP_TRUE: case OP_JUMP_FALSE: case OP_JUMP_NIL: case OP_JUMP_NOT_NIL: {
            Opcode op = (Opcode)ip[-1];
            int16_t distance = (int16_t)(ip[0] | ip[1] << 8);
            ip += 2;
            if (op != OP_JUMP) {
                oop v = vm->stack[--vm->sp];
                bool jump;
                if (op == OP_JUMP_NIL) jump = v == OOP_NIL;
                else if (op == OP_JUMP_NOT_NIL) jump = v != OOP_NIL;
                else if (v == OOP_TRUE) jump = op == OP_JUMP_TRUE;
                else if (v == OOP_FALSE) jump = op == OP_JUMP_FALSE;
                else not_boolean(vm, v);
                if (!jump) break;
            }
            if (distance < 0) check_interrupt(vm); /* every loop comes here */
            ip += distance;
            break;
        }
        case OP_RETURN_HOME: {
            uint32_t home = f->home;
            /* A block whose method is gone can itself be running at the
             * method's old index, hence the is_block test. */
            if (home >= vm->nframes || vm->frames[home].is_block || vm->frames[home].home_id != f->home_id)
                vm_error(vm, "cannot return: the method that created this block has already returned");
            oop result = TOP;
            vm->sp = vm->frames[home].base;
            vm->nframes = home;
            if (vm->nframes == 0) return result;
            PUSH(result);
            LOAD();
            break;
        }
        case OP_RETURN_TOP: {
            oop result = TOP;
            vm->sp = f->base;
            vm->nframes--;
            if (vm->nframes == 0) return result;
            PUSH(result);
            LOAD();
            break;
        }
        default: vm_error(vm, "bad bytecode %u", ip[-1]);
        }
    }
}

oop vm_run(VM *vm, oop method, oop receiver)
{
    MethodInfo mi = method_info(vm, method);
    push(vm, receiver);
    activate(vm, method, &mi);
    return interpret(vm);
}

oop vm_perform(VM *vm, oop receiver, oop selector)
{
    push(vm, receiver);
    send(vm, class_of(vm, receiver), selector, 0);
    return vm->nframes ? interpret(vm) : vm->stack[vm->sp - 1]; /* it may have been a primitive */
}
