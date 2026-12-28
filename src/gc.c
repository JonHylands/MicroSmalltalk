/* The garbage collector: mark, then slide the survivors together.
 *
 * There are two generations. Small objects are made in a small memory for the
 * young, which is collected when it is full. That is quick, because most of
 * them are garbage by then, and the old objects are not looked at, except
 * those that om_store has noticed referring to young ones. What survives this
 * twice becomes old. Only when the old objects need room is everything collected.
 *
 * Only object table entries hold addresses, so moving an object means
 * updating one word. After a collection the free memory is one piece, and
 * allocation stays a pointer bump.
 *
 * Objects of an image are permanent and are not traced: those still in flash
 * refer only to other permanent objects, and those that were changed, and so
 * copied to RAM, count as roots.
 *
 * Roots are listed in mark_roots. C code that holds the only reference to
 * an object across an allocation must push it on vm->stack meanwhile.
 */
#include "vm.h"

#include <assert.h>
#include <string.h>

#define MARK 0x80u /* in ObjHeader.info */
#define UNSCANNED 0x20u /* marked, but what it refers to is not */

/* An unused table entry holds the next unused index, tagged with a low 1
 * that no address has. */
static bool entry_free(const uint8_t *e) { return ((uintptr_t)e & 1) != 0; }
static bool entry_live(const uint8_t *e) { return e && !entry_free(e); }

uint32_t object_bytes(const ObjHeader *h)
{
    uint32_t size = h->info >> 8, fmt = h->info & 0xF;
    return (uint32_t)sizeof *h + (fmt == FMT_FIXED || fmt == FMT_POINTERS ? size * 4 : (size + 3) & ~3u);
}

/* How many oops the body starts with. */
static uint32_t pointer_count(const ObjHeader *h)
{
    switch ((Format)(h->info & 0xF)) {
    case FMT_FIXED: case FMT_POINTERS: return h->info >> 8;
    case FMT_METHOD: return METHOD_FIXED + SHAPE_LITS((uint32_t)oop_int(((const oop *)(h + 1))[METHOD_SHAPE]));
    default: return 0;
    }
}

static ObjHeader *header_at(const VM *vm, uint32_t index) { return (ObjHeader *)(void *)vm->ot[index]; }

/* ---- Marking ----------------------------------------------------------- */

/* Mark o; true if it is an object that was not marked before. */
static inline bool mark_one(VM *vm, oop o)
{
    if (!is_obj(o)) return false;
    uint8_t *p = vm->ot[o >> 2];
    if (!om_in_young(vm, p) && (vm->minor || !entry_live(p) || !om_in_old(vm, p))) return false;
    ObjHeader *h = (ObjHeader *)(void *)p;
    if (h->info & MARK) return false;
    h->info |= MARK;
    if (vm->minor) vm->young_marked += object_bytes(h) + 4;
    return true;
}

/* Mark everything reachable from o. An entry on the mark stack is an object
 * and how far through its references we are, so a wide object needs one
 * entry; only depth uses up the stack. An entry is dropped on its last
 * reference, so lists linked by their last field need no depth either. If
 * the stack does fill up, the object is marked UNSCANNED, and mark_all looks
 * for it afterwards. */
static void mark(VM *vm, oop o)
{
    MarkEntry *stack = vm->mark_stack;
    uint32_t n = 0;
    if (!mark_one(vm, o)) return;
    stack[n++] = (MarkEntry){o >> 2, 0};
    while (n > 0) {
        MarkEntry *e = &stack[n - 1];
        const ObjHeader *h = header_at(vm, e->index);
        uint32_t i = e->next++;
        oop child = i == 0 ? h->cls : ((const oop *)(h + 1))[i - 1];
        if (i >= pointer_count(h)) n--;
        if (!mark_one(vm, child)) continue;
        if (n < MARK_STACK) stack[n++] = (MarkEntry){child >> 2, 0};
        else {
            header_at(vm, child >> 2)->info |= UNSCANNED;
            vm->mark_overflow = true;
        }
    }
}

static void mark_roots(VM *vm)
{
    mark(vm, OOP_NIL);
    mark(vm, OOP_TRUE);
    mark(vm, OOP_FALSE);
    for (int i = 0; i < C_COUNT; i++) mark(vm, vm->cls[i]);
    for (int i = 0; i < SP_COUNT; i++) mark(vm, vm->special[i]);
    mark(vm, vm->symbols);
    mark(vm, vm->globals);
    mark(vm, vm->pinned);
    mark(vm, vm->boot_list);
    mark(vm, vm->processes);
    mark(vm, vm->active);
    mark(vm, vm->prompt);
    mark(vm, vm->stepper);
    mark(vm, vm->handles);
    mark(vm, vm->eval_process);
    mark(vm, vm->eval_env);
    mark(vm, vm->eval_result);
    mark(vm, vm->eval_target);
    for (int i = 0; i < MAX_EVENTS; i++) mark(vm, vm->event_semaphores[i]);
    if (vm->nlayers && !vm->minor)
        for (uint32_t i = 1; i < vm->layers[vm->nlayers - 1]->ot_used; i++)
            if (om_permanent(vm, i)) mark(vm, i << 2);
    for (uint32_t i = 0; i < vm->sp; i++) mark(vm, vm->stack[i]);
    for (uint32_t i = 0; i < vm->nframes; i++) {
        mark(vm, vm->frames[i].method);
        mark(vm, vm->frames[i].env);
    }
    if (vm->compiler_lits)
        for (uint32_t i = 0; i < *vm->compiler_nlits; i++) mark(vm, vm->compiler_lits[i]);
}

static void mark_references(VM *vm, uint32_t index)
{
    const ObjHeader *h = header_at(vm, index);
    mark(vm, h->cls);
    for (uint32_t k = 0; k < pointer_count(h); k++) mark(vm, ((const oop *)(h + 1))[k]);
}

static bool is_remembered(const VM *vm, uint32_t i) { return om_in_old(vm, vm->ot[i]) && (header_at(vm, i)->info & REMEMBERED); }

static void mark_all(VM *vm, bool minor)
{
    vm->minor = minor;
    vm->mark_overflow = false;
    mark_roots(vm);
    for (uint32_t i = 0; minor && !vm->remembered_lost && i < vm->nremembered; i++) mark_references(vm, vm->remembered[i]);
    for (uint32_t i = 1; minor && vm->remembered_lost && i < vm->ot_used; i++) if (is_remembered(vm, i)) mark_references(vm, i);
    while (vm->mark_overflow) {
        vm->mark_overflow = false;
        for (uint32_t i = 1; i < vm->ot_used; i++) {
            uint8_t *p = vm->ot[i];
            if (!om_in_young(vm, p) && (minor || !entry_live(p) || !om_in_old(vm, p))) continue;
            if (!(header_at(vm, i)->info & UNSCANNED)) continue;
            header_at(vm, i)->info &= ~UNSCANNED;
            mark_references(vm, i);
        }
    }
}

/* ---- The young objects --------------------------------------------------- */

static uint32_t index_at(const uint8_t *p) { return *(const uint32_t *)(const void *)p; }
static ObjHeader *young_at(uint8_t *p) { return (ObjHeader *)(void *)(p + 4); }
/* Not if it is a gap, or if the object has another body by now. */
static bool is_body(const VM *vm, const uint8_t *p) { return index_at(p) && vm->ot[index_at(p)] == p + 4; }

static void free_entry(VM *vm, uint32_t i)
{
    vm->ot[i] = (uint8_t *)((uintptr_t)vm->ot_free << 1 | 1);
    vm->ot_free = i;
}

/* Does this object refer to a young one that will stay young? Those from
 * line up do, and a pinned one. */
static bool stays_young(const VM *vm, oop o, const uint8_t *line)
{
    if (!is_obj(o) || !om_in_young(vm, vm->ot[o >> 2])) return false;
    return vm->ot[o >> 2] >= line || (vm->pinned && o == vm->pinned);
}
static bool refers_to_young(const VM *vm, const ObjHeader *h, const uint8_t *line)
{
    if (stays_young(vm, h->cls, line)) return true;
    for (uint32_t k = 0, n = pointer_count(h); k < n; k++) if (stays_young(vm, ((const oop *)(h + 1))[k], line)) return true;
    return false;
}

/* Bring the list up to date, for when everything below line will be old. */
static void remember_again(VM *vm, const uint8_t *line)
{
    bool all = vm->remembered_lost;
    uint32_t n = all ? vm->ot_used : vm->nremembered, kept = 0;
    vm->remembered_lost = false;
    for (uint32_t k = all; k < n; k++) {
        uint32_t i = all ? k : vm->remembered[k];
        if (all && !is_remembered(vm, i)) continue;
        ObjHeader *h = header_at(vm, i);
        if (!refers_to_young(vm, h, line)) h->info &= ~REMEMBERED;
        else if (kept < MAX_REMEMBERED) vm->remembered[kept++] = i;
        else vm->remembered_lost = true;
    }
    vm->nremembered = kept;
}

/* Move the marked young objects below line to the old ones, as far as there
 * is room, and the others together. */
static void empty_young(VM *vm, const uint8_t *line, bool give_back)
{
    uint8_t *end = vm->young + vm->young_used, *to = vm->young;
    for (uint8_t *from = to, *next; from < end; from = next) {
        ObjHeader *h = young_at(from);
        uint32_t n = object_bytes(h), i = index_at(from);
        next = from + 4 + n;
        if (!is_body(vm, from)) continue;
        if (!(h->info & MARK)) {
            if (give_back) { free_entry(vm, i); vm->ot_live--; }
            continue;
        }
        h->info &= ~MARK;
        if (vm->pinned && i == vm->pinned >> 2) {
            if (to < from) { /* the gap has to look like something */
                *(uint32_t *)(void *)to = 0;
                *young_at(to) = (ObjHeader){OOP_NONE, (uint32_t)(from - to - 12) << 8 | FMT_BYTES};
            }
            to = next;
        } else if (from < line && vm->heap_size - vm->heap_used >= n + RESERVE_BYTES) {
            vm->ot[i] = vm->heap + vm->heap_used;
            memcpy(vm->ot[i], h, n);
            vm->heap_used += n;
        } else {
            if (to != from) memmove(to, from, n + 4);
            vm->ot[i] = to + 4;
            to += n + 4;
        }
    }
    vm->young_used = vm->young_aged = (uint32_t)(to - vm->young);
}

/* The method cache must not name dead objects, whose indices are used again. */
static bool dies(const VM *vm, oop o) { return is_obj(o) && om_in_young(vm, vm->ot[o >> 2]) && !(header_at(vm, o >> 2)->info & MARK); }

void gc_scavenge(VM *vm)
{
    vm->gc_count++;
    vm->young_marked = 0;
    mark_all(vm, true);
    for (int i = 0; i < CACHE_ENTRIES; i++) {
        CacheEntry *e = &vm->cache[i];
        if (e->cls && (dies(vm, e->cls) || dies(vm, e->selector) || dies(vm, e->method))) e->cls = OOP_NONE;
    }
    /* If much survives, make room at once. */
    const uint8_t *line = vm->young + (vm->young_marked > vm->young_size / 2 ? vm->young_used : vm->young_aged);
    remember_again(vm, line);
    for (uint8_t *p = vm->young; p < line; p += 4 + object_bytes(young_at(p)))
        if (is_body(vm, p) && (young_at(p)->info & MARK) && index_at(p) != vm->pinned >> 2 && refers_to_young(vm, young_at(p), line))
            om_remember(vm, index_at(p) << 2);
    empty_young(vm, line, true);
}

/* ---- Compacting -------------------------------------------------------- */

/* Give dead objects' indices back. For live ones, swap index and class: the
 * header gets the index, so that walking the heap in address order can find
 * the table entry, which meanwhile keeps the class. */
static void sweep_table(VM *vm)
{
    vm->ot_free = 0;
    vm->ot_live = 0;
    for (uint32_t i = vm->ot_used - 1; i > 0; i--) {
        ObjHeader *h = header_at(vm, i);
        if (!vm->ot[i]) continue; /* not handed out yet, during bootstrap */
        if (entry_live(vm->ot[i]) && !om_in_ram(vm, i)) {
            vm->ot_live++;
            continue;
        }
        if (entry_free(vm->ot[i]) || !(h->info & MARK)) {
            free_entry(vm, i);
            continue;
        }
        vm->ot_live++;
        if (om_in_young(vm, vm->ot[i])) continue;
        vm->ot[i] = (uint8_t *)(uintptr_t)h->cls;
        h->cls = i;
    }
}

/* Dead bytes that look like a ByteArray, so the heap can still be walked. */
static void fill(uint8_t *p, uint32_t gap)
{
    while (gap) {
        uint32_t n = gap > 1u << 23 ? 1u << 22 : gap;
        ObjHeader *h = (ObjHeader *)(void *)p;
        h->cls = OOP_NONE;
        h->info = (n - (uint32_t)sizeof *h) << 8 | FMT_BYTES;
        p += n;
        gap -= n;
    }
}

static void compact(VM *vm)
{
    uint8_t *from = vm->heap, *end = vm->heap + vm->heap_used, *to = vm->heap;
    while (from < end) {
        ObjHeader *h = (ObjHeader *)(void *)from;
        uint32_t n = object_bytes(h);
        if (h->info & MARK) {
            uint32_t index = h->cls;
            h->cls = (oop)(uintptr_t)vm->ot[index];
            h->info &= ~(MARK | REMEMBERED);
            if (vm->pinned && index == vm->pinned >> 2 && to < from) {
                fill(to, (uint32_t)(from - to));
                to = from;
            }
            vm->ot[index] = to;
            if (to != from) memmove(to, from, n);
            to += n;
        }
        from += n;
    }
    vm->heap_used = (uint32_t)(to - vm->heap);
}

void gc_collect(VM *vm)
{
    vm->gc_count++;
    mark_all(vm, false);
    sweep_table(vm);
    compact(vm);
    empty_young(vm, vm->young + vm->young_used, false);
    vm->nremembered = 0;
    vm->remembered_lost = false;
    if (vm->young_used) /* there was not enough room */
        for (uint32_t i = 1; i < vm->ot_used; i++)
            if (om_in_old(vm, vm->ot[i]) && entry_live(vm->ot[i]) && refers_to_young(vm, header_at(vm, i), vm->young)) om_remember(vm, i << 2);
    flush_cache(vm); /* it may name dead classes and methods */
}

/* For testing: move everything somewhere else and free the old memory, so
 * AddressSanitizer catches any pointer kept across an allocation. */
static void relocate(VM *vm)
{
    uint8_t *heap = vm->alloc(vm->heap_size ? vm->heap_size : 4, false), *young = vm->young ? vm->alloc(vm->young_size, true) : NULL;
    if (!heap || (vm->young && !young)) {
        if (heap) vm->dealloc(heap);
        return;
    }
    memcpy(heap, vm->heap, vm->heap_used);
    if (young) memcpy(young, vm->young, vm->young_used);
    for (uint32_t i = 1; i < vm->ot_used; i++) {
        uint8_t *p = vm->ot[i];
        if (om_in_young(vm, p)) vm->ot[i] = young + (p - vm->young);
        else if (entry_live(p) && om_in_old(vm, p)) vm->ot[i] = heap + (p - vm->heap);
    }
    vm->dealloc(vm->heap);
    if (young) vm->dealloc(vm->young);
    vm->heap = heap;
    vm->young = young;
}

/* Has om_store noticed every reference from an old object to a young one? */
static bool all_remembered(const VM *vm)
{
    for (uint32_t i = 1; i < vm->ot_used; i++) {
        if (!entry_live(vm->ot[i]) || om_in_young(vm, vm->ot[i])) continue;
        const ObjHeader *h = header_at(vm, i);
        bool listed = vm->remembered_lost;
        for (uint32_t k = 0; k < vm->nremembered && !listed; k++) listed = vm->remembered[k] == i;
        if (refers_to_young(vm, h, vm->young) && !(h->info & REMEMBERED && listed)) return false;
    }
    return true;
}

void gc_stressed(VM *vm)
{
    assert(all_remembered(vm));
    if (vm->heap_size - vm->heap_used < vm->young_used + RESERVE_BYTES || (vm->gc_count * 2654435769u) >> 30 == 0) gc_collect(vm);
    else gc_scavenge(vm);
    if (!vm->pinned) relocate(vm);
}

oop om_next(const VM *vm, oop o)
{
    for (uint32_t i = (o >> 2) + 1; i < vm->ot_used; i++) if (entry_live(vm->ot[i])) return i << 2;
    return OOP_NONE;
}

/* ---- Checking ---------------------------------------------------------- */

static bool good_ref(const VM *vm, oop o)
{
    return !is_obj(o) || (o != OOP_NONE && o >> 2 < vm->ot_used && entry_live(vm->ot[o >> 2]));
}

/* For testing: is every reference valid, and the heap walkable? */
bool gc_check(const VM *vm)
{
    uint32_t live = 0, walked = 0;
    for (uint32_t i = 1; i < vm->ot_used; i++) {
        if (!entry_live(vm->ot[i])) continue;
        live++;
        const ObjHeader *h = header_at(vm, i);
        if (om_in_young(vm, vm->ot[i]) ? vm->ot[i] >= vm->young + vm->young_used || !is_body(vm, vm->ot[i] - 4)
            : om_in_old(vm, vm->ot[i]) ? vm->ot[i] >= vm->heap + vm->heap_used : !om_permanent(vm, i)) return false;
        if ((h->info & (MARK | UNSCANNED)) || !good_ref(vm, h->cls)) return false;
        for (uint32_t k = 0; k < pointer_count(h); k++)
            if (!good_ref(vm, ((const oop *)(h + 1))[k])) return false;
    }
    for (uint8_t *p = vm->young; p < vm->young + vm->young_used; p += 4 + object_bytes(young_at(p)))
        if (p + 4 + object_bytes(young_at(p)) > vm->young + vm->young_used) return false;
    if (!all_remembered(vm)) return false;
    while (walked < vm->heap_used) walked += object_bytes((const ObjHeader *)(const void *)(vm->heap + walked));
    return live == vm->ot_live && walked == vm->heap_used;
}
