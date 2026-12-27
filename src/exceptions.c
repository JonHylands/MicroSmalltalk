/* Exceptions: on:do: and signal.
 *
 * Both are ordinary methods, which the VM knows by a flag in their shape. signal
 * asks the VM for the nearest on:do: below it whose class fits, and runs its
 * handler block on top of everything, so that the handler can still decide how to
 * go on. That is always by unwinding: to the on:do:, whose value is then the
 * handler's, or to the signal, whose value is what it is resumed with.
 *
 * An error in the VM or in a primitive only becomes an exception if there is an
 * on:do: for it. Otherwise it takes the old way and needs no memory. */
#include "vm.h"

#include <string.h>

/* What an exception refers to while it is handled, an Array. */
enum {
    CONTEXT_ACTION,                      /* the handler block */
    CONTEXT_HANDLER, CONTEXT_HANDLER_ID, /* frame of the on:do: */
    CONTEXT_SIGNAL, CONTEXT_SIGNAL_ID,   /* and of the signal, or nil */
    CONTEXT_OUTER,                       /* the one before, if a handler passes it on */
    CONTEXT_SIZE
};
#define SPARE_FRAMES 16 /* for running a handler */
#define SPARE_STACK 128

static uint32_t shape(const VM *vm, uint32_t frame) { return (uint32_t)oop_int(om_get(vm, vm->frames[frame].method, METHOD_SHAPE)); }
bool handles(const VM *vm, uint32_t frame) { return !vm->frames[frame].is_block && (shape(vm, frame) & METHOD_HANDLER); }

static bool fits(const VM *vm, oop cls, oop wanted)
{
    if (!is_obj(wanted)) return false;
    if (class_of(vm, wanted) != vm->cls[C_ExceptionSet]) return inherits_from(vm, cls, wanted);
    oop all = om_get(vm, wanted, EXCEPTIONSET_CLASSES);
    if (!is_obj(all) || om_format(vm, all) != FMT_POINTERS) return false;
    for (uint32_t i = 0; i < om_size(vm, all); i++)
        if (inherits_from(vm, cls, om_get(vm, all, i))) return true;
    return false;
}

/* The nearest on:do: for this class among the frames below `from`, or -1. */
static int32_t search(const VM *vm, uint32_t from, oop cls)
{
    for (uint32_t i = from; i-- > 0;) {
        const Frame *f = &vm->frames[i];
        if (f->is_block) continue;
        uint32_t flags = shape(vm, i);
        const oop *slots = &vm->stack[f->base];
        if ((flags & METHOD_HANDLER) && slots[HANDLER_DONE] == OOP_NIL && fits(vm, cls, slots[HANDLER_CLASS])) return (int32_t)i;
        if (flags & METHOD_SIGNAL) {
            /* This is in a handler. It does not handle its own exceptions, nor
             * does what is inside of its on:do:. */
            oop context = slots[1];
            if (context != OOP_NIL && (uint32_t)oop_int(om_get(vm, context, CONTEXT_HANDLER)) < i) i = (uint32_t)oop_int(om_get(vm, context, CONTEXT_HANDLER));
        }
        if (flags & METHOD_UNWIND) {
            /* While a process ends, nobody outside of a cleanup block gets to know. */
            oop goal = slots[1 + UNWIND_GOAL];
            if (slots[1 + UNWIND_DONE] != OOP_NIL && is_int(goal) && oop_int(goal) <= UNWIND_TERMINATE && oop_int(goal) >= UNWIND_ABORT) return -1;
        }
    }
    return -1;
}

/* The exception must be reachable. */
static oop make_context(VM *vm, oop exception, uint32_t handler, int32_t signal)
{
    om_unshare(vm, exception);
    oop c = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, CONTEXT_SIZE);
    Frame *f = &vm->frames[handler];
    om_store(vm, c, CONTEXT_ACTION, vm->stack[f->base + HANDLER_ACTION]);
    om_store(vm, c, CONTEXT_HANDLER, int_oop((int32_t)handler));
    om_store(vm, c, CONTEXT_HANDLER_ID, int_oop((int32_t)frame_id(vm, f)));
    if (signal >= 0) {
        om_store(vm, c, CONTEXT_SIGNAL, int_oop(signal));
        om_store(vm, c, CONTEXT_SIGNAL_ID, int_oop((int32_t)frame_id(vm, &vm->frames[signal])));
    }
    oop before = om_get(vm, exception, EXCEPTION_CONTEXT);
    if (before != OOP_NIL) { /* unless that is over, and the exception used again */
        uint32_t i = (uint32_t)oop_int(om_get(vm, before, CONTEXT_HANDLER));
        if (i < vm->nframes && vm->frames[i].home_id == (uint32_t)oop_int(om_get(vm, before, CONTEXT_HANDLER_ID))) om_store(vm, c, CONTEXT_OUTER, before);
    }
    om_store(vm, exception, EXCEPTION_CONTEXT, c);
    return c;
}

bool find_handler(VM *vm, oop exception, oop *context)
{
    uint32_t top = vm->nframes - 1;
    int32_t handler = search(vm, top, class_of(vm, exception));
    if (handler < 0) return false;
    *context = make_context(vm, exception, (uint32_t)handler, (int32_t)top);
    return true;
}

void handle_here(VM *vm, uint32_t frame, oop exception)
{
    const Frame *f = &vm->frames[frame];
    oop *slots = &vm->stack[f->base], action = slots[HANDLER_ACTION];
    slots[HANDLER_DONE] = OOP_TRUE; /* it is not for what goes wrong from here on */
    vm->nframes = frame + 1;
    vm->sp = f->base + HANDLER_TEMPS;
    if (!is_obj(action) || class_of(vm, action) != vm->cls[C_BlockClosure]) vm_error(vm, "the handler of on:do: must be a block");
    push(vm, action);
    uint32_t nargs = (uint32_t)oop_int(om_get(vm, action, BLOCK_SHAPE)) >> 16 ? 1 : 0;
    if (nargs) push(vm, exception);
    activate_block(vm, nargs);
}

typedef struct { oop cls, exception, method; uint32_t handler; bool unwind_first; const char *text; } Signal;
static void make_exception(VM *vm, void *ctx)
{
    Signal *s = ctx;
    vm->use_reserve = true; /* a little, and only until this returns */
    oop e = om_alloc(vm, s->cls, FMT_FIXED, class_fields(vm, s->cls));
    push(vm, e);
    om_store(vm, e, EXCEPTION_TEXT, new_string(vm, C_String, s->text, (uint32_t)strlen(s->text)));
    if (s->unwind_first) make_context(vm, e, s->handler, -1);
    s->method = lookup(vm, s->cls, intern_z(vm, "signal"));
    s->exception = e;
}

bool error_handled(VM *vm)
{
    char text[sizeof vm->error];
    int kind = vm->error_kind;
    if (kind == ERROR_FINAL || !vm->prompt || !vm->nframes) return false;
    Signal s = {.cls = vm->cls[kind == ERROR_ROOM ? C_Error : kind], .text = text};
    int32_t handler = search(vm, vm->nframes, s.cls);
    if (handler < 0) return false;
    s.handler = (uint32_t)handler;
    s.unwind_first = kind == ERROR_ROOM || vm->nframes + SPARE_FRAMES > MAX_FRAMES || vm->sp + SPARE_STACK > STACK_OOPS;
    strcpy(text, vm->error);
    bool ok = vm_inside(vm, make_exception, &s);
    vm->use_reserve = false;
    if (!ok || s.method == OOP_NONE) {
        strcpy(vm->error, text);
        return false;
    }
    /* Nothing below allocates before the exception is on the stack. */
    vm->incomplete = vm->in_string = false; /* if it was a compiler that failed */
    process_ready(vm);
    if (s.unwind_first) {
        unwind(vm, s.handler, UNWIND_HANDLE, s.exception);
        return true;
    }
    if (kind == C_MessageNotUnderstood) {
        /* They make place for what the message answers after all, if it is resumed. */
        om_store(vm, s.exception, EXCEPTION_MESSAGE, vm->stack[vm->sp - 1]);
        om_store(vm, s.exception, EXCEPTION_RECEIVER, vm->stack[vm->sp - 2]);
        vm->sp -= 2;
    }
    push(vm, s.exception);
    activate_method(vm, s.method);
    return true;
}
