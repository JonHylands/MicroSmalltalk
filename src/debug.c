/* The debugger's agent: answers questions about processes and objects, for a
 * debugger on the PC. See link.h for the requests, and process.c for how
 * processes stop and go. None of this runs Smalltalk code itself. */
#include "hal.h"
#include "link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAMES_TOLD 60
#define MAX_PARTS_TOLD 100

static void add_number(Request *r, int32_t n)
{
    char text[16];
    snprintf(text, sizeof text, "%ld", (long)n);
    add_string(r, text);
}

/* ---- Handles: object table numbers, of objects that vm->handles keeps alive. */

static bool known(const VM *vm, oop o)
{
    for (uint32_t i = 0; i < vm->nhandles; i++) if (om_get(vm, vm->handles, i) == o) return true;
    return false;
}

static void remember(VM *vm, oop o)
{
    if (!is_obj(o) || known(vm, o)) return;
    uint32_t room = vm->handles ? om_size(vm, vm->handles) : 0;
    if (vm->nhandles == room) {
        push(vm, o);
        oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, room ? room * 2 : 16);
        for (uint32_t i = 0; i < room; i++) om_store(vm, a, i, om_get(vm, vm->handles, i));
        vm->handles = a;
        vm->sp--;
    }
    om_store(vm, vm->handles, vm->nhandles++, o);
}

static void add_handle(Request *r, oop o)
{
    if (is_obj(o)) add_number(r, (int32_t)(o >> 2));
    else add_string(r, "");
}

static oop read_object(VM *vm, Request *r)
{
    oop o = (oop)strtoul(next_string(vm, r), NULL, 10) << 2;
    if (!o || !known(vm, o)) vm_error(vm, "this object is not known any more");
    return o;
}
static oop read_process(VM *vm, Request *r)
{
    oop p = read_object(vm, r);
    if (class_of(vm, p) != vm->cls[C_Process]) vm_error(vm, "this is not a process");
    return p;
}
static uint32_t read_number(VM *vm, Request *r) { return (uint32_t)strtoul(next_string(vm, r), NULL, 10); }

static void add_value(VM *vm, Request *r, oop o, uint32_t size)
{
    char text[600];
    print_brief(vm, o, text, size);
    add_handle(r, o);
    add_string(r, text);
}

/* ---- Where a frame is, and what it can see ------------------------------- */

typedef struct { uint32_t var, out; bool in_env; } Visible; /* number in the Trace; how to get there */

static bool contains(const Trace *t, uint32_t scope, uint32_t ip) { return t->scopes[scope].from <= ip && ip < t->scopes[scope].to; }
static bool same_name(const char *src, const Trace *t, uint32_t a, uint32_t b)
{
    return t->vars[a].len == t->vars[b].len && memcmp(src + t->vars[a].src, src + t->vars[b].src, t->vars[a].len) == 0;
}

/* Variables of methods around a block that the block does not use are not
 * there, because it has no way to reach them. */
static uint32_t visible(const Trace *t, const char *src, uint32_t ip, Visible *out)
{
    uint32_t n = 0, level = 0;
    for (uint32_t i = 0; i < t->nscopes; i++) if (contains(t, i, ip) && t->scopes[i].level > level) level = t->scopes[i].level;
    for (uint32_t i = 0; i < t->nvars; i++) {
        uint32_t scope = t->vars[i].scope;
        if (!contains(t, scope, ip)) continue;
        Visible v = {.var = i};
        if (t->vars[i].env_index && ip >= t->scopes[scope].env_from) {
            v.in_env = true;
            for (uint32_t k = scope + 1; k < t->nscopes; k++) v.out += contains(t, k, ip) && t->scopes[k].env && ip >= t->scopes[k].env_from;
        } else if (t->scopes[scope].level != level) {
            continue;
        }
        uint32_t at = n;
        for (uint32_t k = 0; k < n; k++) if (same_name(src, t, out[k].var, i)) at = k; /* it hides that one */
        out[at] = v;
        if (at == n) n++;
    }
    return n;
}

static oop find_env(const VM *vm, const FrameView *f, uint32_t out)
{
    oop env = f->env;
    while (out-- && env != OOP_NIL) env = om_get(vm, env, 0);
    return env;
}
static oop value_of(const VM *vm, oop p, const FrameView *f, const Trace *t, const Visible *v)
{
    if (!v->in_env) return process_slot(vm, p, f->base + 1 + t->vars[v->var].slot);
    oop env = find_env(vm, f, v->out);
    return env == OOP_NIL ? OOP_NIL : om_get(vm, env, t->vars[v->var].env_index);
}

typedef struct { oop method, source; Trace *trace; } Tracing;
static void do_trace(VM *vm, void *ctx) { Tracing *t = ctx; compile_trace(vm, t->method, t->source, t->trace); }

/* The source goes on the stack, or nil. False: the source is no help. */
static bool trace(VM *vm, oop method, Trace *t)
{
    oop source = method_source(vm, method);
    push(vm, source);
    return source != OOP_NIL && vm_inside(vm, do_trace, &(Tracing){method, source, t});
}

/* ---- Requests -------------------------------------------------------------- */

static void processes(VM *vm, Request *r)
{
    uint32_t seconds = read_number(vm, r);
    if (seconds) vm->debug_until = hal_microseconds() + (uint64_t)(seconds > 3600 ? 3600 : seconds) * 1000000;
    else debugger_gone(vm);
    for (uint32_t i = 0; i < vm->nprocesses; i++) remember(vm, om_get(vm, vm->processes, i));
    for (uint32_t i = 0; i < vm->nprocesses; i++) {
        oop p = om_get(vm, vm->processes, i), name = om_get(vm, p, PROCESS_NAME), stops = om_get(vm, p, PROCESS_STOPS), error = om_get(vm, p, PROCESS_ERROR);
        char text[200];
        add_handle(r, p);
        if (is_obj(name) && om_format(vm, name) == FMT_BYTES) add_oop(r, vm, name);
        else add_string(r, "");
        add_number(r, oop_int(om_get(vm, p, PROCESS_PRIORITY)));
        add_string(r, process_state(vm, p));
        add_number(r, stops == OOP_NIL ? 0 : oop_int(stops));
        if (error != OOP_NIL && om_format(vm, error) == FMT_BYTES) snprintf(text, sizeof text, "%.*s", (int)om_size(vm, error), (const char *)om_bytes(vm, error));
        else text[0] = 0;
        add_string(r, text);
    }
}

static void stack(VM *vm, Request *r)
{
    oop p = read_process(vm, r);
    uint32_t n = process_frames(vm, p);
    add_number(r, (int32_t)n);
    for (uint32_t i = n; i-- > 0 && n - i <= MAX_FRAMES_TOLD;) {
        FrameView f = process_frame(vm, p, i);
        oop cls = om_get(vm, f.method, METHOD_CLASS), selector = om_get(vm, f.method, METHOD_SELECTOR);
        char name[64] = "";
        if (selector != OOP_NIL) class_name(vm, cls, name, sizeof name);
        add_number(r, (int32_t)i);
        add_string(r, f.is_block ? "b" : "m");
        add_string(r, name);
        if (selector != OOP_NIL) add_oop(r, vm, selector);
        else add_string(r, "");
    }
}

static uint32_t read_frame(VM *vm, Request *r, oop p)
{
    uint32_t i = read_number(vm, r);
    if (i >= process_frames(vm, p)) vm_error(vm, "there is no such frame any more");
    return i;
}

static void frame(VM *vm, Request *r)
{
    oop p = read_process(vm, r);
    uint32_t i = read_frame(vm, r, p), sp = vm->sp;
    FrameView f = process_frame(vm, p, i);
    Trace t;
    bool traced = trace(vm, f.method, &t);
    oop source = vm->stack[sp];
    if (source != OOP_NIL) add_oop(r, vm, source);
    else add_string(r, "");
    Visible vars[TRACE_VARS];
    uint32_t n = 0;
    if (traced) {
        /* The innermost statement here, also if only its value is still to be used;
         * or, between two, the next one; or else the last. */
        bool starts = false;
        for (uint32_t k = 0; k < t.nstatements; k++) starts |= t.statements[k].from == f.ip;
        uint32_t best = t.nstatements, next = t.nstatements, last = t.nstatements;
        for (uint32_t k = 0; k < t.nstatements; k++) {
            uint32_t from = t.statements[k].from, to = t.statements[k].to;
            if (from <= f.ip && f.ip < to + !starts && (best == t.nstatements || to - from < (uint32_t)(t.statements[best].to - t.statements[best].from))) best = k;
            if (from >= f.ip && (next == t.nstatements || from < t.statements[next].from)) next = k;
            if (from < f.ip && (last == t.nstatements || from > t.statements[last].from)) last = k;
        }
        if (best == t.nstatements) best = next == t.nstatements ? last : next;
        if (best < t.nstatements) {
            add_number(r, (int32_t)t.statements[best].src_from);
            add_number(r, (int32_t)t.statements[best].src_to);
        } else {
            add_string(r, "");
            add_string(r, "");
        }
        n = visible(&t, (const char *)om_bytes(vm, source), f.ip, vars);
    } else {
        add_string(r, "");
        add_string(r, "");
    }
    remember(vm, process_slot(vm, p, f.base));
    for (uint32_t k = 0; k < n; k++) remember(vm, value_of(vm, p, &f, &t, &vars[k]));
    add_string(r, "self");
    add_value(vm, r, process_slot(vm, p, f.base), 100);
    for (uint32_t k = 0; k < n; k++) {
        add(r, om_bytes(vm, source) + t.vars[vars[k].var].src, t.vars[vars[k].var].len);
        add_string(r, "");
        add_value(vm, r, value_of(vm, p, &f, &t, &vars[k]), 100);
    }
}

static void object(VM *vm, Request *r)
{
    oop o = read_object(vm, r), cls = class_of(vm, o);
    uint32_t first = read_number(vm, r), count = read_number(vm, r);
    Format format = om_format(vm, o);
    uint32_t parts = format == FMT_FIXED || format == FMT_POINTERS ? om_size(vm, o) : 0, fields = class_fields(vm, cls);
    char text[600];
    if (count > MAX_PARTS_TOLD) count = MAX_PARTS_TOLD;
    if (first > parts) first = parts;
    if (count > parts - first) count = parts - first;
    for (uint32_t i = 0; i < count; i++) remember(vm, om_get(vm, o, first + i));
    class_name(vm, cls, text, sizeof text);
    add_string(r, text);
    print_brief(vm, o, text, sizeof text);
    add_string(r, text);
    add_number(r, (int32_t)parts);
    for (uint32_t i = first; i < first + count; i++) {
        if (i < fields) {
            for (oop c = cls; c != OOP_NIL; c = om_get(vm, c, CLASS_SUPER)) { /* which class adds this one? */
                oop names = om_get(vm, c, CLASS_INSTVARS), super = om_get(vm, c, CLASS_SUPER);
                uint32_t before = super == OOP_NIL ? 0 : class_fields(vm, super);
                if (i < before) continue;
                if (names != OOP_NIL && i - before < om_size(vm, names)) add_oop(r, vm, om_get(vm, names, i - before));
                else add_string(r, "?");
                break;
            }
        } else {
            add_number(r, (int32_t)(i - fields + 1));
        }
        add_value(vm, r, om_get(vm, o, i), 100);
    }
}

static uint32_t stops_of(const VM *vm, oop p)
{
    oop stops = om_get(vm, p, PROCESS_STOPS);
    return stops == OOP_NIL ? 0 : (uint32_t)oop_int(stops);
}

static void action(VM *vm, Request *r)
{
    oop p = read_process(vm, r);
    uint32_t stops = read_number(vm, r);
    char what = next_string(vm, r)[0];
    uint32_t i = read_number(vm, r);
    if (stops != stops_of(vm, p) || p == vm->stepper) {
        if (what != 't' && what != 's') return; /* a repetition; it has been done */
    }
    const char *why = process_action(vm, p, what, i);
    if (why) vm_error(vm, "%s", why);
}

/* Code sees the frame's variables as an environment of copies. When it is done,
 * these are put back, if the process has not moved meanwhile. */
static void evaluate(VM *vm, Request *r)
{
    int32_t id = (int32_t)read_number(vm, r);
    const char *which = next_string(vm, r);
    uint32_t i = 0, sp = vm->sp, n = 0;
    oop p = OOP_NONE, receiver = OOP_NIL, cls = OOP_NIL;
    ExtraVars extra = {0};
    char *names = NULL;
    if (*which) {
        r->in = (const uint8_t *)which;
        p = read_process(vm, r);
        i = read_frame(vm, r, p);
    } else {
        next_string(vm, r);
    }
    const char *code = next_string(vm, r);
    if (id == vm->eval_id && vm->eval_process) { /* a repetition */
        add_handle(r, vm->eval_process);
        return;
    }
    /* One that stopped at an error stays as it is, for whoever wants to look at it. */
    if (vm->eval_process && !vm->eval_done && om_get(vm, vm->eval_process, PROCESS_ERROR) == OOP_NIL && process_frames(vm, vm->eval_process))
        vm_error(vm, "the last evaluation is still going on");
    if (p) {
        FrameView f = process_frame(vm, p, i);
        Trace t;
        Visible vars[TRACE_VARS];
        receiver = process_slot(vm, p, f.base);
        cls = om_get(vm, f.method, METHOD_CLASS);
        if (trace(vm, f.method, &t)) n = visible(&t, (const char *)om_bytes(vm, vm->stack[sp]), f.ip, vars);
        oop env = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n + 1);
        push(vm, env);
        names = (char *)om_bytes(vm, vm->stack[sp]);
        for (uint32_t k = 0; k < n; k++) {
            om_store(vm, env, k + 1, value_of(vm, p, &f, &t, &vars[k]));
            extra.vars[k].s = names + t.vars[vars[k].var].src;
            extra.vars[k].n = t.vars[vars[k].var].len;
            extra.vars[k].is_arg = t.vars[vars[k].var].is_arg;
        }
        extra.n = n;
        if (n) vm->pinned = vm->stack[sp]; /* the names are in there */
    } else {
        push(vm, OOP_NIL);
        push(vm, OOP_NIL);
    }
    oop m = compile_in_frame(vm, cls, code, strlen(code), &extra);
    vm->pinned = OOP_NONE;
    push(vm, m);
    push(vm, receiver);
    oop q = process_for_code(vm, m, receiver, vm->stack[sp + 1]);
    push(vm, q);
    oop name = new_string(vm, C_String, "evaluation", 10);
    om_store(vm, q, PROCESS_NAME, name);
    remember(vm, q);
    (void)process_resume(vm, q);
    vm->eval_id = id;
    vm->eval_process = q;
    vm->eval_env = p && n ? vm->stack[sp + 1] : OOP_NONE;
    vm->eval_target = p;
    vm->eval_frame = i;
    vm->eval_stops = p ? stops_of(vm, p) : 0;
    vm->eval_result = OOP_NONE;
    vm->eval_done = false;
    add_handle(r, q);
}

static void put_back(VM *vm)
{
    oop p = vm->eval_target, env = vm->eval_env;
    vm->eval_env = vm->eval_target = OOP_NONE;
    if (!p || !env || stops_of(vm, p) != vm->eval_stops || om_get(vm, p, PROCESS_SUSPENDED) != OOP_TRUE || vm->eval_frame >= process_frames(vm, p)) return;
    push(vm, env);
    push(vm, p);
    FrameView f = process_frame(vm, p, vm->eval_frame);
    Trace t;
    Visible vars[TRACE_VARS];
    uint32_t sp = vm->sp;
    if (!trace(vm, f.method, &t)) return;
    uint32_t n = visible(&t, (const char *)om_bytes(vm, vm->stack[sp]), f.ip, vars);
    for (uint32_t k = 0; k < n && k + 1 < om_size(vm, env); k++) {
        oop v = om_get(vm, env, k + 1);
        uint32_t index = t.vars[vars[k].var].env_index;
        if (!vars[k].in_env) {
            process_set_slot(vm, p, f.base + 1 + t.vars[vars[k].var].slot, v);
        } else {
            oop e = find_env(vm, &f, vars[k].out);
            if (e != OOP_NIL) om_store(vm, e, index, v);
        }
    }
}

static void result(VM *vm, Request *r)
{
    if ((int32_t)read_number(vm, r) != vm->eval_id || !vm->eval_process) vm_error(vm, "there is no such evaluation");
    if (vm->eval_done) {
        put_back(vm);
        remember(vm, vm->eval_result);
        add_string(r, "done");
        add_value(vm, r, vm->eval_result, 600);
        return;
    }
    const char *state = process_state(vm, vm->eval_process);
    oop error = om_get(vm, vm->eval_process, PROCESS_ERROR);
    if (error != OOP_NIL && om_format(vm, error) == FMT_BYTES) {
        add_string(r, "error");
        add_oop(r, vm, error);
    } else if (strcmp(state, "terminated") == 0) {
        add_string(r, "error");
        add_string(r, "terminated");
    } else if (strcmp(state, "failed") == 0) {
        add_string(r, "error");
        add_string(r, "failed");
    } else {
        add_string(r, "running");
    }
}

bool debug_request(VM *vm, Request *r)
{
    switch (r->op) {
    case LINK_PROCESSES: processes(vm, r); return true;
    case LINK_STACK: stack(vm, r); return true;
    case LINK_FRAME: frame(vm, r); return true;
    case LINK_OBJECT: object(vm, r); return true;
    case LINK_ACTION: action(vm, r); return true;
    case LINK_EVALUATE: evaluate(vm, r); return true;
    case LINK_RESULT: result(vm, r); return true;
    case LINK_FORGET: vm->nhandles = 0; vm->handles = OOP_NONE; return true;
    default: return false;
    }
}
