/* Object memory: object table, allocation, symbols, identity dictionaries.
 *
 * om_alloc is the only allocator; it bumps a pointer, for young or, if they
 * are large, for old objects, and collects when memory or table entries run out. om_store is the only way to put a
 * reference into an existing object.
 */
#include "vm.h"

#include <assert.h>
#include <string.h>

bool om_init(VM *vm, uint32_t heap_bytes, uint32_t young_bytes, uint32_t ot_entries)
{
    if (ot_entries < 8 || ot_entries > (1u << 30)) return false;
    vm->heap_size = heap_bytes & ~3u;
    vm->ot_size = ot_entries;
    vm->ot_used = 4; /* unused, nil, true, false */
    vm->heap = vm->alloc(vm->heap_size ? vm->heap_size : 4, false);
    vm->young = young_bytes >= 256 ? vm->alloc(young_bytes & ~3u, true) : NULL;
    if (vm->young) vm->young_size = young_bytes & ~3u; /* it also works without */
    vm->ot = vm->alloc(ot_entries * sizeof *vm->ot, true);
    vm->permanent = vm->alloc(ot_entries / 8 + 1, true);
    return vm->heap && vm->ot && vm->permanent;
}

void om_free(VM *vm)
{
    vm->dealloc(vm->heap);
    if (vm->young) vm->dealloc(vm->young);
    vm->dealloc(vm->ot);
    vm->dealloc(vm->permanent);
}

/* Running code cannot use the last of the memory. The prompt can, so that
 * after "out of memory" there is room to compile "big := nil". */
/* The reserve is for the prompt, to recover with, and for the exception that tells. */
static bool may_use_all(const VM *vm) { return vm->use_reserve || (!vm->nframes && !vm->from_link); }
static bool heap_fits(const VM *vm, uint32_t bytes)
{
    uint32_t reserve = may_use_all(vm) ? 0 : RESERVE_BYTES, avail = vm->heap_size - vm->heap_used;
    return avail >= reserve && avail - reserve >= bytes;
}
static bool table_fits(const VM *vm) /* ot_live leaves out entry 0 */
{
    return vm->ot_live + 1 + (may_use_all(vm) ? 0 : RESERVE_OBJECTS) < vm->ot_size;
}

static bool young_fits(const VM *vm, uint32_t bytes) { return vm->young_size - vm->young_used >= bytes + 4; }

/* Collect as little as is enough. */
static void make_room(VM *vm, uint32_t bytes, bool small)
{
    /* Whatever survives may have to move to the old objects. */
    bool can = vm->heap_size - vm->heap_used >= vm->young_used + RESERVE_BYTES;
    if (vm->young_used && can && (small || heap_fits(vm, bytes))) {
        gc_scavenge(vm);
        if (table_fits(vm) && ((small && young_fits(vm, bytes)) || heap_fits(vm, bytes))) return;
    }
    gc_collect(vm);
}

oop om_alloc(VM *vm, oop cls, Format fmt, uint32_t size)
{
    if (size > MAX_OBJ_SIZE) vm_error(vm, "object too large");
    bool oops = fmt == FMT_FIXED || fmt == FMT_POINTERS;
    uint32_t bytes = oops ? size * 4 : (size + 3) & ~3u;
    uint32_t total = (uint32_t)sizeof(ObjHeader) + bytes;
    bool small = total + 4 <= vm->young_size / 4; /* others are not worth moving */
    if (vm->gc_stress) gc_stressed(vm);
    if (!table_fits(vm) || !(small ? young_fits(vm, total) : heap_fits(vm, total))) make_room(vm, total, small);
    bool young = small && young_fits(vm, total);
    if (!young && !heap_fits(vm, total)) vm_raise(vm, ERROR_ROOM, "out of memory: heap is full");
    if (!table_fits(vm)) vm_raise(vm, ERROR_ROOM, "out of memory: object table is full");

    uint8_t *p = young ? vm->young + vm->young_used + 4 : vm->heap + vm->heap_used;
    if (young) vm->young_used += total + 4;
    else vm->heap_used += total;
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
    if (young) *(uint32_t *)(void *)(p - 4) = index;
    else if (cls && om_in_young(vm, vm->ot[cls >> 2])) om_remember(vm, index << 2);
    return index << 2;
}

void om_unshare(VM *vm, oop o)
{
    if (om_in_ram(vm, o >> 2)) return;
    uint32_t n = object_bytes(om_header(vm, o));
    if (vm->gc_stress) gc_stressed(vm);
    if (!heap_fits(vm, n)) gc_collect(vm);
    if (!heap_fits(vm, n)) vm_raise(vm, ERROR_ROOM, "out of memory: heap is full");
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
    if (om_in_young(vm, vm->ot[h->cls >> 2])) om_remember(vm, o);
}

/* ---- Old objects that refer to young ones ------------------------------ */

void om_remember(VM *vm, oop o)
{
    ObjHeader *h = om_header(vm, o);
    if (h->info & REMEMBERED) return;
    h->info |= REMEMBERED;
    if (vm->nremembered < MAX_REMEMBERED) vm->remembered[vm->nremembered++] = o >> 2;
    else vm->remembered_lost = true;
}

/* Move an object to the old ones now. */
static void make_old(VM *vm, oop o)
{
    uint32_t n = object_bytes(om_header(vm, o));
    if (!om_in_young(vm, om_header(vm, o))) return;
    if (!heap_fits(vm, n)) gc_collect(vm);
    if (!om_in_young(vm, om_header(vm, o))) return;
    if (!heap_fits(vm, n)) vm_raise(vm, ERROR_ROOM, "out of memory: heap is full");
    uint8_t *p = vm->heap + vm->heap_used;
    memcpy(p, om_header(vm, o), n);
    vm->heap_used += n;
    vm->ot[o >> 2] = p; /* the collector sees that the young body is nobody's */
    om_remember(vm, o); /* perhaps for nothing */
}

void om_swap(VM *vm, oop a, oop b)
{
    /* The collector counts on every object in flash being permanent. */
    om_unshare(vm, a);
    om_unshare(vm, b);
    /* An old object may refer to either, and has not remembered that. */
    make_old(vm, a);
    make_old(vm, b);
    uint8_t *body = vm->ot[a >> 2];
    vm->ot[a >> 2] = vm->ot[b >> 2];
    vm->ot[b >> 2] = body;
    /* The bit has moved with the body, but the list is by index. */
    om_header(vm, a)->info &= ~REMEMBERED;
    om_header(vm, b)->info &= ~REMEMBERED;
    om_remember(vm, a);
    om_remember(vm, b);
}

/* This and om_store are the places where references are stored. */
void om_set_class(VM *vm, oop obj, oop cls)
{
    om_header(vm, obj)->cls = cls;
    if (cls && !om_in_young(vm, om_header(vm, obj)) && om_in_young(vm, vm->ot[cls >> 2])) om_remember(vm, obj);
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

/* The symbol, or OOP_NONE and where it belongs. */
static oop find_symbol(const VM *vm, const char *s, uint32_t n, uint32_t *at)
{
    uint32_t mask = om_size(vm, vm->symbols) - 1;
    uint32_t i = hash_bytes((const uint8_t *)s, n) & mask;
    for (;; i = (i + 1) & mask) {
        oop sym = om_get(vm, vm->symbols, i);
        if (sym != OOP_NIL && (om_size(vm, sym) != n || (n && memcmp(om_bytes(vm, sym), s, n) != 0))) continue;
        *at = i;
        return sym == OOP_NIL ? OOP_NONE : sym;
    }
}

oop intern(VM *vm, const char *s, uint32_t n)
{
    uint32_t i;
    if (!vm->symbols) symbols_grow(vm);
    oop sym = find_symbol(vm, s, n, &i);
    if (sym) return sym; /* this needs no memory */
    /* The table is in flash until the first new symbol. Fuller is slower, but only
     * for the compiler, and twice the size is a lot of memory. */
    if ((vm->nsymbols + 1) * 8 > om_size(vm, vm->symbols) * 7) {
        symbols_grow(vm);
        find_symbol(vm, s, n, &i);
    }
    om_unshare(vm, vm->symbols);
    sym = new_string(vm, C_Symbol, s, n);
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

/* Into a new dictionary, because gaps would end searches early. */
oop idict_remove(VM *vm, oop dict, oop key)
{
    uint32_t cap = (om_size(vm, dict) - 1) / 2, tally = 0;
    push(vm, dict);
    push(vm, key);
    oop d = idict_alloc(vm, cap);
    vm->sp -= 2;
    for (uint32_t i = 0; i < cap; i++) {
        oop k = om_get(vm, dict, 1 + i * 2);
        if (k == OOP_NIL || k == key) continue;
        uint32_t t = idict_slot(vm, d, k);
        om_store(vm, d, t, k);
        om_store(vm, d, t + 1, om_get(vm, dict, 2 + i * 2));
        tally++;
    }
    om_store(vm, d, 0, int_oop((int32_t)tally));
    return d;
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
