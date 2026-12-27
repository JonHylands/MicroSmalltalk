/* Building the system from nothing, and the API that ports use. */
#include "vm.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Superclasses must come before their subclasses. */
static const struct { const char *name; int super; uint8_t format; const char *instvars; } classes[C_COUNT] = {
    [C_ProtoObject] = {"ProtoObject", -1, FMT_FIXED, ""},
    [C_Object] = {"Object", C_ProtoObject, FMT_FIXED, ""},
    [C_UndefinedObject] = {"UndefinedObject", C_Object, FMT_NONE, ""},
    [C_Boolean] = {"Boolean", C_Object, FMT_NONE, ""},
    [C_True] = {"True", C_Boolean, FMT_NONE, ""},
    [C_False] = {"False", C_Boolean, FMT_NONE, ""},
    [C_Magnitude] = {"Magnitude", C_Object, FMT_FIXED, ""},
    [C_Number] = {"Number", C_Magnitude, FMT_FIXED, ""},
    [C_Integer] = {"Integer", C_Number, FMT_NONE, ""},
    [C_SmallInteger] = {"SmallInteger", C_Integer, FMT_NONE, ""},
    [C_Character] = {"Character", C_Magnitude, FMT_NONE, ""},
    [C_Association] = {"Association", C_Magnitude, FMT_FIXED, "key value"},
    [C_Collection] = {"Collection", C_Object, FMT_FIXED, ""},
    [C_ArrayedCollection] = {"ArrayedCollection", C_Collection, FMT_FIXED, ""},
    [C_Array] = {"Array", C_ArrayedCollection, FMT_POINTERS, ""},
    [C_ByteArray] = {"ByteArray", C_ArrayedCollection, FMT_BYTES, ""},
    [C_String] = {"String", C_ArrayedCollection, FMT_BYTES, ""},
    [C_Symbol] = {"Symbol", C_String, FMT_NONE, ""},
    [C_CompiledMethod] = {"CompiledMethod", C_Object, FMT_NONE, ""},
    [C_BlockClosure] = {"BlockClosure", C_Object, FMT_NONE,
                        "method receiver environment start shape homeIndex homeId"},
    [C_Behavior] = {"Behavior", C_Object, FMT_NONE, "superclass methodDictionary format"},
    [C_ClassDescription] = {"ClassDescription", C_Behavior, FMT_NONE, "instanceVariables"},
    [C_Class] = {"Class", C_ClassDescription, FMT_NONE, "name"},
    [C_Metaclass] = {"Metaclass", C_ClassDescription, FMT_NONE, "thisClass"},
    [C_TranscriptStream] = {"TranscriptStream", C_Object, FMT_NONE, ""},
    [C_SystemDictionary] = {"SystemDictionary", C_Object, FMT_NONE, ""},
};

static void define_global(VM *vm, oop name, oop value)
{
    push(vm, value);
    oop assoc = om_alloc(vm, vm->cls[C_Association], FMT_FIXED, ASSOC_SIZE);
    vm->sp--;
    om_store(vm, assoc, ASSOC_KEY, name);
    om_store(vm, assoc, ASSOC_VALUE, value);
    vm->globals = idict_put(vm, vm->globals, name, assoc);
}

/* ---- Making classes ---------------------------------------------------- */

static bool name_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

/* Turn "a b c" into #(a b c), refusing names already used further up. */
static oop parse_instvars(VM *vm, oop super, const char *s, uint32_t n)
{
    uint32_t base = vm->sp;
    for (uint32_t i = 0; i < n;) {
        if (isspace((unsigned char)s[i])) { i++; continue; }
        uint32_t start = i;
        while (i < n && name_char(s[i])) i++;
        if (i == start || isdigit((unsigned char)s[start])) vm_error(vm, "bad instance variable name");
        oop sym = intern(vm, s + start, i - start);
        bool used = false;
        for (uint32_t k = base; k < vm->sp; k++) used |= vm->stack[k] == sym;
        for (oop c = super; c != OOP_NIL; c = om_get(vm, c, CLASS_SUPER)) {
            oop names = om_get(vm, c, CLASS_INSTVARS);
            for (uint32_t k = 0; names != OOP_NIL && k < om_size(vm, names); k++) used |= om_get(vm, names, k) == sym;
        }
        if (used) vm_error(vm, "instance variable %.*s is already defined", (int)(i - start), s + start);
        push(vm, sym);
    }
    uint32_t count = vm->sp - base;
    oop names = OOP_NIL;
    if (count) {
        names = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, count);
        for (uint32_t k = 0; k < count; k++) om_store(vm, names, k, vm->stack[base + k]);
    }
    vm->sp = base;
    return names;
}

/* Fill in a class and its metaclass. This is where the hierarchy closes on
 * itself: metaclasses mirror the class hierarchy, except that the metaclass
 * of the root inherits from Class. */
static void init_class(VM *vm, oop cls, oop meta, oop name, oop super, Format fmt, oop instvars)
{
    uint32_t fields = (super == OOP_NIL ? 0 : class_fields(vm, super)) +
                      (instvars == OOP_NIL ? 0 : om_size(vm, instvars));
    om_set_class(vm, cls, meta);
    om_store(vm, cls, CLASS_SUPER, super);
    om_store(vm, cls, CLASS_FORMAT, int_oop((int32_t)(fields << 4 | (uint32_t)fmt)));
    om_store(vm, cls, CLASS_INSTVARS, instvars);
    om_store(vm, cls, CLASS_NAME, name);

    om_set_class(vm, meta, vm->cls[C_Metaclass]);
    om_store(vm, meta, CLASS_SUPER, super == OOP_NIL ? vm->cls[C_Class] : class_of(vm, super));
    om_store(vm, meta, CLASS_FORMAT, int_oop(CLASS_SIZE << 4 | FMT_NONE));
    om_store(vm, meta, META_THIS_CLASS, cls);
}

oop new_class(VM *vm, oop name, oop super, const char *instvars, uint32_t n)
{
    char s[64];
    uint32_t len = om_size(vm, name);
    if (len > sizeof s) vm_error(vm, "class name is too long");
    memcpy(s, om_bytes(vm, name), len);
    bool ok = len > 0 && isupper((unsigned char)s[0]);
    for (uint32_t i = 0; i < len; i++) ok = ok && name_char(s[i]);
    if (!ok) vm_error(vm, "a class name must be a capitalized identifier");

    oop vars = parse_instvars(vm, super, instvars, n);
    Format fmt = (Format)(oop_int(om_get(vm, super, CLASS_FORMAT)) & 0xF);
    if (vars != OOP_NIL && fmt == FMT_BYTES) vm_error(vm, "a class of bytes cannot have instance variables");
    if (vars != OOP_NIL && class_fields(vm, super) + om_size(vm, vars) > 255) vm_error(vm, "too many instance variables");

    oop assoc = idict_get(vm, vm->globals, name);
    if (assoc != OOP_NONE) {
        oop old = om_get(vm, assoc, ASSOC_VALUE);
        if (is_class(vm, old) && class_of(vm, old) != vm->cls[C_Metaclass] && om_get(vm, old, CLASS_NAME) == name) {
            /* The same definition again is harmless; symbols compare by identity. */
            oop was = om_get(vm, old, CLASS_INSTVARS);
            bool same = om_get(vm, old, CLASS_SUPER) == super && (was == OOP_NIL) == (vars == OOP_NIL);
            if (same && vars != OOP_NIL) {
                same = om_size(vm, was) == om_size(vm, vars);
                for (uint32_t i = 0; same && i < om_size(vm, vars); i++)
                    same = om_get(vm, was, i) == om_get(vm, vars, i);
            }
            if (same) return old;
            vm_error(vm, "class %.*s already exists (changing a class is not supported yet)", (int)len, s);
        }
    }
    push(vm, vars);
    oop meta = om_alloc(vm, vm->cls[C_Metaclass], FMT_FIXED, CLASS_SIZE);
    push(vm, meta);
    oop cls = om_alloc(vm, meta, FMT_FIXED, CLASS_SIZE);
    vm->sp -= 2;
    init_class(vm, cls, meta, name, super, fmt, vars);
    if (assoc != OOP_NONE) om_store(vm, assoc, ASSOC_VALUE, cls);
    else define_global(vm, name, cls);
    return cls;
}

/* ---- Bootstrap --------------------------------------------------------- */

/* "Foo" or "Foo class" */
static oop find_class(VM *vm, const char *name)
{
    size_t n = strlen(name);
    bool meta = n > 6 && strcmp(name + n - 6, " class") == 0;
    oop assoc = idict_get(vm, vm->globals, intern(vm, name, (uint32_t)(meta ? n - 6 : n)));
    oop c = assoc == OOP_NONE ? OOP_NIL : om_get(vm, assoc, ASSOC_VALUE);
    if (!is_class(vm, c)) vm_error(vm, "%s is not a class", name);
    return meta ? class_of(vm, c) : c;
}

static void bootstrap(VM *vm)
{
    /* nil, true and false have fixed oops, so the allocator can fill new
     * objects with nil before nil itself exists. */
    for (uint32_t i = 1; i <= 3; i++) {
        vm->ot_used = i;
        om_alloc(vm, OOP_NONE, FMT_FIXED, 0);
    }
    /* Classes, metaclasses and symbols all need each other, so allocate
     * every class before filling any in. */
    oop metas[C_COUNT];
    for (int i = 0; i < C_COUNT; i++) {
        vm->cls[i] = om_alloc(vm, OOP_NONE, FMT_FIXED, CLASS_SIZE);
        metas[i] = om_alloc(vm, OOP_NONE, FMT_FIXED, CLASS_SIZE);
        push(vm, metas[i]); /* nothing refers to it until init_class */
    }
    om_set_class(vm, OOP_NIL, vm->cls[C_UndefinedObject]);
    om_set_class(vm, OOP_TRUE, vm->cls[C_True]);
    om_set_class(vm, OOP_FALSE, vm->cls[C_False]);

    vm->globals = idict_new(vm);
    for (int i = 0; i < C_COUNT; i++) {
        oop super = classes[i].super < 0 ? OOP_NIL : vm->cls[classes[i].super];
        oop name = intern_z(vm, classes[i].name);
        const char *vars = classes[i].instvars;
        oop instvars = parse_instvars(vm, super, vars, (uint32_t)strlen(vars));
        init_class(vm, vm->cls[i], metas[i], name, super, (Format)classes[i].format, instvars);
        define_global(vm, name, vm->cls[i]);
    }
    for (int i = 0; i < SP_COUNT; i++) vm->special[i] = intern_z(vm, special_names[i]);
    /* In two steps, because interning can collect an object nobody holds. */
    oop name = intern_z(vm, "Transcript");
    define_global(vm, name, om_alloc(vm, vm->cls[C_TranscriptStream], FMT_FIXED, 0));

    name = intern_z(vm, "Smalltalk");
    define_global(vm, name, om_alloc(vm, vm->cls[C_SystemDictionary], FMT_FIXED, 0));
    vm->sp = 0;

    install_primitives(vm);
    for (const PreludeMethod *m = prelude; m->cls; m++)
        compile_method(vm, find_class(vm, m->cls), m->source, strlen(m->source));
}

static bool boot(VM *vm)
{
    if (setjmp(vm->trap)) return false;
    bootstrap(vm);
    return true;
}

VM *vm_new(const VMConfig *cfg)
{
    VM *vm = calloc(1, sizeof *vm);
    if (!vm) return NULL;
    vm->write = cfg->write;
    vm->write_ctx = cfg->write_ctx;
    vm->gc_stress = cfg->gc_stress;
    if (!om_init(vm, cfg->heap_bytes, cfg->ot_entries) || !boot(vm)) {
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
    vm->interrupt = false;
    if (setjmp(vm->trap)) return false;
    *result = vm_run(vm, compile_doit(vm, src, n), OOP_NIL);
    return true;
}

bool vm_define(VM *vm, const char *cls, const char *src)
{
    vm->sp = vm->nframes = 0;
    if (setjmp(vm->trap)) return false;
    compile_method(vm, find_class(vm, cls), src, strlen(src));
    return true;
}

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

bool vm_repl_line(VM *vm, const char *line, size_t n)
{
    size_t i = 0;
    while (i < n && strchr(" \t\r\n", line[i]) && line[i]) i++;
    if (i == n) return true;
    oop result;
    if (vm_eval(vm, line, n, &result)) {
        print_oop(vm, result, vm->write, vm->write_ctx);
        say(vm, "\n");
        return true;
    }
    say(vm, "Error: ");
    say(vm, vm->error);
    say(vm, "\n");
    traceback(vm);
    return false;
}
