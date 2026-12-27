/* The garbage collector: mark, then slide the survivors together.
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
static bool mark_one(VM *vm, oop o)
{
    if (!is_obj(o) || !entry_live(vm->ot[o >> 2]) || !om_in_ram(vm, o >> 2)) return false;
    ObjHeader *h = header_at(vm, o >> 2);
    if (h->info & MARK) return false;
    h->info |= MARK;
    return true;
}

/* Mark everything reachable from o. An entry on the mark stack is an object
 * and how far through its references we are, so a wide object needs one
 * entry; only depth uses up the stack. An entry is dropped on its last
 * reference, so lists linked by their last field need no depth either. If
 * the stack does fill up, the object stays marked but unscanned, and
 * mark_all looks for it afterwards. */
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
        else vm->mark_overflow = true;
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
    if (vm->nlayers)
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

static void mark_all(VM *vm)
{
    vm->mark_overflow = false;
    mark_roots(vm);
    while (vm->mark_overflow) {
        vm->mark_overflow = false;
        for (uint32_t i = 1; i < vm->ot_used; i++) {
            if (!entry_live(vm->ot[i]) || !om_in_ram(vm, i)) continue;
            const ObjHeader *h = header_at(vm, i);
            if (!(h->info & MARK)) continue;
            mark(vm, h->cls);
            for (uint32_t k = 0; k < pointer_count(h); k++) mark(vm, ((const oop *)(h + 1))[k]);
        }
    }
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
            vm->ot[i] = (uint8_t *)((uintptr_t)vm->ot_free << 1 | 1);
            vm->ot_free = i;
            continue;
        }
        vm->ot_live++;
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
            h->info &= ~MARK;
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

/* For testing: move the whole heap somewhere else and free the old one, so
 * AddressSanitizer catches any pointer kept across an allocation. */
static void relocate(VM *vm)
{
    uint8_t *heap = vm->alloc(vm->heap_size, false);
    if (!heap) return;
    memcpy(heap, vm->heap, vm->heap_used);
    for (uint32_t i = 1; i < vm->ot_used; i++)
        if (entry_live(vm->ot[i]) && om_in_ram(vm, i)) vm->ot[i] = heap + (vm->ot[i] - vm->heap);
    vm->dealloc(vm->heap);
    vm->heap = heap;
}

void gc_collect(VM *vm)
{
    vm->gc_count++;
    mark_all(vm);
    sweep_table(vm);
    compact(vm);
    flush_cache(vm); /* it may name dead classes and methods */
    if (vm->gc_stress && !vm->pinned) relocate(vm);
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
        if (om_in_ram(vm, i) ? vm->ot[i] >= vm->heap + vm->heap_used : !om_permanent(vm, i)) return false;
        if ((h->info & MARK) || !good_ref(vm, h->cls)) return false;
        for (uint32_t k = 0; k < pointer_count(h); k++)
            if (!good_ref(vm, ((const oop *)(h + 1))[k])) return false;
    }
    while (walked < vm->heap_used) walked += object_bytes((const ObjHeader *)(const void *)(vm->heap + walked));
    return live == vm->ot_live && walked == vm->heap_used;
}
