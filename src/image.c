/* Images: ready-made objects that stay in flash.
 *
 * Objects refer to each other by object table index, so a heap can be
 * written out on the host and used in place, wherever it ends up: starting
 * the VM only fills in the object table. The first store into such an
 * object copies its body to RAM and repoints its entry (om_unshare).
 *
 * There are up to two layers. The firmware image has the base classes. The
 * application bundle is built on top of that exact firmware, and holds the
 * application's objects plus new versions of base objects it changed.
 */
#include "vm.h"

#include <stdio.h>
#include <string.h>

static uint32_t hash_more(uint32_t h, const void *data, size_t n)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

uint32_t image_checksum(const ImageHeader *h)
{
    size_t skip = offsetof(ImageHeader, checksum) + sizeof h->checksum;
    return hash_more(2166136261u, (const uint8_t *)h + skip, h->size - skip);
}

/* Everything in the C code that an image depends on. */
uint32_t image_abi(void)
{
    uint32_t counts[] = {IMAGE_VERSION, C_COUNT, OP_COUNT, SP_COUNT, CLASS_SIZE, BLOCK_SIZE, METHOD_FIXED, MESSAGE_SIZE};
    return prim_table_hash(hash_more(hash_more(2166136261u, counts, sizeof counts), operand_bytes, OP_COUNT));
}

static bool refuse(VM *vm, const char *why)
{
    snprintf(vm->error, sizeof vm->error, "%s", why);
    return false;
}

bool image_load(VM *vm, const void *data, size_t size)
{
    const ImageHeader *h = data;
    if ((uintptr_t)data % 4 || size < sizeof *h || h->magic != IMAGE_MAGIC) return refuse(vm, "this is not a Micro Smalltalk image");
    if (h->size > size || h->size < sizeof *h + (uint64_t)h->nobjects * sizeof(ImageEntry)) return refuse(vm, "the image is cut short");
    if (h->abi != image_abi()) return refuse(vm, "the image was built for another version of the VM; build it again");
    if (h->checksum != image_checksum(h)) return refuse(vm, "the image is damaged");
    if (vm->nlayers == 0 && h->parent != 0) return refuse(vm, "this is an application bundle; it needs the firmware image under it");
    if (vm->nlayers == 1 && h->parent != vm->layers[0]->checksum)
        return refuse(vm, h->parent ? "the bundle was built for other firmware; build it again" : "this is a firmware image, not an application bundle");
    if (vm->nlayers >= MAX_LAYERS || vm->heap_used || vm->young_used) return refuse(vm, "too late to load an image");
    if (h->ot_used + RESERVE_OBJECTS + 1 > vm->ot_size) return refuse(vm, "the object table is too small for this image");

    const ImageEntry *e = (const ImageEntry *)(h + 1);
    for (uint32_t i = 0; i < h->nobjects; i++) {
        if (e[i].index == 0 || e[i].index >= h->ot_used || e[i].offset % 4 || e[i].offset > h->size - sizeof(ObjHeader))
            return refuse(vm, "the image is damaged");
    }
    for (uint32_t i = 0; i < h->nobjects; i++) {
        /* Never written through: om_store insists on RAM. */
        vm->ot[e[i].index] = (uint8_t *)(uintptr_t)((const uint8_t *)data + e[i].offset);
        vm->permanent[e[i].index / 8] |= (uint8_t)(1u << e[i].index % 8);
    }
    vm->layers[vm->nlayers++] = h;
    vm->ot_used = h->ot_used;
    memcpy(vm->cls, h->cls, sizeof vm->cls);
    memcpy(vm->special, h->special, sizeof vm->special);
    vm->dnu_selector = h->dnu_selector;
    vm->symbols = h->symbols;
    vm->nsymbols = h->nsymbols;
    vm->globals = h->globals;
    vm->boot_list = h->boot_list;

    /* Indices that were garbage on the host are free here. */
    vm->ot_free = vm->ot_live = 0;
    for (uint32_t i = vm->ot_used - 1; i > 0; i--) {
        if (om_permanent(vm, i)) {
            vm->ot_live++;
        } else {
            vm->ot[i] = (uint8_t *)((uintptr_t)vm->ot_free << 1 | 1);
            vm->ot_free = i;
        }
    }
    flush_cache(vm);
    return true;
}

/* ---- Source code --------------------------------------------------------
 *
 * Each method's source is packed separately, so any one can be read without
 * unpacking others and without a buffer. Bytes 129 to 255 stand for a pair
 * of bytes, each of which may stand for a pair again. 128 means that the
 * next byte is to be taken literally. */

static const SourceEntry *find_source(const ImageHeader *h, uint32_t index, const SourceSection **section)
{
    if (!h->sources) return NULL;
    const SourceSection *s = (const SourceSection *)(const void *)((const uint8_t *)h + h->sources);
    uint32_t low = 0, high = s->count;
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        if (s->entries[mid].index < index) low = mid + 1;
        else high = mid;
    }
    *section = s;
    return low < s->count && s->entries[low].index == index ? &s->entries[low] : NULL;
}

static void unpack(const SourceSection *s, const SourceEntry *e, uint8_t *out)
{
    const uint8_t *in = (const uint8_t *)s + e->offset;
    uint8_t stack[128];
    uint32_t n = 0, depth = 0;
    while (n < e->length) {
        uint8_t c = depth ? stack[--depth] : *in++;
        if (c < 128) {
            out[n++] = c;
        } else if (c == 128) {
            out[n++] = *in++; /* never part of a pair */
        } else {
            stack[depth++] = s->pairs[c - 128][1];
            stack[depth++] = s->pairs[c - 128][0];
        }
    }
}

static const SourceEntry *image_source(const VM *vm, oop method, const SourceSection **s)
{
    if (!om_permanent(vm, method >> 2)) return NULL;
    for (uint32_t i = vm->nlayers; i-- > 0;) {
        const SourceEntry *e = find_source(vm->layers[i], method >> 2, s);
        if (e) return e;
    }
    return NULL;
}

uint32_t method_hash(const VM *vm, oop method)
{
    const SourceSection *s;
    const SourceEntry *e = image_source(vm, method, &s);
    oop own = om_get(vm, method, METHOD_SOURCE);
    return e ? e->hash : own != OOP_NIL ? hash_bytes(om_bytes(vm, own), om_size(vm, own)) : 0;
}

bool method_typed(const VM *vm, oop method) { return ((uint32_t)oop_int(om_get(vm, method, METHOD_SHAPE)) & METHOD_TYPED) != 0; }

/* A String, or nil if there is no source for this method. */
oop method_source(VM *vm, oop method)
{
    const SourceSection *s;
    const SourceEntry *e = image_source(vm, method, &s);
    if (!e) return om_get(vm, method, METHOD_SOURCE);
    oop r = om_alloc(vm, vm->cls[C_String], FMT_BYTES, e->length);
    unpack(s, e, om_bytes(vm, r));
    return r;
}

/* What the firmware image has at this object table index, or NULL. */
static const ObjHeader *firmware_object(const VM *vm, oop o)
{
    const ImageHeader *h = vm->layers[0];
    const ImageEntry *e = (const ImageEntry *)(h + 1);
    uint32_t low = 0, high = h->nobjects; /* they are in order of index */
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        if (e[mid].index < o >> 2) low = mid + 1;
        else high = mid;
    }
    return low < h->nobjects && e[low].index == o >> 2 ? (const ObjHeader *)(const void *)((const uint8_t *)h + e[low].offset) : NULL;
}
bool in_firmware(const VM *vm, oop o) { return vm->nlayers && firmware_object(vm, o); }

/* The method a class has in the firmware itself, or OOP_NONE. */
static oop firmware_method(const VM *vm, oop cls, oop selector)
{
    const ObjHeader *h = vm->nlayers ? firmware_object(vm, cls) : NULL;
    if (h) h = firmware_object(vm, ((const oop *)(h + 1))[CLASS_METHODS]);
    for (uint32_t i = 1; h && i < h->info >> 8; i += 2) /* nil has no fields */
        if (((const oop *)(h + 1))[i] == selector) return ((const oop *)(h + 1))[i + 1];
    return OOP_NONE;
}

void remove_method(VM *vm, oop cls, oop selector)
{
    oop original = firmware_method(vm, cls, selector);
    if (original != OOP_NONE) {
        install_method(vm, cls, selector, original);
        return;
    }
    oop dict = om_get(vm, cls, CLASS_METHODS);
    if (dict == OOP_NIL || idict_get(vm, dict, selector) == OOP_NONE) return;
    om_unshare(vm, cls);
    dict = idict_remove(vm, dict, selector);
    om_store(vm, cls, CLASS_METHODS, dict);
    flush_cache(vm);
}
