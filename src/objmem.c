/* Object memory: object table, allocation, symbols, identity dictionaries.
 *
 * om_alloc is the only allocator; it bumps a pointer, and collects when
 * memory or table entries run out. om_store is the only way to put a
 * reference into an existing object.
 */
#include "vm.h"

#include <assert.h>
#include <string.h>

bool om_init(VM *vm, uint32_t heap_bytes, uint32_t ot_entries)
{
    if (ot_entries < 8 || ot_entries > (1u << 30)) return false;
    vm->heap_size = heap_bytes & ~3u;
    vm->ot_size = ot_entries;
    vm->ot_used = 4; /* unused, nil, true, false */
    vm->heap = vm->alloc(vm->heap_size ? vm->heap_size : 4, false);
    vm->ot = vm->alloc(ot_entries * sizeof *vm->ot, true);
    vm->permanent = vm->alloc(ot_entries / 8 + 1, true);
    return vm->heap && vm->ot && vm->permanent;
}

void om_free(VM *vm)
{
    vm->dealloc(vm->heap);
    vm->dealloc(vm->ot);
    vm->dealloc(vm->permanent);
}

ObjHeader *om_header(const VM *vm, oop o)
{
    assert(is_obj(o) && (o >> 2) > 0 && (o >> 2) < vm->ot_used);
    assert(((uintptr_t)vm->ot[o >> 2] & 1) == 0); /* a collected object */
    ObjHeader *h = (ObjHeader *)(void *)vm->ot[o >> 2];
    assert(h);
    return h;
}

/* Running code cannot use the last of the memory. The prompt can, so that
 * after "out of memory" there is room to compile "big := nil". */
static bool heap_fits(const VM *vm, uint32_t bytes)
{
    uint32_t reserve = vm->nframes ? RESERVE_BYTES : 0, avail = vm->heap_size - vm->heap_used;
    return avail >= reserve && avail - reserve >= bytes;
}
static bool table_fits(const VM *vm) /* ot_live leaves out entry 0 */
{
    return vm->ot_live + 1 + (vm->nframes ? RESERVE_OBJECTS : 0) < vm->ot_size;
}

oop om_alloc(VM *vm, oop cls, Format fmt, uint32_t size)
{
    if (size > MAX_OBJ_SIZE) vm_error(vm, "object too large");
    bool oops = fmt == FMT_FIXED || fmt == FMT_POINTERS;
    uint32_t bytes = oops ? size * 4 : (size + 3) & ~3u;
    uint32_t total = (uint32_t)sizeof(ObjHeader) + bytes;
    if (vm->gc_stress || !heap_fits(vm, total) || !table_fits(vm)) gc_collect(vm);
    if (!heap_fits(vm, total)) vm_error(vm, "out of memory: heap is full");
    if (!table_fits(vm)) vm_error(vm, "out of memory: object table is full");

    uint8_t *p = vm->heap + vm->heap_used;
    vm->heap_used += total;
    ObjHeader *h = (ObjHeader *)(void *)p;
    h->cls = cls;
    h->info = size << 8 | (uint32_t)fmt;
    if (oops) {
        oop *f = (oop *)(h + 1);
        for (uint32_t i = 0; i < size; i++) f[i] = OOP_NIL;
    } else {
        memset(h + 1, 0, bytes);
    }
    uint32_t index = vm->ot_free;
    if (index) vm->ot_free = (uint32_t)((uintptr_t)vm->ot[index] >> 1);
    else index = vm->ot_used++;
    vm->ot[index] = p;
    vm->ot_live++;
    return index << 2;
}

void om_unshare(VM *vm, oop o)
{
    if (om_in_ram(vm, o >> 2)) return;
    uint32_t n = object_bytes(om_header(vm, o));
    if (vm->gc_stress || !heap_fits(vm, n)) gc_collect(vm);
    if (!heap_fits(vm, n)) vm_error(vm, "out of memory: heap is full");
    uint8_t *p = vm->heap + vm->heap_used;
    memcpy(p, om_header(vm, o), n);
    vm->heap_used += n;
    vm->ot[o >> 2] = p;
}

/* Give an object a new body, leaving the old one to the collector. */
void om_new_body(VM *vm, oop o, uint32_t size)
{
    const ObjHeader *old = om_header(vm, o);
    uint8_t *p = vm->heap + vm->heap_used;
    ObjHeader *h = (ObjHeader *)(void *)p;
    assert(sizeof *h + size * 4 <= vm->heap_size - vm->heap_used);
    vm->heap_used += (uint32_t)sizeof *h + size * 4;
    h->cls = old->cls;
    h->info = size << 8 | (old->info & 0xF);
    for (uint32_t i = 0; i < size; i++) ((oop *)(h + 1))[i] = OOP_NIL;
    vm->ot[o >> 2] = p;
}

/* The one place references are stored; a write barrier would go here. */
void om_store(VM *vm, oop obj, uint32_t i, oop value)
{
    assert(om_format(vm, obj) == FMT_METHOD ? i * 4 + 4 <= om_size(vm, obj) : i < om_size(vm, obj));
    assert(om_in_ram(vm, obj >> 2)); /* else om_unshare was forgotten */
    ((oop *)(om_header(vm, obj) + 1))[i] = value;
}

void om_set_class(VM *vm, oop obj, oop cls) { om_header(vm, obj)->cls = cls; }

oop class_of(const VM *vm, oop o)
{
    if (is_int(o)) return vm->cls[C_SmallInteger];
    if (is_char(o)) return vm->cls[C_Character];
    return om_header(vm, o)->cls;
}

bool is_class(const VM *vm, oop o)
{
    if (!is_obj(o)) return false;
    oop c = class_of(vm, o), meta = vm->cls[C_Metaclass];
    return c == meta || class_of(vm, c) == meta;
}

bool inherits_from(const VM *vm, oop cls, oop ancestor)
{
    for (; cls != OOP_NIL; cls = om_get(vm, cls, CLASS_SUPER)) if (cls == ancestor) return true;
    return false;
}

oop new_string(VM *vm, ClassIndex cls, const char *s, uint32_t n)
{
    oop o = om_alloc(vm, vm->cls[cls], FMT_BYTES, n);
    if (n) memcpy(om_bytes(vm, o), s, n);
    return o;
}

/* ---- Symbols ----------------------------------------------------------- */

uint32_t hash_bytes(const uint8_t *s, uint32_t n)
{
    uint32_t h = 2166136261u; /* FNV-1a */
    for (uint32_t i = 0; i < n; i++) h = (h ^ s[i]) * 16777619u;
    return h ^ (h >> 15); /* tables index with the low bits */
}

static void symbols_grow(VM *vm)
{
    uint32_t oldcap = vm->symbols ? om_size(vm, vm->symbols) : 0;
    uint32_t cap = oldcap ? oldcap * 2 : 128;
    oop table = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, cap);
    for (uint32_t i = 0; i < oldcap; i++) {
        oop s = om_get(vm, vm->symbols, i);
        if (s == OOP_NIL) continue;
        uint32_t j = hash_bytes(om_bytes(vm, s), om_size(vm, s)) & (cap - 1);
        while (om_get(vm, table, j) != OOP_NIL) j = (j + 1) & (cap - 1);
        om_store(vm, table, j, s);
    }
    vm->symbols = table;
}

oop intern(VM *vm, const char *s, uint32_t n)
{
    if (!vm->symbols || (vm->nsymbols + 1) * 4 > om_size(vm, vm->symbols) * 3) symbols_grow(vm);
    uint32_t mask = om_size(vm, vm->symbols) - 1;
    uint32_t i = hash_bytes((const uint8_t *)s, n) & mask;
    for (;; i = (i + 1) & mask) {
        oop sym = om_get(vm, vm->symbols, i);
        if (sym == OOP_NIL) break;
        if (om_size(vm, sym) == n && (n == 0 || memcmp(om_bytes(vm, sym), s, n) == 0)) return sym;
    }
    om_unshare(vm, vm->symbols);
    oop sym = new_string(vm, C_Symbol, s, n);
    om_store(vm, vm->symbols, i, sym);
    vm->nsymbols++;
    return sym;
}

oop intern_z(VM *vm, const char *s) { return intern(vm, s, (uint32_t)strlen(s)); }

/* ---- Identity dictionaries ---------------------------------------------
 * An Array: element 0 is the tally, then key/value pairs, open-addressed.
 * Used for method dictionaries and for the globals. Keys are symbols. */

static uint32_t idict_slot(const VM *vm, oop dict, oop key)
{
    uint32_t mask = (om_size(vm, dict) - 1) / 2 - 1;
    uint32_t i = (((key >> 2) * 2654435769u) >> 12) & mask;
    for (;; i = (i + 1) & mask) {
        oop k = om_get(vm, dict, 1 + i * 2);
        if (k == key || k == OOP_NIL) return 1 + i * 2;
    }
}

static oop idict_alloc(VM *vm, uint32_t cap)
{
    oop d = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, 1 + cap * 2);
    om_store(vm, d, 0, int_oop(0));
    return d;
}

oop idict_new(VM *vm) { return idict_alloc(vm, 4); }

oop idict_get(const VM *vm, oop dict, oop key)
{
    uint32_t s = idict_slot(vm, dict, key);
    return om_get(vm, dict, s) == key ? om_get(vm, dict, s + 1) : OOP_NONE;
}

oop idict_put(VM *vm, oop dict, oop key, oop value)
{
    push(vm, dict);
    push(vm, key);
    push(vm, value);
    om_unshare(vm, dict);
    vm->sp -= 3;
    uint32_t s = idict_slot(vm, dict, key);
    if (om_get(vm, dict, s) != key) {
        uint32_t tally = (uint32_t)oop_int(om_get(vm, dict, 0));
        uint32_t cap = (om_size(vm, dict) - 1) / 2;
        if ((tally + 1) * 4 > cap * 3) {
            push(vm, dict);
            push(vm, key);
            push(vm, value);
            oop bigger = idict_alloc(vm, cap * 2);
            vm->sp -= 3;
            for (uint32_t i = 0; i < cap; i++) {
                oop k = om_get(vm, dict, 1 + i * 2);
                if (k == OOP_NIL) continue;
                uint32_t t = idict_slot(vm, bigger, k);
                om_store(vm, bigger, t, k);
                om_store(vm, bigger, t + 1, om_get(vm, dict, 2 + i * 2));
            }
            dict = bigger;
            s = idict_slot(vm, dict, key);
        }
        om_store(vm, dict, 0, int_oop((int32_t)tally + 1));
        om_store(vm, dict, s, key);
    }
    om_store(vm, dict, s + 1, value);
    return dict;
}
