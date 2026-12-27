/* What a port uses: starting the VM, and the REPL. */
#include "hal.h"
#include "vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *default_alloc(size_t bytes, bool fast)
{
    (void)fast;
    return calloc(1, bytes);
}

VM *vm_new(const VMConfig *cfg)
{
    void *(*alloc)(size_t, bool) = cfg->alloc ? cfg->alloc : default_alloc;
    VM *vm = alloc(sizeof *vm, true);
    if (!vm) return NULL;
    vm->alloc = alloc;
    vm->dealloc = cfg->alloc ? cfg->dealloc : free;
    vm->write = cfg->write;
    vm->write_ctx = cfg->write_ctx;
    vm->gc_stress = cfg->gc_stress;
    vm->serve = cfg->serve;
    vm->serve_ctx = cfg->serve_ctx;
    vm->keep_source = true;
    prim_init(vm);
    if (!om_init(vm, (uint32_t)cfg->heap_bytes, (uint32_t)cfg->young_bytes, (uint32_t)cfg->ot_entries)) {
        vm_delete(vm);
        return NULL;
    }
    return vm;
}

void vm_delete(VM *vm)
{
    if (!vm) return;
    void (*dealloc)(void *) = vm->dealloc;
    processes_delete(vm);
    om_free(vm);
    dealloc(vm);
}

/* Forget what the prompt was doing. The other processes are not affected. */
static void fresh_start(VM *vm)
{
    vm->sp = vm->nframes = 0;
    vm->interrupt = false;
    vm->interrupt_at = 0;
}

static void say(VM *vm, const char *s);
static void report(VM *vm);
typedef enum { TELL_NOTHING, TELL_ERRORS, TELL_UNLESS_UNFINISHED } Tell;

/* first: what went wrong first, since cleaning up may go wrong too. */
static bool evaluate(VM *vm, const char *src, size_t n, oop *result, Tell tell, char *first)
{
    jmp_buf here;
    vm->trap = &here;
    if (setjmp(here)) { /* this can happen many times */
        if (error_handled(vm)) {
            /* the handler comes next */
        } else if (vm->active == vm->prompt) {
            if (tell == TELL_ERRORS || (tell == TELL_UNLESS_UNFINISHED && !vm->incomplete)) report(vm);
            if (!first[0]) strcpy(first, vm->error);
            if (!vm->prompt) return false;
            prompt_ready(vm);
            unwind(vm, 0, UNWIND_ABORT, OOP_NIL);
            if (vm->aborted) return false;
        } else {
            process_failed(vm);
        }
        *result = vm_continue(vm);
        return !vm->aborted;
    }
    prompt_ready(vm);
    *result = vm_run(vm, compile_doit(vm, src, n), OOP_NIL);
    return !vm->aborted;
}

static bool eval(VM *vm, const char *src, size_t n, oop *result, Tell tell)
{
    char first[sizeof vm->error] = "";
    fresh_start(vm);
    vm->incomplete = vm->in_string = vm->aborted = false;
    if (evaluate(vm, src, n, result, tell, first)) return true;
    strcpy(vm->error, first);
    return false;
}

bool vm_eval(VM *vm, const char *src, size_t n, oop *result) { return eval(vm, src, n, result, TELL_NOTHING); }

static void make_prompt(VM *vm, void *ctx) { (void)ctx; prompt_ready(vm); }

void vm_idle(VM *vm, bool until_quiet)
{
    /* The next line may go on in the middle of the last one. */
    bool incomplete = vm->incomplete, in_string = vm->in_string;
    if (!vm_try(vm, make_prompt, NULL)) {
        if (vm->request) serve_request(vm);
        else if (!vm->input && !until_quiet) hal_idle();
    } else {
        om_store(vm, vm->prompt, PROCESS_STATE, int_oop(P_IDLE));
        vm->idle = true;
        vm->until_quiet = until_quiet;
        jmp_buf here;
        vm->trap = &here;
        if (setjmp(here) && !error_handled(vm)) process_failed(vm); /* the prompt does nothing that can */
        vm_continue(vm);
        vm->idle = vm->until_quiet = false;
        fresh_start(vm);
    }
    vm->input = false;
    vm->incomplete = incomplete;
    vm->in_string = in_string;
}

bool vm_try(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx)
{
    fresh_start(vm);
    jmp_buf here;
    vm->trap = &here;
    if (setjmp(here)) return false;
    fn(vm, ctx);
    return true;
}

static bool try_here(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx)
{
    jmp_buf here;
    vm->trap = &here;
    if (setjmp(here)) return false;
    fn(vm, ctx);
    return true;
}

bool vm_inside(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx)
{
    jmp_buf *trap = vm->trap;
    uint32_t sp = vm->sp, nframes = vm->nframes;
    bool incomplete = vm->incomplete, in_string = vm->in_string;
    bool ok = try_here(vm, fn, ctx);
    vm->trap = trap;
    vm->sp = sp;
    vm->nframes = nframes;
    vm->incomplete = incomplete;
    vm->in_string = in_string;
    return ok;
}

typedef struct { const char *cls, *src; } Definition;
static void define(VM *vm, void *ctx)
{
    Definition *d = ctx;
    compile_method(vm, find_class(vm, d->cls), d->src, strlen(d->src));
}
bool vm_define(VM *vm, const char *cls, const char *src) { return vm_try(vm, define, &(Definition){cls, src}); }

bool vm_load(VM *vm, const void *image, size_t size) { return image_load(vm, image, size); }

static void copy_classes(VM *vm, void *ctx)
{
    (void)ctx;
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (!is_class(vm, o)) continue;
        om_unshare(vm, o);
        oop dict = om_get(vm, o, CLASS_METHODS);
        if (dict != OOP_NIL) om_unshare(vm, dict);
    }
}
bool vm_copy_classes(VM *vm) { return vm_try(vm, copy_classes, NULL); }

/* ---- REPL -------------------------------------------------------------- */

static void say(VM *vm, const char *s) { vm->write(vm->write_ctx, s, strlen(s)); }

/* The methods that were running when vm_error was called. */
void traceback(VM *vm)
{
    char line[200], cls[64];
    uint32_t shown = 0;
    bool signal = true; /* the methods that found no handler are of no interest */
    for (uint32_t i = vm->nframes; i-- > 0;) {
        oop m = vm->frames[i].method, sel = om_get(vm, m, METHOD_SELECTOR);
        oop in = om_get(vm, m, METHOD_CLASS);
        signal = signal && (in == vm->cls[C_Exception] || in == class_of(vm, vm->cls[C_Exception]));
        if (signal) continue;
        if (sel == OOP_NIL) continue; /* the line typed at the prompt */
        if (++shown > 8) { say(vm, "  ...\n"); return; }
        class_name(vm, om_get(vm, m, METHOD_CLASS), cls, sizeof cls);
        snprintf(line, sizeof line, "  in %s%s>>#%.*s\n", vm->frames[i].is_block ? "[] in " : "", cls, (int)om_size(vm, sel),
                 (const char *)om_bytes(vm, sel));
        say(vm, line);
    }
}

static void report(VM *vm)
{
    say(vm, "Error: ");
    say(vm, vm->error);
    say(vm, "\n");
    traceback(vm);
}

ReplStatus vm_repl(VM *vm, const char *text, size_t n, bool last)
{
    size_t i = 0;
    while (i < n && text[i] && strchr(" \t\r\n", text[i])) i++;
    if (i == n) return REPL_OK;
    oop result;
    if (eval(vm, text, n, &result, last ? TELL_ERRORS : TELL_UNLESS_UNFINISHED)) {
        print_oop(vm, result, vm->write, vm->write_ctx);
        say(vm, "\n");
        return REPL_OK;
    }
    return vm->incomplete && !last ? REPL_MORE : REPL_ERROR;
}

const char *prompt_string(const Prompt *p) { return p->len ? "... " : "st> "; }

void prompt_cancel(Prompt *p)
{
    free(p->text);
    *p = (Prompt){0};
}

ReplStatus prompt_line(VM *vm, Prompt *p, const char *line, size_t n)
{
    char *text = realloc(p->text, p->len + n + 1);
    if (!text) {
        prompt_cancel(p);
        say(vm, "Error: too much text\n");
        return REPL_ERROR;
    }
    p->text = text;
    memcpy(text + p->len, line, n);
    p->len += n;
    bool blank = true;
    for (size_t i = 0; i < n; i++) blank = blank && line[i] && strchr(" \t\r\n", line[i]);
    /* in_string is left over from trying the lines before this one. */
    ReplStatus status = vm_repl(vm, p->text, p->len, blank && !vm->in_string);
    if (status != REPL_MORE) prompt_cancel(p);
    return status;
}

ReplStatus prompt_end(VM *vm, Prompt *p)
{
    ReplStatus status = p->len ? vm_repl(vm, p->text, p->len, true) : REPL_OK;
    prompt_cancel(p);
    return status;
}

/* ---- Starting an application -------------------------------------------- */

static bool start_with(VM *vm, const char *text)
{
    oop ignored;
    return eval(vm, text, strlen(text), &ignored, TELL_ERRORS);
}

bool vm_start(VM *vm)
{
    oop list = vm->boot_list, ignored;
    char text[80];
    for (uint32_t i = 0; list != OOP_NONE && list != OOP_NIL && i < om_size(vm, list); i++) {
        class_name(vm, om_get(vm, list, i), text, 64);
        strcat(text, " initialize");
        if (start_with(vm, text)) continue;
        return false;
    }
    if (!vm_eval(vm, "Main", 4, &ignored)) return true; /* there is none */
    return start_with(vm, "[Main start] newProcess name: 'Main'; resume");
}
