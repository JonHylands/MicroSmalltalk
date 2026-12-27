/* What a port uses: starting the VM, and the REPL. */
#include "vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

VM *vm_new(const VMConfig *cfg)
{
    VM *vm = calloc(1, sizeof *vm);
    if (!vm) return NULL;
    vm->write = cfg->write;
    vm->write_ctx = cfg->write_ctx;
    vm->gc_stress = cfg->gc_stress;
    if (!om_init(vm, cfg->heap_bytes, cfg->ot_entries)) {
        vm_delete(vm);
        return NULL;
    }
    return vm;
}

void vm_delete(VM *vm)
{
    if (!vm) return;
    om_free(vm);
    free(vm);
}

bool vm_eval(VM *vm, const char *src, size_t n, oop *result)
{
    vm->sp = vm->nframes = 0;
    vm->interrupt = vm->incomplete = vm->in_string = false;
    if (setjmp(vm->trap)) return false;
    *result = vm_run(vm, compile_doit(vm, src, n), OOP_NIL);
    return true;
}

bool vm_try(VM *vm, void (*fn)(VM *vm, void *ctx), void *ctx)
{
    vm->sp = vm->nframes = 0;
    vm->interrupt = false;
    if (setjmp(vm->trap)) return false;
    fn(vm, ctx);
    return true;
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
static void traceback(VM *vm)
{
    char line[200], cls[64];
    uint32_t shown = 0;
    for (uint32_t i = vm->nframes; i-- > 0;) {
        oop m = vm->frames[i].method, sel = om_get(vm, m, METHOD_SELECTOR);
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
    if (vm_eval(vm, text, n, &result)) {
        print_oop(vm, result, vm->write, vm->write_ctx);
        say(vm, "\n");
        return REPL_OK;
    }
    if (vm->incomplete && !last) return REPL_MORE;
    report(vm);
    return REPL_ERROR;
}

/* ---- Starting an application -------------------------------------------- */

typedef struct { oop receiver; const char *selector; } Startup;
static void send_startup(VM *vm, void *ctx)
{
    Startup *s = ctx;
    vm_perform(vm, s->receiver, intern_z(vm, s->selector));
}

bool vm_start(VM *vm)
{
    oop list = vm->boot_list;
    for (uint32_t i = 0; list != OOP_NONE && list != OOP_NIL && i < om_size(vm, list); i++)
        if (!vm_try(vm, send_startup, &(Startup){om_get(vm, list, i), "initialize"})) {
            report(vm);
            return false;
        }
    oop main_class;
    if (!vm_eval(vm, "Main", 4, &main_class)) return true; /* there is none */
    if (vm_try(vm, send_startup, &(Startup){main_class, "start"})) return true;
    report(vm);
    return false;
}
