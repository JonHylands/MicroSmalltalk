/* Processes and their scheduler.
 *
 * The process that runs has its activations on vm->stack and vm->frames.
 * When another one takes over, they are copied to an Array, the context,
 * which is as large as needed. So a process that waits costs little, and there
 * is no stack size to choose.
 *
 * Switching happens only between bytecodes, after a send or a backward jump,
 * when vm->attention is set. Primitives that block just change the state of
 * their process and set it.
 *
 * vm->processes holds all processes that have started and not ended. Whoever
 * becomes ready moves to its end, so the first of a priority has waited longest.
 * Being preempted does not move a process: it goes on before its equals.
 *
 * The prompt is a process too. What is special is that its code is started
 * from C, by vm_eval, and that it is idle while there is nothing typed. */
#include "hal.h"
#include "vm.h"

#include <stdio.h>
#include <string.h>

#define HOG_MICROSECONDS 500000 /* how long Ctrl-C waits for the prompt's turn */
#define KEEP_FAILED 8

/* ---- Waking the VM; from any thread, interrupt or signal handler --------- */

static void poke(void *ctx)
{
    ((VM *)ctx)->attention = true;
    hal_wake();
}
void vm_interrupt(VM *vm) { vm->interrupt = true; poke(vm); }
void vm_request(VM *vm) { vm->request = true; poke(vm); }
void vm_event(void *vm, uint32_t n)
{
    __atomic_fetch_or(&((VM *)vm)->events[n / 32], 1u << n % 32, __ATOMIC_RELEASE);
    poke(vm);
}
void vm_input(VM *vm) { vm->input = true; poke(vm); }

/* ---- State --------------------------------------------------------------- */

static int32_t field(const VM *vm, oop p, uint32_t i) { return oop_int(om_get(vm, p, i)); }
static void set_field(VM *vm, oop p, uint32_t i, int32_t v) { om_store(vm, p, i, int_oop(v)); }
static ProcessState state(const VM *vm, oop p) { return (ProcessState)field(vm, p, PROCESS_STATE); }
static bool suspended(const VM *vm, oop p) { return om_get(vm, p, PROCESS_SUSPENDED) == OOP_TRUE; }
static bool runnable(const VM *vm, oop p) { return state(vm, p) == P_READY && !suspended(vm, p); }
static uint64_t wake_time(const VM *vm, oop p)
{
    return (uint64_t)field(vm, p, PROCESS_WAKE_HIGH) << 30 | (uint32_t)field(vm, p, PROCESS_WAKE_LOW);
}

static int32_t ending(const VM *vm, oop p) { oop e = om_get(vm, p, PROCESS_ENDING); return e == OOP_NIL ? 0 : oop_int(e); }

/* The debugger tells by this number whether the process has moved. */
static void count_stop(VM *vm, oop p)
{
    oop stops = om_get(vm, p, PROCESS_STOPS);
    set_field(vm, p, PROCESS_STOPS, stops == OOP_NIL ? 1 : (oop_int(stops) + 1) & INT_MAX_ST);
}

const char *process_state(const VM *vm, oop p)
{
    static const char *const names[] = {"new", "ready", "sleeping", "waiting", "idle", "failed", "terminated"};
    uint32_t s = (uint32_t)state(vm, p);
    if (s == P_NEW || s == P_FAILED || s == P_DONE) return names[s];
    if (ending(vm, p) && ending(vm, p) < END_RESTART) return "terminating";
    if (om_get(vm, p, PROCESS_HOLD) != OOP_NIL) return "halted";
    if (suspended(vm, p)) return "suspended";
    if (p == vm->active && s == P_READY) return "running";
    return s < sizeof names / sizeof *names ? names[s] : "damaged";
}

#define EACH(p) uint32_t i_ = 0; i_ < vm->nprocesses && ((p) = om_get(vm, vm->processes, i_), true); i_++

static void take_out(VM *vm, oop p)
{
    uint32_t to = 0;
    oop q;
    for (EACH(q)) if (q != p) om_store(vm, vm->processes, to++, q);
    if (to < vm->nprocesses) om_store(vm, vm->processes, to, OOP_NIL);
    vm->nprocesses = to;
}

/* The caller keeps p alive. */
static void put_in(VM *vm, oop p)
{
    uint32_t room = vm->processes ? om_size(vm, vm->processes) : 0;
    if (vm->nprocesses == room) {
        oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, room ? room * 2 : 4), q;
        for (EACH(q)) om_store(vm, a, i_, q);
        vm->processes = a;
    }
    om_store(vm, vm->processes, vm->nprocesses++, p);
}

static void enter(VM *vm, oop p, ProcessState s)
{
    set_field(vm, p, PROCESS_STATE, s);
    om_store(vm, p, PROCESS_SEMAPHORE, OOP_NIL);
    take_out(vm, p);
    put_in(vm, p); /* there is room */
}

static void end(VM *vm, oop p)
{
    take_out(vm, p);
    set_field(vm, p, PROCESS_STATE, P_DONE);
    om_store(vm, p, PROCESS_SEMAPHORE, OOP_NIL);
    om_store(vm, p, PROCESS_CONTEXT, OOP_NIL);
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    if (p == vm->stepper) vm->stepper = OOP_NONE;
}

static oop new_process(VM *vm, int32_t priority)
{
    oop p = om_alloc(vm, vm->cls[C_Process], FMT_FIXED, PROCESS_SIZE);
    set_field(vm, p, PROCESS_PRIORITY, priority);
    set_field(vm, p, PROCESS_STATE, P_NEW);
    set_field(vm, p, PROCESS_WAKE_HIGH, 0);
    set_field(vm, p, PROCESS_WAKE_LOW, 0);
    return p;
}

/* Before the prompt does something; can fail for lack of memory. */
void prompt_ready(VM *vm)
{
    if (!vm->prompt) {
        oop p = new_process(vm, PROMPT_PRIORITY);
        push(vm, p);
        om_store(vm, p, PROCESS_NAME, new_string(vm, C_String, "prompt", 6));
        put_in(vm, p);
        vm->sp--;
        vm->active = vm->prompt = p;
    }
    set_field(vm, vm->prompt, PROCESS_PRIORITY, PROMPT_PRIORITY);
    enter(vm, vm->prompt, P_READY);
}

/* ---- Switching ------------------------------------------------------------ */

enum { CONTEXT_SP, CONTEXT_NFRAMES, CONTEXT_FRAMES };
enum { FRAME_METHOD, FRAME_ENV, FRAME_HOME_ID, FRAME_PLACE, FRAME_CODE, FRAME_SIZE };

static void save(VM *vm)
{
    oop p = vm->active, c = om_get(vm, p, PROCESS_CONTEXT);
    uint32_t need = CONTEXT_FRAMES + vm->nframes * FRAME_SIZE + vm->sp, have = c == OOP_NIL ? 0 : om_size(vm, c);
    if (have < need || have > need * 4 + 64) {
        om_store(vm, p, PROCESS_CONTEXT, OOP_NIL);
        c = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, need + need / 4);
        om_store(vm, p, PROCESS_CONTEXT, c);
    }
    set_field(vm, c, CONTEXT_SP, (int32_t)vm->sp);
    set_field(vm, c, CONTEXT_NFRAMES, (int32_t)vm->nframes);
    uint32_t at = CONTEXT_FRAMES;
    for (uint32_t i = 0; i < vm->nframes; i++, at += FRAME_SIZE) {
        const Frame *f = &vm->frames[i];
        om_store(vm, c, at + FRAME_METHOD, f->method);
        om_store(vm, c, at + FRAME_ENV, f->env);
        set_field(vm, c, at + FRAME_HOME_ID, (int32_t)f->home_id);
        set_field(vm, c, at + FRAME_PLACE, f->base << 16 | f->is_block << 15 | f->home);
        set_field(vm, c, at + FRAME_CODE, f->code / 4 << 16 | f->ip);
    }
    for (uint32_t i = 0; i < vm->sp; i++) om_store(vm, c, at + i, vm->stack[i]);
}

static uint32_t frame_at(uint32_t i) { return CONTEXT_FRAMES + i * FRAME_SIZE; }

static void load(VM *vm, oop p)
{
    oop c = om_get(vm, p, PROCESS_CONTEXT);
    vm->active = p;
    vm->sp = vm->nframes = 0;
    if (c == OOP_NIL || om_get(vm, c, CONTEXT_SP) == OOP_NIL) return; /* the prompt between two lines */
    vm->sp = (uint32_t)field(vm, c, CONTEXT_SP);
    vm->nframes = (uint32_t)field(vm, c, CONTEXT_NFRAMES);
    uint32_t at = CONTEXT_FRAMES;
    for (uint32_t i = 0; i < vm->nframes; i++, at += FRAME_SIZE) {
        uint32_t place = (uint32_t)field(vm, c, at + FRAME_PLACE), code = (uint32_t)field(vm, c, at + FRAME_CODE);
        vm->frames[i] = (Frame){
            .method = om_get(vm, c, at + FRAME_METHOD), .env = om_get(vm, c, at + FRAME_ENV),
            .home_id = (uint32_t)field(vm, c, at + FRAME_HOME_ID), .is_block = place >> 15 & 1, .home = place & 0x7FFF,
            .base = (uint16_t)(place >> 16), .code = (uint16_t)((code >> 16) * 4), .ip = (uint16_t)code,
        };
    }
    for (uint32_t i = 0; i < vm->sp; i++) vm->stack[i] = om_get(vm, c, at + i);
    /* The Array is kept for the next time, but must not keep garbage alive. */
    for (uint32_t i = 0; i < at + vm->sp; i++) om_store(vm, c, i, OOP_NIL);
}

static void clear_active(VM *vm)
{
    vm->active = OOP_NONE;
    vm->sp = vm->nframes = 0;
}

/* ---- Choosing -------------------------------------------------------------- */

static void wake_sleepers(VM *vm, uint64_t now)
{
    for (;;) {
        oop p, first = OOP_NONE;
        for (EACH(p))
            if (state(vm, p) == P_SLEEPING && wake_time(vm, p) <= now && (!first || wake_time(vm, p) < wake_time(vm, first))) first = p;
        if (!first) return;
        enter(vm, first, P_READY);
    }
}

static oop choose(VM *vm)
{
    oop p, best = OOP_NONE;
    for (EACH(p))
        if (runnable(vm, p) && (!best || field(vm, p, PROCESS_PRIORITY) > field(vm, best, PROCESS_PRIORITY))) best = p;
    return best;
}

/* Have attention set when a process above this priority wakes up. The others
 * are noticed in time without. False if nobody sleeps. */
static bool set_alarm(VM *vm, int32_t above, uint64_t now)
{
    uint64_t at = UINT64_MAX;
    oop p;
    for (EACH(p))
        if (state(vm, p) == P_SLEEPING && !suspended(vm, p) && field(vm, p, PROCESS_PRIORITY) > above && wake_time(vm, p) < at) at = wake_time(vm, p);
    bool any = at != UINT64_MAX;
    if (vm->interrupt_at && vm->interrupt_at + HOG_MICROSECONDS < at) at = vm->interrupt_at + HOG_MICROSECONDS;
    if (vm->debug_until && vm->debug_until < at) at = vm->debug_until;
    /* One that comes too early does no harm. */
    if (at != UINT64_MAX && (vm->alarm_at <= now || at < vm->alarm_at)) {
        vm->alarm_at = at;
        hal_alarm(at, poke, vm);
    }
    return any;
}

/* Ctrl-C is for what was typed at the prompt. But if that does not get its
 * turn, because something more important never waits, it is for that. */
static void take_interrupt(VM *vm, uint64_t now)
{
    if (!vm->idle) {
        if (vm->active == vm->prompt) {
            vm->interrupt = false;
            vm_raise(vm, ERROR_FINAL, "interrupted");
        }
        if (state(vm, vm->prompt) != P_READY) enter(vm, vm->prompt, P_READY);
    }
    if (!vm->interrupt_at) {
        vm->interrupt_at = now;
    } else if (now - vm->interrupt_at >= HOG_MICROSECONDS && vm->active && vm->active != vm->prompt && runnable(vm, vm->active)) {
        vm->interrupt = false;
        vm->interrupt_at = 0;
        vm_raise(vm, ERROR_FINAL, "interrupted");
    }
}

static void begin_ending(VM *vm);

/* Let the first that waits go on. */
static oop release_one(VM *vm, oop semaphore)
{
    oop p;
    for (EACH(p)) {
        if (state(vm, p) != P_WAITING || om_get(vm, p, PROCESS_SEMAPHORE) != semaphore) continue;
        enter(vm, p, P_READY);
        return p;
    }
    return OOP_NONE;
}

static void take_events(VM *vm)
{
    for (uint32_t word = 0; word < sizeof vm->events / 4; word++) {
        if (!__atomic_load_n(&vm->events[word], __ATOMIC_RELAXED)) continue;
        uint32_t events = __atomic_exchange_n(&vm->events[word], 0, __ATOMIC_ACQUIRE);
        for (uint32_t i = word * 32; events; i++, events >>= 1) {
            oop s = vm->event_semaphores[i];
            if ((events & 1) && s && !release_one(vm, s)) set_field(vm, s, SEMAPHORE_SIGNALS, 1);
        }
    }
}

/* Does the debugger keep a process from running? It may be the one that feeds the watchdog. */
static bool debugger_holds(VM *vm)
{
    oop p;
    if (!vm->debug_until) return false;
    for (EACH(p))
        if (om_get(vm, p, PROCESS_HOLD) != OOP_NIL) return true;
    return false;
}

/* Call this when vm->attention is set and the state of the running process
 * is all on vm->stack and vm->frames. Afterwards the right process is there,
 * even if that took waiting. False: that is the prompt, which has something to
 * read, so return to C. Can collect; and fail, on behalf of the process. */
static bool reschedule(VM *vm)
{
    if (!vm->prompt) { /* bare code, without processes */
        vm->attention = false;
        return true;
    }
    for (;;) {
        vm->attention = false; /* before looking at what it stands for */
        if (vm->request) serve_request(vm);
        if (vm->active && state(vm, vm->active) == P_DONE) clear_active(vm);
        uint64_t now = hal_microseconds();
        if (vm->debug_until && now >= vm->debug_until) debugger_gone(vm); /* without saying so */
        if (vm->interrupt) take_interrupt(vm, now);
        if (vm->input && vm->idle && !vm->until_quiet && state(vm, vm->prompt) == P_IDLE) enter(vm, vm->prompt, P_READY);
        take_events(vm);
        hal_watchdog_pause(debugger_holds(vm));
        wake_sleepers(vm, now);
        oop best = choose(vm);
        if (!best) {
            if (!set_alarm(vm, -1, now) && vm->until_quiet) {
                enter(vm, vm->prompt, P_READY);
                continue;
            }
            hal_idle(); /* not if attention was set since */
            continue;
        }
        if (best != vm->active) {
            if (vm->nframes) save(vm);
            load(vm, best);
            if (vm->interrupt && best == vm->prompt && !vm->idle) continue;
        }
        if (ending(vm, best) && ending(vm, best) != END_UNDERWAY) {
            begin_ending(vm);
            if (!vm->nframes) continue; /* that was all */
        }
        set_alarm(vm, field(vm, best, PROCESS_PRIORITY), now);
        return !(best == vm->prompt && vm->idle);
    }
}

/* As reschedule, but the bottom frame may just have returned from a primitive.
 * False: stop interpreting; the prompt's answer, if any, is in vm->answer. */
bool attend(VM *vm)
{
    vm->answer = OOP_NONE;
    if (vm->active && !vm->nframes && !(vm->idle && vm->active == vm->prompt)) {
        if (vm->active == vm->prompt) {
            if (!vm->aborted) vm->answer = vm->stack[0];
            vm->sp = 0;
            return false;
        }
        vm->answer = vm->stack[0];
        if (state(vm, vm->active) != P_DONE) process_ended(vm);
        vm->answer = OOP_NONE;
    }
    if (!reschedule(vm)) return false;
    vm->shift = (vm->active && vm->active == vm->stepper) != vm->stepping;
    return !vm->shift; /* interpret() goes on in the other gear */
}

/* ---- Endings ---------------------------------------------------------------- */

void process_ended(VM *vm)
{
    if (vm->active == vm->eval_process) {
        vm->eval_result = vm->answer;
        vm->eval_done = true;
    }
    end(vm, vm->active);
}

static void failed(VM *vm)
{
    oop p = vm->active, q, oldest = OOP_NONE;
    uint32_t n = 0;
    set_field(vm, p, PROCESS_STATE, P_FAILED);
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    if (p == vm->stepper) vm->stepper = OOP_NONE;
    om_store(vm, p, PROCESS_SEMAPHORE, OOP_NIL);
    om_store(vm, p, PROCESS_CONTEXT, OOP_NIL);
    clear_active(vm);
    for (EACH(q)) {
        if (state(vm, q) != P_FAILED) continue;
        if (!oldest) oldest = q;
        n++;
    }
    if (n > KEEP_FAILED) end(vm, oldest);
}

/* Suspend the active process for the debugger. */
static void hold(VM *vm, ProcessHold why)
{
    oop p = vm->active;
    set_field(vm, p, PROCESS_HOLD, why);
    count_stop(vm, p);
    om_store(vm, p, PROCESS_SUSPENDED, OOP_TRUE);
    if (p == vm->stepper) vm->stepper = OOP_NONE;
    vm->attention = true;
}

static void keep_error(VM *vm, void *ctx)
{
    const char *why = ctx;
    om_store(vm, vm->active, PROCESS_ERROR, new_string(vm, C_String, why, (uint32_t)strlen(why)));
}

void process_ready(VM *vm)
{
    set_field(vm, vm->active, PROCESS_STATE, P_READY);
    om_store(vm, vm->active, PROCESS_SUSPENDED, OOP_FALSE);
}

/* The active process, not the prompt, called vm_error. Afterwards it is
 * failed, or on its way there. */
void process_failed(VM *vm)
{
    char why[sizeof vm->error], line[120];
    oop p = vm->active, name = om_get(vm, p, PROCESS_NAME);
    strcpy(why, vm->error);
    vm->process_errors++;
    bool named = is_obj(name) && om_format(vm, name) == FMT_BYTES;
    snprintf(line, sizeof line, "%sError in process%s%.*s: ", vm->idle ? "\n" : "", named ? " " : "", named ? (int)(om_size(vm, name) & 63) : 0,
             named ? (const char *)om_bytes(vm, name) : "");
    vm->write(vm->write_ctx, line, strlen(line));
    vm->write(vm->write_ctx, why, strlen(why));
    vm->write(vm->write_ctx, "\n", 1);
    traceback(vm);
    if (ending(vm, p) != END_UNDERWAY || om_get(vm, p, PROCESS_ERROR) == OOP_NIL) (void)vm_inside(vm, keep_error, why); /* if there is memory */
    process_ready(vm);
    /* If it comes here again without having run, there is no memory to hold it. */
    if (debugger_there(vm) && om_get(vm, p, PROCESS_HOLD) == OOP_NIL && ending(vm, p) != END_UNDERWAY && vm->nframes) {
        hold(vm, HOLD_ERROR);
        return;
    }
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    set_field(vm, p, PROCESS_ENDING, END_UNDERWAY);
    unwind(vm, 0, UNWIND_FAIL, OOP_NIL);
}

/* ---- Unwinding -----------------------------------------------------------------
 * ensure: and ifCurtailed: are ordinary methods, whose variables say how far
 * they are: `done` is set before they evaluate their argument. To have that
 * done, unwind() drops the frames above such a method, so that it goes on as
 * if its receiver had returned, and leaves in it where to go afterwards. When it
 * is through, it calls unwind() again, by unwindTo:id:with:. */

bool unwinds(const VM *vm, oop method) { return ((uint32_t)oop_int(om_get(vm, method, METHOD_SHAPE)) & METHOD_UNWIND) != 0; }

bool selector_is(const VM *vm, oop selector, const char *text)
{
    return is_obj(selector) && om_format(vm, selector) == FMT_BYTES && om_size(vm, selector) == strlen(text) &&
           memcmp(om_bytes(vm, selector), text, strlen(text)) == 0;
}

static void set_goal(oop *temps, uint32_t home, int32_t goal)
{
    temps[UNWIND_HOME] = int_oop((int32_t)home);
    temps[UNWIND_GOAL] = int_oop(goal);
}

static void restart_frame(VM *vm, uint32_t i, oop receiver);
static bool for_frame(int32_t goal) { return goal > 0 || goal == UNWIND_RESTART || goal == UNWIND_HANDLE; }

void unwind(VM *vm, uint32_t home, int32_t goal, oop value)
{
    for (uint32_t i = vm->nframes; i-- > (for_frame(goal) ? home + 1 : 0);) {
        const Frame *f = &vm->frames[i];
        if (f->is_block || !unwinds(vm, f->method)) continue;
        oop *temps = &vm->stack[f->base + 1], before = temps[UNWIND_GOAL];
        if (temps[UNWIND_DONE] != OOP_NIL) {
            /* Leaving a cleanup block. That does not stop the end of the process it is part of. */
            if (for_frame(goal) && is_int(before) && !for_frame(oop_int(before))) goal = oop_int(before);
            continue;
        }
        set_goal(temps, home, goal);
        vm->nframes = i + 1;
        vm->sp = f->base + 1u + UNWIND_TEMPS;
        vm->stack[vm->sp++] = value;
        return;
    }
    vm->attention = true;
    if (goal > 0) {
        if (home >= vm->nframes || vm->frames[home].is_block || vm->frames[home].home_id != (uint32_t)goal)
            vm_error(vm, "cannot return: the method that created this block has already returned");
        vm->sp = vm->frames[home].base;
        vm->nframes = home;
        vm->stack[vm->sp++] = value;
        return;
    }
    if (goal == UNWIND_RESTART) {
        restart_frame(vm, home, value);
        return;
    }
    if (goal == UNWIND_HANDLE) {
        handle_here(vm, home, value);
        return;
    }
    vm->sp = vm->nframes = 0;
    if (goal == UNWIND_ABORT) vm->aborted = true;
    else if (goal == UNWIND_FAIL) failed(vm);
    else end(vm, vm->active);
}

/* Another process has asked for this. A cleanup block that is running already is
 * not cut short; the rest follows after it. */
static void unwind_from_outside(VM *vm)
{
    for (uint32_t i = 0; i < vm->nframes; i++) {
        const Frame *f = &vm->frames[i];
        oop *temps = &vm->stack[f->base + 1];
        if (f->is_block || !unwinds(vm, f->method) || temps[UNWIND_DONE] == OOP_NIL) continue;
        if (!is_int(temps[UNWIND_GOAL]) || for_frame(oop_int(temps[UNWIND_GOAL]))) set_goal(temps, 0, UNWIND_TERMINATE);
        return;
    }
    unwind(vm, 0, UNWIND_TERMINATE, OOP_NIL);
}

/* What was asked for while the active process was not running. */
static void begin_ending(VM *vm)
{
    int32_t e = ending(vm, vm->active);
    if (e >= END_RESTART) om_store(vm, vm->active, PROCESS_ENDING, OOP_NIL);
    else set_field(vm, vm->active, PROCESS_ENDING, END_UNDERWAY);
    if (e == END_TERMINATE) unwind_from_outside(vm);
    else if (e == END_FAIL) unwind(vm, 0, UNWIND_FAIL, OOP_NIL);
    else unwind(vm, (uint32_t)(e - END_RESTART), UNWIND_RESTART, OOP_NIL);
}

/* Is there something to unwind in this process, which does not run? */
static bool must_unwind(VM *vm, oop p, bool *cleaning)
{
    oop c = om_get(vm, p, PROCESS_CONTEXT);
    uint32_t n = c == OOP_NIL || om_get(vm, c, CONTEXT_SP) == OOP_NIL ? 0 : (uint32_t)field(vm, c, CONTEXT_NFRAMES);
    bool any = false;
    *cleaning = false;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t place = (uint32_t)field(vm, c, frame_at(i) + FRAME_PLACE);
        if (place >> 15 & 1 || !unwinds(vm, om_get(vm, c, frame_at(i) + FRAME_METHOD))) continue;
        any = true;
        *cleaning |= om_get(vm, c, frame_at(n) + (place >> 16) + 1 + UNWIND_DONE) != OOP_NIL;
    }
    return any;
}

/* If the process has got a signal it waited for, but has done nothing since,
 * the signal is for somebody else. Its last send is `wait` then, and what
 * that answered, the Semaphore, is still on the stack. */
static void give_back_signal(VM *vm, oop p)
{
    oop c = om_get(vm, p, PROCESS_CONTEXT);
    uint32_t n = c == OOP_NIL ? 0 : (uint32_t)field(vm, c, CONTEXT_NFRAMES), sp = n ? (uint32_t)field(vm, c, CONTEXT_SP) : 0;
    if (!sp || state(vm, p) != P_READY) return;
    oop m = om_get(vm, c, frame_at(n - 1) + FRAME_METHOD), top = om_get(vm, c, frame_at(n) + sp - 1);
    uint32_t code = (uint32_t)field(vm, c, frame_at(n - 1) + FRAME_CODE), ip = code & 0xFFFF;
    const uint8_t *last = om_bytes(vm, m) + (code >> 16) * 4 + ip - 3;
    if (ip < 3 || !is_obj(top) || !inherits_from(vm, class_of(vm, top), vm->cls[C_Semaphore])) return;
    if (last[0] == OP_SEND && last[2] == 0 && last[1] < method_info(vm, m).nlits && selector_is(vm, om_get(vm, m, METHOD_FIXED + last[1]), "wait"))
        semaphore_signal(vm, top);
}

/* ---- Primitives --------------------------------------------------------------
 * They change the active process last, because then they cannot fail. */

/* ---- For the debugger ---------------------------------------------------------- */

bool debugger_there(const VM *vm) { return hal_microseconds() < vm->debug_until; }

bool process_halt(VM *vm)
{
    if (vm->active == vm->prompt || !debugger_there(vm)) return false;
    hold(vm, HOLD_HALT);
    return true;
}

/* It said goodbye. What stood still because of an error cleans up and fails;
 * the others go on. */
void debugger_gone(VM *vm)
{
    vm->debug_until = 0;
    for (bool found = true; found;) {
        oop p;
        found = false;
        for (EACH(p)) {
            if (om_get(vm, p, PROCESS_HOLD) == OOP_NIL) continue;
            if (om_get(vm, p, PROCESS_HOLD) == int_oop(HOLD_ERROR)) set_field(vm, p, PROCESS_ENDING, END_FAIL);
            om_store(vm, p, PROCESS_HOLD, OOP_NIL);
            om_store(vm, p, PROCESS_SUSPENDED, OOP_FALSE);
            found = true;
            break;
        }
    }
    vm->attention = true;
}

static oop context(const VM *vm, oop p)
{
    oop c = om_get(vm, p, PROCESS_CONTEXT);
    return c == OOP_NIL || om_get(vm, c, CONTEXT_SP) == OOP_NIL ? OOP_NONE : c;
}

uint32_t process_frames(const VM *vm, oop p)
{
    if (p == vm->active) return vm->nframes;
    oop c = context(vm, p);
    return c ? (uint32_t)field(vm, c, CONTEXT_NFRAMES) : 0;
}

FrameView process_frame(const VM *vm, oop p, uint32_t i)
{
    FrameView v;
    if (p == vm->active) {
        const Frame *f = &vm->frames[i];
        v = (FrameView){f->method, f->env, f->ip, f->base, f->is_block};
    } else {
        oop c = context(vm, p);
        uint32_t at = frame_at(i), place = (uint32_t)field(vm, c, at + FRAME_PLACE);
        v = (FrameView){om_get(vm, c, at + FRAME_METHOD), om_get(vm, c, at + FRAME_ENV), (uint32_t)field(vm, c, at + FRAME_CODE) & 0xFFFF, place >> 16, place >> 15 & 1};
    }
    /* Within a send, or where something went wrong, ip is after the instruction. */
    if (v.ip && (i + 1 < process_frames(vm, p) || om_get(vm, p, PROCESS_HOLD) == int_oop(HOLD_ERROR))) v.ip--;
    return v;
}

oop process_slot(const VM *vm, oop p, uint32_t slot)
{
    return p == vm->active ? vm->stack[slot] : om_get(vm, context(vm, p), frame_at(process_frames(vm, p)) + slot);
}
void process_set_slot(VM *vm, oop p, uint32_t slot, oop value)
{
    if (p == vm->active) vm->stack[slot] = value;
    else om_store(vm, context(vm, p), frame_at(process_frames(vm, p)) + slot, value);
}

/* Find out where the statements of a method start. */
static void find_starts(VM *vm, void *ctx)
{
    oop method = *(oop *)ctx, source = method_source(vm, method);
    Trace t;
    if (source == OOP_NIL) vm_error(vm, "no source");
    push(vm, source);
    compile_trace(vm, method, source, &t);
    for (uint32_t i = 0; i < t.nstatements; i++) vm->step_starts[t.statements[i].from / 8] |= (uint8_t)(1u << t.statements[i].from % 8);
}
static bool set_starts(VM *vm, oop method)
{
    memset(vm->step_starts, 0, sizeof vm->step_starts);
    return vm_inside(vm, find_starts, &method);
}

bool step_here(VM *vm)
{
    uint32_t top = vm->nframes - 1;
    if (vm->step_fresh) {
        vm->step_fresh = false;
        return false;
    }
    if (top > vm->step_frame) {
        if (vm->step_mode != STEP_INTO) return false;
        /* Something was called. Go to its first statement, past the preparations. */
        vm->step_frame = top;
        vm->step_mode = set_starts(vm, vm->frames[top].method) ? STEP_OVER : STEP_NOW;
    }
    if (top == vm->step_frame && vm->step_mode != STEP_NOW) {
        uint32_t ip = vm->frames[top].ip;
        if (vm->step_mode == STEP_OUT || !(vm->step_starts[ip / 8] >> ip % 8 & 1)) return false;
    }
    hold(vm, HOLD_HALT);
    return true;
}

/* All above has been unwound. If the method has been changed, use the new one.
 * A receiver comes from retry, and nil from the debugger. */
static void restart_frame(VM *vm, uint32_t i, oop receiver)
{
    Frame *f = &vm->frames[i];
    oop m = f->method, cls = om_get(vm, m, METHOD_CLASS), selector = om_get(vm, m, METHOD_SELECTOR);
    if (selector != OOP_NIL) {
        oop dict = om_get(vm, cls, CLASS_METHODS), latest = dict == OOP_NIL ? OOP_NONE : idict_get(vm, dict, selector);
        if (latest != OOP_NONE && !method_info(vm, latest).prim) m = latest;
    }
    MethodInfo info = method_info(vm, m);
    vm->nframes = i + 1;
    vm->sp = f->base + 1 + info.nargs;
    if (vm->sp + (info.ntemps - info.nargs) + info.maxstack > STACK_OOPS) vm_raise(vm, ERROR_ROOM, "stack overflow (recursion too deep)");
    while (vm->sp < f->base + 1 + info.ntemps) vm->stack[vm->sp++] = OOP_NIL;
    *f = (Frame){.method = m, .env = OOP_NIL, .home = (uint16_t)i, .code = (uint16_t)((METHOD_FIXED + info.nlits) * 4), .base = f->base};
    if (receiver != OOP_NIL) {
        vm->stack[f->base] = receiver;
        return;
    }
    vm->stepper = vm->active;
    vm->step_frame = i;
    vm->step_fresh = false;
    vm->step_mode = set_starts(vm, m) ? STEP_OVER : STEP_NOW;
}

static const char *terminate(VM *vm, oop p, bool from_debugger);

const char *process_action(VM *vm, oop p, char action, uint32_t frame)
{
    ProcessState s = state(vm, p);
    if (action == 's') return process_suspend(vm, p);
    if (action == 'r') return process_resume(vm, p);
    if (action == 't') return terminate(vm, p, true);
    if (p == vm->prompt) return "the prompt cannot be debugged; fork a process";
    if (s == P_NEW || s == P_FAILED || s == P_DONE || ending(vm, p)) return "this process does not run any more";
    if (!suspended(vm, p)) return "suspend the process first";
    if (frame >= process_frames(vm, p)) return "there is no such frame";
    if (vm->stepper) return "another process is being stepped";
    FrameView v = process_frame(vm, p, frame);
    if (action == 'b') {
        if (v.is_block) return "a block cannot be restarted, only the method it is in";
        set_field(vm, p, PROCESS_ENDING, END_RESTART + (int32_t)frame);
        om_store(vm, p, PROCESS_ERROR, OOP_NIL);
        enter(vm, p, P_READY); /* if it was waiting for something, not any more */
    } else {
        if (om_get(vm, p, PROCESS_HOLD) == int_oop(HOLD_ERROR)) return "it cannot go on after an error; restart one of its methods, or terminate it";
        if (action != 'i' && action != 'v' && action != 'o') return "unknown action";
        if (action == 'i') frame = process_frames(vm, p) - 1;
        set_starts(vm, process_frame(vm, p, frame).method); /* without source, it will stop after the return */
        vm->step_mode = action == 'i' ? STEP_INTO : action == 'v' ? STEP_OVER : STEP_OUT;
        vm->step_frame = frame;
        vm->step_fresh = true;
        vm->stepper = p;
    }
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    om_store(vm, p, PROCESS_SUSPENDED, OOP_FALSE);
    vm->attention = true;
    return NULL;
}

oop process_for_code(VM *vm, oop method, oop receiver, oop env)
{
    MethodInfo info = method_info(vm, method);
    oop p = new_process(vm, PROMPT_PRIORITY);
    push(vm, p);
    oop c = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, CONTEXT_FRAMES + FRAME_SIZE + 1 + info.ntemps);
    vm->sp--;
    uint32_t at = CONTEXT_FRAMES;
    set_field(vm, c, CONTEXT_SP, (int32_t)(1 + info.ntemps));
    set_field(vm, c, CONTEXT_NFRAMES, 1);
    om_store(vm, c, at + FRAME_METHOD, method);
    om_store(vm, c, at + FRAME_ENV, env);
    set_field(vm, c, at + FRAME_HOME_ID, 0);
    set_field(vm, c, at + FRAME_PLACE, 0);
    set_field(vm, c, at + FRAME_CODE, (int32_t)((METHOD_FIXED + info.nlits) << 16));
    om_store(vm, c, at + FRAME_SIZE, receiver);
    om_store(vm, p, PROCESS_CONTEXT, c);
    return p;
}

/* The block's frame, as if it had just been called. */
oop process_for_block(VM *vm, const oop *block)
{
    int32_t priority = vm->active == vm->prompt ? USER_PRIORITY : field(vm, vm->active, PROCESS_PRIORITY);
    uint32_t ntemps = (uint32_t)field(vm, *block, BLOCK_SHAPE) >> 8 & 0xFF;
    oop p = new_process(vm, priority);
    push(vm, p);
    oop c = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, CONTEXT_FRAMES + FRAME_SIZE + 1 + ntemps);
    vm->sp--;
    oop b = *block, m = om_get(vm, b, BLOCK_METHOD);
    uint32_t code = (METHOD_FIXED + method_info(vm, m).nlits) * 4, at = CONTEXT_FRAMES;
    set_field(vm, c, CONTEXT_SP, (int32_t)(1 + ntemps));
    set_field(vm, c, CONTEXT_NFRAMES, 1);
    om_store(vm, c, at + FRAME_METHOD, m);
    om_store(vm, c, at + FRAME_ENV, om_get(vm, b, BLOCK_ENV));
    om_store(vm, c, at + FRAME_HOME_ID, om_get(vm, b, BLOCK_HOME_ID));
    set_field(vm, c, at + FRAME_PLACE, 1 << 15 | field(vm, b, BLOCK_HOME_INDEX));
    set_field(vm, c, at + FRAME_CODE, (int32_t)(code / 4 << 16) | field(vm, b, BLOCK_START));
    om_store(vm, c, at + FRAME_SIZE, om_get(vm, b, BLOCK_RECEIVER));
    om_store(vm, p, PROCESS_CONTEXT, c);
    return p;
}

const char *process_resume(VM *vm, oop p)
{
    if (state(vm, p) == P_FAILED) return "it stopped because of an error";
    if (om_get(vm, p, PROCESS_HOLD) == int_oop(HOLD_ERROR)) return "it stopped because of an error; restart one of its methods in the debugger, or terminate it";
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    if (state(vm, p) == P_DONE) return "it has ended";
    if (suspended(vm, p)) count_stop(vm, p);
    if (state(vm, p) == P_NEW) put_in(vm, p);
    if (state(vm, p) == P_NEW || state(vm, p) == P_READY) {
        if (state(vm, p) == P_NEW || suspended(vm, p)) enter(vm, p, P_READY);
    }
    om_store(vm, p, PROCESS_SUSPENDED, OOP_FALSE);
    vm->attention = true;
    return NULL;
}

/* A process that waits goes on waiting, but when that is over, it stays put. */
const char *process_suspend(VM *vm, oop p)
{
    if (p == vm->prompt) return "the prompt cannot be suspended";
    if (state(vm, p) == P_NEW || state(vm, p) == P_FAILED || state(vm, p) == P_DONE) return "it is not running";
    if (ending(vm, p)) return NULL; /* it had better clean up */
    om_store(vm, p, PROCESS_SUSPENDED, OOP_TRUE);
    vm->attention = true;
    return NULL;
}

/* What there is to clean up is done at once, unless that has to wait: it gets
 * our turn. A second terminate does not wait for it. */
static const char *terminate(VM *vm, oop p, bool from_debugger)
{
    if (p == vm->prompt) return "the prompt cannot be terminated";
    vm->attention = true;
    if (p == vm->active && !from_debugger) {
        vm->prim_done = true;
        set_field(vm, p, PROCESS_ENDING, END_UNDERWAY);
        om_store(vm, p, PROCESS_SUSPENDED, OOP_FALSE);
        unwind(vm, 0, UNWIND_TERMINATE, OOP_NIL);
        return NULL;
    }
    bool cleaning = false, runs = state(vm, p) == P_READY || state(vm, p) == P_SLEEPING || state(vm, p) == P_WAITING;
    /* The debugger can find it on vm->stack; then it is easiest to let it try. */
    bool live = p == vm->active, more = runs && (live || must_unwind(vm, p, &cleaning));
    if (runs && !live && !(more && cleaning)) give_back_signal(vm, p);
    if (!more || (ending(vm, p) && ending(vm, p) < END_RESTART)) {
        end(vm, p);
        return NULL;
    }
    set_field(vm, p, PROCESS_ENDING, END_TERMINATE);
    om_store(vm, p, PROCESS_SUSPENDED, OOP_FALSE);
    om_store(vm, p, PROCESS_HOLD, OOP_NIL);
    oop priority = from_debugger ? int_oop(PROMPT_PRIORITY) : om_get(vm, vm->active, PROCESS_PRIORITY);
    if (field(vm, p, PROCESS_PRIORITY) < oop_int(priority)) om_store(vm, p, PROCESS_PRIORITY, priority);
    if (live || !cleaning) enter(vm, p, P_READY); /* else it may have to finish waiting */
    if (!from_debugger) enter(vm, vm->active, P_READY);
    return NULL;
}
const char *process_terminate(VM *vm, oop p) { return terminate(vm, p, false); }

const char *process_set_priority(VM *vm, oop p, oop priority)
{
    if (!is_int(priority) || oop_int(priority) < 1 || oop_int(priority) > MAX_PRIORITY) return "priority must be from 1 to 100";
    if (priority == om_get(vm, p, PROCESS_PRIORITY)) return NULL;
    om_store(vm, p, PROCESS_PRIORITY, priority);
    if (state(vm, p) == P_READY) enter(vm, p, P_READY);
    vm->attention = true;
    return NULL;
}

void process_yield(VM *vm)
{
    enter(vm, vm->active, P_READY);
    vm->attention = true;
}

void process_sleep(VM *vm, uint32_t milliseconds) { process_sleep_until(vm, hal_microseconds() + (uint64_t)milliseconds * 1000); }
void process_sleep_until(VM *vm, uint64_t at) /* in hal_microseconds */
{
    enter(vm, vm->active, P_SLEEPING);
    set_field(vm, vm->active, PROCESS_WAKE_HIGH, (int32_t)(at >> 30 & 0x3FFFFFFF));
    set_field(vm, vm->active, PROCESS_WAKE_LOW, (int32_t)(at & 0x3FFFFFFF));
    vm->attention = true;
}

static int32_t signals(const VM *vm, oop semaphore)
{
    oop n = om_get(vm, semaphore, SEMAPHORE_SIGNALS); /* nil in a new one */
    return is_int(n) && oop_int(n) > 0 ? oop_int(n) : 0;
}

void semaphore_wait(VM *vm, oop semaphore)
{
    int32_t n = signals(vm, semaphore);
    if (n) {
        set_field(vm, semaphore, SEMAPHORE_SIGNALS, n - 1);
        return;
    }
    enter(vm, vm->active, P_WAITING);
    om_store(vm, vm->active, PROCESS_SEMAPHORE, semaphore);
    vm->attention = true;
}

void semaphore_signal(VM *vm, oop semaphore)
{
    oop p = release_one(vm, semaphore);
    if (p) {
        /* An equal has to wait for its turn anyway. */
        if (field(vm, p, PROCESS_PRIORITY) > field(vm, vm->active, PROCESS_PRIORITY)) vm->attention = true;
        return;
    }
    int32_t n = signals(vm, semaphore);
    if (n < INT_MAX_ST) set_field(vm, semaphore, SEMAPHORE_SIGNALS, n + 1);
}

oop process_list(VM *vm)
{
    oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, vm->nprocesses), p;
    for (EACH(p)) om_store(vm, a, i_, p);
    return a;
}

void processes_delete(VM *vm)
{
    if (vm->alarm_at) hal_alarm(0, NULL, NULL); /* it would ring at freed memory */
}
