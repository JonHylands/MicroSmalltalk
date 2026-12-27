/* Making and changing classes. */
#include "vm.h"

#include <ctype.h>
#include <string.h>

/* "Foo" or "Foo class" */
oop find_class(VM *vm, const char *name)
{
    size_t n = strlen(name);
    bool meta = n > 6 && strcmp(name + n - 6, " class") == 0;
    oop assoc = idict_get(vm, vm->globals, intern(vm, name, (uint32_t)(meta ? n - 6 : n)));
    oop c = assoc == OOP_NONE ? OOP_NIL : om_get(vm, assoc, ASSOC_VALUE);
    if (!is_class(vm, c)) vm_error(vm, "%s is not a class", name);
    return meta ? class_of(vm, c) : c;
}

void define_global(VM *vm, oop name, oop value)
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
oop parse_instvars(VM *vm, oop super, const char *s, uint32_t n)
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
void init_class(VM *vm, oop cls, oop meta, oop name, oop super, Format fmt, oop instvars)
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

/* ---- Changing a class ----------------------------------------------------
 *
 * The class object stays the same object, so its subclasses, instances and
 * every variable that refers to it are unaffected. What changes is where
 * instance variables live. Methods address them by position, so the
 * positions inside compiled methods are translated, and every instance gets
 * a new body, which the object table makes a matter of updating one entry.
 */

#define MAX_FIELDS 254
#define FIELD_GONE 255 /* no object has this field, so using it is an error */

/* The names of all fields, inherited ones first; returns how many. */
static uint32_t field_names(const VM *vm, oop super, oop own, oop *names)
{
    uint32_t end = super == OOP_NIL ? 0 : class_fields(vm, super);
    uint32_t total = end + (own == OOP_NIL ? 0 : om_size(vm, own)), next = end;
    for (uint32_t i = end; i < total; i++) names[i] = om_get(vm, own, i - end);
    for (oop c = super; c != OOP_NIL; c = om_get(vm, c, CLASS_SUPER)) {
        oop vars = om_get(vm, c, CLASS_INSTVARS);
        if (vars == OOP_NIL) continue;
        next -= om_size(vm, vars);
        for (uint32_t i = 0; i < om_size(vm, vars); i++) names[next + i] = om_get(vm, vars, i);
    }
    return total;
}

typedef struct {
    uint32_t old_total, new_total; /* fields of the class being changed */
    uint8_t to[MAX_FIELDS];        /* new position of each old field */
} FieldMap;

static uint32_t map_field(const FieldMap *map, uint32_t i)
{
    if (i == FIELD_GONE) return i;
    return i < map->old_total ? map->to[i] : i - map->old_total + map->new_total;
}

static void remap_method(VM *vm, oop method, const FieldMap *map)
{
    uint32_t start = (METHOD_FIXED + method_info(vm, method).nlits) * 4, size = om_size(vm, method);
    uint8_t *code = om_bytes(vm, method);
    for (uint32_t i = start; i < size; i += 1 + operand_bytes[code[i]])
        if (code[i] == OP_PUSH_FIELD || code[i] == OP_STORE_FIELD) code[i + 1] = (uint8_t)map_field(map, code[i + 1]);
}

/* Is o an instance of cls or of one of its subclasses? */
static bool is_instance(const VM *vm, oop o, oop cls) { return inherits_from(vm, class_of(vm, o), cls); }

static oop change_class(VM *vm, oop cls, oop super, Format fmt, oop vars)
{
    oop old_names[MAX_FIELDS], new_names[MAX_FIELDS];
    char name[64];
    FieldMap map;
    class_name(vm, cls, name, sizeof name);
    for (int i = 0; i < C_COUNT; i++) if (vm->cls[i] == cls) vm_error(vm, "%s is part of the system and cannot be changed", name);

    /* Unreachable instances would only cost memory. */
    push(vm, vars);
    gc_collect(vm);
    /* What will be stored into must be in RAM. (Instances get new bodies.) */
    om_unshare(vm, class_of(vm, cls));
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        oop c = om_format(vm, o) == FMT_METHOD ? om_get(vm, o, METHOD_CLASS) : is_class(vm, o) ? o : OOP_NIL;
        if (c != OOP_NIL && inherits_from(vm, c, cls)) om_unshare(vm, o);
    }
    vm->sp--;

    map.old_total = field_names(vm, om_get(vm, cls, CLASS_SUPER), om_get(vm, cls, CLASS_INSTVARS), old_names);
    map.new_total = field_names(vm, super, vars, new_names);
    for (uint32_t i = 0; i < map.old_total; i++) {
        map.to[i] = FIELD_GONE;
        for (uint32_t k = 0; k < map.new_total; k++) if (new_names[k] == old_names[i]) map.to[i] = (uint8_t)k;
    }

    /* Check everything before touching anything. */
    bool same_format = (oop_int(om_get(vm, cls, CLASS_FORMAT)) & 0xF) == (int32_t)fmt;
    uint64_t bytes = 0;
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (is_instance(vm, o, cls)) {
            if (!same_format) vm_error(vm, "%s has instances, which cannot change between fixed, indexed and bytes", name);
            if (om_format(vm, o) == FMT_BYTES) continue;
            bytes += sizeof(ObjHeader) + 4 * (uint64_t)(om_size(vm, o) - map.old_total + map.new_total);
        } else if (o != cls && is_class(vm, o) && inherits_from(vm, o, cls)) {
            if (class_fields(vm, o) - map.old_total + map.new_total > MAX_FIELDS) vm_error(vm, "too many instance variables");
            oop own = om_get(vm, o, CLASS_INSTVARS);
            for (uint32_t i = 0; own != OOP_NIL && i < om_size(vm, own); i++)
                for (uint32_t k = 0; k < map.new_total; k++)
                    if (new_names[k] == om_get(vm, own, i)) {
                        char sub[64];
                        class_name(vm, o, sub, sizeof sub);
                        vm_error(vm, "instance variable %.*s is already defined in subclass %s",
                                 (int)om_size(vm, new_names[k]), (const char *)om_bytes(vm, new_names[k]), sub);
                    }
        }
    }
    if (bytes > vm->heap_size - vm->heap_used) vm_error(vm, "out of memory: no room to convert the instances of %s", name);

    /* From here on nothing can fail. Instances first, while their classes
     * still describe the old layout. */
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (om_format(vm, o) == FMT_METHOD) {
            oop c = om_get(vm, o, METHOD_CLASS);
            if (c != OOP_NIL && inherits_from(vm, c, cls)) remap_method(vm, o, &map);
        } else if (is_instance(vm, o, cls) && om_format(vm, o) != FMT_BYTES) {
            uint32_t old_size = om_size(vm, o);
            const oop *old = om_fields(vm, o);
            om_new_body(vm, o, old_size - map.old_total + map.new_total);
            for (uint32_t i = 0; i < old_size; i++) {
                uint32_t to = i < map.old_total ? map.to[i] : i - map.old_total + map.new_total;
                if (i >= map.old_total || to != FIELD_GONE) om_store(vm, o, to, old[i]);
            }
        }
    }
    for (oop o = om_next(vm, OOP_NONE); o != OOP_NONE; o = om_next(vm, o)) {
        if (!is_class(vm, o) || !inherits_from(vm, o, cls)) continue;
        uint32_t fields = class_fields(vm, o) - map.old_total + map.new_total;
        om_store(vm, o, CLASS_FORMAT, int_oop((int32_t)(fields << 4 | (uint32_t)fmt)));
    }
    om_store(vm, cls, CLASS_SUPER, super);
    om_store(vm, cls, CLASS_INSTVARS, vars);
    om_store(vm, class_of(vm, cls), CLASS_SUPER, class_of(vm, super));
    flush_cache(vm);
    return cls;
}

/* ---- Defining a class -------------------------------------------------- */

/* The class called name, or OOP_NONE. */
static oop existing_class(const VM *vm, oop name)
{
    oop assoc = idict_get(vm, vm->globals, name);
    oop c = assoc == OOP_NONE ? OOP_NIL : om_get(vm, assoc, ASSOC_VALUE);
    bool found = is_class(vm, c) && class_of(vm, c) != vm->cls[C_Metaclass] && om_get(vm, c, CLASS_NAME) == name;
    return found ? c : OOP_NONE;
}

/* Write a class's own variable names into buf, separated by spaces. */
static uint32_t own_names(VM *vm, oop cls, char *buf, uint32_t size)
{
    oop names = om_get(vm, cls, CLASS_INSTVARS);
    uint32_t n = 0;
    for (uint32_t i = 0; names != OOP_NIL && i < om_size(vm, names); i++) {
        oop s = om_get(vm, names, i);
        uint32_t len = om_size(vm, s);
        if (n + len + 1 > size) vm_error(vm, "too many instance variable names");
        memcpy(buf + n, om_bytes(vm, s), len);
        n += len;
        buf[n++] = ' ';
    }
    return n;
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

    oop old = existing_class(vm, name);
    char kept[MAX_NAMES];
    if (old != OOP_NONE && inherits_from(vm, super, old)) vm_error(vm, "%.*s cannot inherit from itself", (int)len, s);
    if (!instvars && old != OOP_NONE) {
        n = own_names(vm, old, kept, sizeof kept);
        instvars = kept;
    }
    oop vars = parse_instvars(vm, super, instvars, n);
    Format fmt = (Format)(oop_int(om_get(vm, super, CLASS_FORMAT)) & 0xF);
    if (vars != OOP_NIL && fmt == FMT_BYTES) vm_error(vm, "a class of bytes cannot have instance variables");
    if (vars != OOP_NIL && class_fields(vm, super) + om_size(vm, vars) > MAX_FIELDS) vm_error(vm, "too many instance variables");

    if (old != OOP_NONE) {
        /* The same definition again changes nothing. */
        oop was = om_get(vm, old, CLASS_INSTVARS);
        bool same = om_get(vm, old, CLASS_SUPER) == super && (was == OOP_NIL) == (vars == OOP_NIL);
        if (same && vars != OOP_NIL) {
            same = om_size(vm, was) == om_size(vm, vars);
            for (uint32_t i = 0; same && i < om_size(vm, vars); i++) same = om_get(vm, was, i) == om_get(vm, vars, i);
        }
        return same ? old : change_class(vm, old, super, fmt, vars);
    }
    push(vm, vars);
    oop meta = om_alloc(vm, vm->cls[C_Metaclass], FMT_FIXED, CLASS_SIZE);
    push(vm, meta);
    oop cls = om_alloc(vm, meta, FMT_FIXED, CLASS_SIZE);
    vm->sp -= 2;
    init_class(vm, cls, meta, name, super, fmt, vars);
    oop assoc = idict_get(vm, vm->globals, name);
    if (assoc != OOP_NONE) {
        push(vm, cls);
        om_unshare(vm, assoc);
        vm->sp--;
        om_store(vm, assoc, ASSOC_VALUE, cls);
    } else {
        define_global(vm, name, cls);
    }
    return cls;
}

