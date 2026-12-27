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

static _Noreturn void raise_(VM *vm, int kind, const char *fmt, va_list ap)
{
    vsnprintf(vm->error, sizeof vm->error, fmt, ap);
    vm->error_kind = kind;
    vm->pinned = OOP_NONE;
    vm->compiler_lits = NULL;
    longjmp(*vm->trap, 1);
}

/* Abandon what is running and return to vm_eval / vm_define / vm_new. */
void vm_error(VM *vm, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    raise_(vm, C_Error, fmt, ap);
}
void vm_raise(VM *vm, int kind, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    raise_(vm, kind, fmt, ap);
}

void push(VM *vm, oop o)
{
    if (vm->sp >= STACK_OOPS) vm_raise(vm, ERROR_ROOM, "stack overflow");
    vm->stack[vm->sp++] = o;
}

MethodInfo method_info(const VM *vm, oop m)
{
    uint32_t shape = (uint32_t)oop_int(om_get(vm, m, METHOD_SHAPE));
    uint32_t limits = (uint32_t)oop_int(om_get(vm, m, METHOD_LIMITS));
    return (MethodInfo){
        .nlits = SHAPE_LITS(shape), .nargs = shape >> 8 & 0xF, .ntemps = shape & 0xFF,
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

static inline CacheEntry *cache_entry(VM *vm, oop cls, oop selector)
{
    return &vm->cache[((cls >> 2) * 31 ^ (selector >> 2)) & (CACHE_ENTRIES - 1)];
}

/* The cache entry of the method, or NULL. */
static CacheEntry *find_method(VM *vm, oop start, oop selector)
{
    CacheEntry *e = cache_entry(vm, start, selector);
    if (e->cls == start && e->selector == selector) return e;
    /* Two methods of one loop may share a slot. The older one moves next door. */
    CacheEntry *other = &vm->cache[(uint32_t)(e - vm->cache) ^ 1];
    if (other->cls == start && other->selector == selector) return other;
    vm->cache_misses++;
    for (oop cls = start; cls != OOP_NIL; cls = om_get(vm, cls, CLASS_SUPER)) {
        oop dict = om_get(vm, cls, CLASS_METHODS);
        if (dict == OOP_NIL) continue;
        oop m = idict_get(vm, dict, selector);
        if (m == OOP_NONE) continue;
        /* But not one that was only a guest here, or it would push out what belongs there. */
        if (e->cls && cache_entry(vm, e->cls, e->selector) == e) *other = *e;
        *e = (CacheEntry){start, selector, m, (uint32_t)oop_int(om_get(vm, m, METHOD_SHAPE)),
                          (uint32_t)oop_int(om_get(vm, m, METHOD_LIMITS))};
        return e;
    }
    return NULL;
}

oop lookup(VM *vm, oop start, oop selector)
{
    const CacheEntry *e = find_method(vm, start, selector);
    return e ? e->method : OOP_NONE;
}

/* Everything alive must be on the stack or in the frames. */
void serve_request(VM *vm)
{
    vm->request = false;
    if (vm->serve) vm->serve(vm->serve_ctx, vm);
}

static inline Frame *push_frame(VM *vm, oop method, uint32_t nargs, uint32_t ntemps, uint32_t maxstack, uint32_t code)
{
    if (vm->nframes >= MAX_FRAMES || vm->sp + ntemps + maxstack > STACK_OOPS)
        vm_raise(vm, ERROR_ROOM, "stack overflow (recursion too deep)");
    Frame *f = &vm->frames[vm->nframes];
    *f = (Frame){.method = method, .env = OOP_NIL, .home = (uint16_t)vm->nframes, .code = (uint16_t)code,
                 .base = (uint16_t)(vm->sp - nargs - 1)};
    vm->nframes++;
    for (uint32_t i = nargs; i < ntemps; i++) vm->stack[vm->sp++] = OOP_NIL;
    return f;
}

/* Bytecodes start after the literals. */
static uint32_t code_start(uint32_t shape) { return (METHOD_FIXED + SHAPE_LITS(shape)) * 4; }

static inline void activate(VM *vm, oop method, uint32_t shape, uint32_t limits)
{
    push_frame(vm, method, shape >> 8 & 0xF, shape & 0xFF, limits & 0xFF, code_start(shape));
}

/* The block's stack slot becomes self, so its code runs like a method's. */
void activate_block(VM *vm, uint32_t argc)
{
    oop *slot = &vm->stack[vm->sp - argc - 1];
    const oop *b = om_fields(vm, *slot);
    uint32_t shape = (uint32_t)oop_int(b[BLOCK_SHAPE]), nargs = shape >> 16;
    if (nargs != argc)
        vm_error(vm, "block takes %u argument%s, not %u", nargs, nargs == 1 ? "" : "s", argc);
    Frame *f = push_frame(vm, b[BLOCK_METHOD], nargs, shape >> 8 & 0xFF, shape & 0xFF,
                          code_start((uint32_t)oop_int(om_get(vm, b[BLOCK_METHOD], METHOD_SHAPE))));
    f->is_block = true;
    f->env = b[BLOCK_ENV];
    f->ip = (uint16_t)oop_int(b[BLOCK_START]);
    f->home = (uint16_t)oop_int(b[BLOCK_HOME_INDEX]);
    f->home_id = (uint32_t)oop_int(b[BLOCK_HOME_ID]);
    vm->prim_done = true;
    *slot = b[BLOCK_RECEIVER];
}

/* Ids are only spent on frames that make blocks or deal with exceptions. They
 * wrap after 2^30, by which time a stale block would also have to find the same
 * id at the same frame index to be fooled. */
uint32_t frame_id(VM *vm, Frame *f)
{
    if (f->home_id == 0) {
        vm->last_home_id = vm->last_home_id >= 0x3FFFFFFF ? 1 : vm->last_home_id + 1;
        f->home_id = vm->last_home_id;
    }
    return f->home_id;
}

static oop make_block(VM *vm, Frame *f, const uint8_t *operands, uint32_t start)
{
    uint32_t id = frame_id(vm, f);
    int32_t shape = operands[0] << 16 | operands[1] << 8 | operands[2];
    oop b = om_alloc(vm, vm->cls[C_BlockClosure], FMT_FIXED, BLOCK_SIZE);
    om_store(vm, b, BLOCK_METHOD, f->method);
    om_store(vm, b, BLOCK_RECEIVER, vm->stack[f->base]);
    om_store(vm, b, BLOCK_ENV, f->env);
    om_store(vm, b, BLOCK_START, int_oop((int32_t)start));
    om_store(vm, b, BLOCK_SHAPE, int_oop(shape));
    om_store(vm, b, BLOCK_HOME_INDEX, int_oop(f->home));
    om_store(vm, b, BLOCK_HOME_ID, int_oop((int32_t)id));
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
    for (int again = 0;; again++) {
        const CacheEntry *e = find_method(vm, cls, selector);
        if (!e) {
            /* ProtoObject implements it, so this happens only once. */
            make_message(vm, selector, argc);
            selector = vm->dnu_selector;
            argc = 1;
            cls = class_of(vm, vm->stack[vm->sp - 2]);
            continue;
        }
        uint32_t prim = e->limits >> 8;
        if (!prim) {
            activate(vm, e->method, e->shape, e->limits);
            return;
        }
        oop *args = &vm->stack[vm->sp - argc - 1], result = OOP_NIL;
        vm->prim_error = "primitive failed";
        vm->prim_kind = C_Error;
        vm->prim_done = false;
        vm->resend = OOP_NONE;
        if (!prim_lookup(prim)(vm, args, &result)) {
            char name[64];
            class_name(vm, cls, name, sizeof name);
            vm_raise(vm, vm->prim_kind, "%s>>#%.*s: %s", name, (int)om_size(vm, selector),
                     (const char *)om_bytes(vm, selector), vm->prim_error);
        }
        if (!vm->prim_done) {
            args[0] = result;
            vm->sp -= argc;
            return;
        }
        if (vm->resend == OOP_NONE) return; /* it pushed a frame */
        if (again > 10000) vm_error(vm, "perform: leads to itself");
        selector = vm->resend;
        argc = vm->resend_argc;
        cls = class_of(vm, vm->stack[vm->sp - argc - 1]);
    }
}

/* Usually the field exists, but the receiver of a running method can lose
 * it: its class is changed, or it becomes another object. */
static bool has_field(const VM *vm, oop o, uint32_t i)
{
    Format f = om_format(vm, o);
    return (f == FMT_FIXED || f == FMT_POINTERS) && i < om_size(vm, o);
}

/* Where an element of an Array or similar is; NULL if anything is unusual. */
static inline oop *element(const VM *vm, oop o, oop cls, oop index)
{
    if (!is_obj(o) || !is_int(index)) return NULL;
    ObjHeader *h = om_header(vm, o);
    uint32_t i = (uint32_t)oop_int(index) - 1;
    if ((h->info & 0xF) != FMT_POINTERS || i >= h->info >> 8 || class_fields(vm, cls)) return NULL;
    return (oop *)(h + 1) + i;
}

/* Run until the prompt's bottom frame returns, or it has something to read.
 * This is compiled twice: once for the process that is being stepped, asking
 * step_here before every instruction, and once for all others. */
static inline __attribute__((always_inline)) oop interpret_(VM *vm, const bool stepping)
{
    /* Cached from the top frame and vm->sp. SAVE before anything that can
     * switch frames or allocate, and LOAD after it, because allocation can
     * move method bodies. */
    Frame *f;
    const uint8_t *ip, *code;
    const oop *lits;
    oop *temps, *sp;
#define LOAD() do { \
        f = &vm->frames[vm->nframes - 1]; \
        code = om_bytes(vm, f->method); \
        lits = (const oop *)(const void *)code + METHOD_FIXED; \
        code += f->code; \
        ip = code + f->ip; \
        temps = &vm->stack[f->base + 1]; \
        sp = &vm->stack[vm->sp]; \
    } while (0)
#define SAVE() (f->ip = (uint16_t)(ip - code), vm->sp = (uint32_t)(sp - vm->stack))
    /* activate() reserved maxstack slots, so these need no check. */
#define PUSH(x) (*sp = (x), sp++)
#define TOP (sp[-1])

/* After every send, with everything saved. This is where processes switch. */
#define CALLED() do { \
        if (__builtin_expect(vm->attention, 0) && !attend(vm)) return vm->answer; \
        LOAD(); \
    } while (0)
/* Every loop comes here. */
#define LOOPED() do { \
        if (__builtin_expect(vm->attention, 0)) { \
            SAVE(); \
            CALLED(); \
        } \
    } while (0)
/* The bottom frame has returned. */
#define ENDED(result) do { \
        if (vm->active == vm->prompt) return result; \
        vm->answer = result; \
        process_ended(vm); \
        vm->attention = true; \
        CALLED(); \
    } while (0)

    LOAD();
    for (;;) {
        if (stepping) {
            SAVE();
            if (step_here(vm)) CALLED();
        }
        switch ((Opcode)*ip++) {
        case OP_PUSH_LIT: PUSH(lits[*ip++]); break;
        case OP_PUSH_INT8: PUSH(int_oop((int8_t)*ip++)); break;
        case OP_PUSH_NIL: PUSH(OOP_NIL); break;
        case OP_PUSH_TRUE: PUSH(OOP_TRUE); break;
        case OP_PUSH_FALSE: PUSH(OOP_FALSE); break;
        case OP_PUSH_SELF: PUSH(temps[-1]); break;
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
        case OP_POP: sp--; break;
        case OP_SEND: {
            oop selector = lits[ip[0]];
            uint32_t argc = ip[1];
            ip += 2;
            oop cls = class_of(vm, sp[-(int32_t)argc - 1]);
            const CacheEntry *e = cache_entry(vm, cls, selector);
            if (e->cls == cls && e->selector == selector) {
                uint32_t prim = e->limits >> 8;
                if (!prim) {
                    SAVE();
                    activate(vm, e->method, e->shape, e->limits);
                    CALLED();
                    break;
                }
                /* Element access in Arrays and the like, when all is well;
                 * the primitives handle everything else. */
                if (prim == vm->prim_at) {
                    oop *field = element(vm, sp[-2], cls, sp[-1]);
                    if (field) {
                        sp--;
                        TOP = *field;
                        break;
                    }
                } else if (prim == vm->prim_at_put && om_in_ram(vm, sp[-3] >> 2)) {
                    oop *field = element(vm, sp[-3], cls, sp[-2]);
                    if (field) {
                        oop v = TOP;
                        om_store(vm, sp[-3], (uint32_t)(field - om_fields(vm, sp[-3])), v);
                        sp -= 2;
                        TOP = v;
                        break;
                    }
                }
            }
            SAVE();
            send(vm, cls, selector, argc);
            CALLED();
            break;
        }
        case OP_SEND_SUPER: {
            oop selector = lits[ip[0]];
            uint32_t argc = ip[1];
            ip += 2;
            SAVE();
            send(vm, om_get(vm, om_get(vm, f->method, METHOD_CLASS), CLASS_SUPER), selector, argc);
            CALLED();
            break;
        }
        case OP_SEND_SPECIAL: {
            SpecialSelector op = (SpecialSelector)*ip++;
            oop a = sp[-2], b = sp[-1];
            bool yes;
            if (a & b & 1) { /* both are SmallIntegers; the tag does not disturb their order */
                int32_t r;
                oop o;
                switch (op) {
                case SP_ADD:
                    if (__builtin_add_overflow((int32_t)a, (int32_t)(b - 1), &r)) goto ordinary;
                    sp--;
                    TOP = (oop)r;
                    continue;
                case SP_SUB:
                    if (__builtin_sub_overflow((int32_t)a, (int32_t)(b - 1), &r)) goto ordinary;
                    sp--;
                    TOP = (oop)r;
                    continue;
                case SP_LT: yes = (int32_t)a < (int32_t)b; break;
                case SP_GT: yes = (int32_t)a > (int32_t)b; break;
                case SP_LE: yes = (int32_t)a <= (int32_t)b; break;
                case SP_GE: yes = (int32_t)a >= (int32_t)b; break;
                case SP_EQ: case SP_IDENT: yes = a == b; break;
                case SP_NE: yes = a != b; break;
                default:
                    if (!int_op(op, oop_int(a), oop_int(b), &o)) goto ordinary;
                    sp--;
                    TOP = o;
                    continue;
                }
            } else if (op == SP_IDENT) {
                yes = a == b;
            } else if ((is_float(a) || is_float(b)) && is_number(a) && is_number(b)) {
                oop o;
                if (!float_op(op, a, b, &o)) goto ordinary; /* that says why */
                yes = o == OOP_TRUE;
                if (!yes && o != OOP_FALSE) {
                    sp--;
                    TOP = o;
                    continue;
                }
            } else {
            ordinary:
                SAVE();
                send(vm, class_of(vm, a), vm->special[op], 1);
                CALLED();
                break;
            }
            /* Usually a conditional jump comes next. Do it at once. */
            if (*ip == OP_JUMP_FALSE) {
                int16_t distance = (int16_t)(ip[1] | ip[2] << 8);
                sp -= 2;
                ip += 3;
                if (yes) break;
                ip += distance;
                if (distance < 0) LOOPED();
                break;
            }
            sp--;
            TOP = bool_oop(yes);
            break;
        }
        case OP_PUSH_FIELD: case OP_STORE_FIELD: {
            oop self = temps[-1];
            if (!has_field(vm, self, *ip)) {
                SAVE();
                vm_error(vm, "this method uses an instance variable that was removed");
            }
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
            for (uint32_t i = 0; i < n; i++) om_store(vm, a, i, sp[(int32_t)i - (int32_t)n]);
            vm->sp -= n;
            LOAD();
            PUSH(a);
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
            LOAD();
            PUSH(b);
            break;
        }
        case OP_JUMP: case OP_JUMP_TRUE: case OP_JUMP_FALSE: case OP_JUMP_NIL: case OP_JUMP_NOT_NIL: {
            Opcode op = (Opcode)ip[-1];
            int16_t distance = (int16_t)(ip[0] | ip[1] << 8);
            ip += 2;
            if (op != OP_JUMP) {
                oop v = *--sp;
                bool jump;
                if (op == OP_JUMP_NIL) jump = v == OOP_NIL;
                else if (op == OP_JUMP_NOT_NIL) jump = v != OOP_NIL;
                else if (v == OOP_TRUE) jump = op == OP_JUMP_TRUE;
                else if (v == OOP_FALSE) jump = op == OP_JUMP_FALSE;
                else {
                    SAVE();
                    not_boolean(vm, v);
                }
                if (!jump) break;
            }
            ip += distance;
            if (distance < 0) LOOPED();
            break;
        }
        case OP_RETURN_HOME: {
            uint32_t home = f->home;
            /* A block whose method is gone can itself be running at the
             * method's old index, hence the is_block test. */
            if (home >= vm->nframes || vm->frames[home].is_block || vm->frames[home].home_id != f->home_id) {
                SAVE();
                vm_error(vm, "cannot return: the method that created this block has already returned");
            }
            oop result = TOP;
            bool cleanup = false;
            for (uint32_t i = home + 1; i < vm->nframes; i++) cleanup |= !vm->frames[i].is_block && unwinds(vm, vm->frames[i].method);
            if (cleanup) {
                SAVE();
                unwind(vm, home, (int32_t)f->home_id, result);
                CALLED();
                break;
            }
            vm->sp = vm->frames[home].base;
            vm->nframes = home;
            if (vm->nframes == 0) {
                ENDED(result);
                break;
            }
            LOAD();
            PUSH(result);
            break;
        }
        case OP_RETURN_TOP: {
            oop result = TOP;
            vm->sp = f->base;
            vm->nframes--;
            if (vm->nframes == 0) {
                ENDED(result);
                break;
            }
            LOAD();
            PUSH(result);
            break;
        }
        default:
#ifdef NDEBUG
            __builtin_unreachable(); /* saves a test for every bytecode */
#else
            vm_raise(vm, ERROR_FINAL, "bad bytecode %u", ip[-1]);
#endif
        }
    }
}

static __attribute__((noinline)) oop interpret_steps(VM *vm) { return interpret_(vm, true); }
static __attribute__((noinline)) oop interpret_fast(VM *vm) { return interpret_(vm, false); }
static oop interpret(VM *vm)
{
    for (;;) {
        vm->shift = false;
        vm->stepping = vm->active && vm->active == vm->stepper;
        oop answer = vm->stepping ? interpret_steps(vm) : interpret_fast(vm);
        if (!vm->shift) return answer;
    }
}

void activate_method(VM *vm, oop method)
{
    activate(vm, method, (uint32_t)oop_int(om_get(vm, method, METHOD_SHAPE)), (uint32_t)oop_int(om_get(vm, method, METHOD_LIMITS)));
}

oop vm_run(VM *vm, oop method, oop receiver)
{
    push(vm, receiver);
    activate_method(vm, method);
    return interpret(vm);
}

oop vm_continue(VM *vm)
{
    vm->shift = false;
    return attend(vm) || vm->shift ? interpret(vm) : vm->answer;
}
