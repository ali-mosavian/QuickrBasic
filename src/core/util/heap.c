/* One heap over several regions: everything the C side, the runtime and the arena take (plat's
 * pmem.c).
 *
 * # How it works
 * A region is blocks back to back, each a header (its bytes with the header's, in use or free)
 * and its payload. Its free blocks are on a list, linked through their payloads: a block is found
 * among them alone. Free blocks join the free ones after them as a walk passes them; a block
 * resized grows into the free ones after it before it moves.
 *
 * A new block goes to the top of the first region with room, heap_bottom's block's (the BASIC
 * heap's) last: that block grows up into its region in place, and what the others hold is left it.
 */
#include "util/heap.h"
#include <string.h>

enum { ALIGN = 16 }; /* the arena's blocks, the stack's segments */

typedef struct {
    alignas(ALIGN) uint32_t size; /* the block's bytes, its header's too */
    bool used;
} Block;

/* A free block's neighbours on its region's list, in its payload. */
typedef struct {
    Block *prev, *next;
} Links;

static Links *links(Block *const b) { return (Links *)(b + 1); }

static void listed(HeapRegion *const r, Block *const b)
{
    *links(b) = (Links){nullptr, r->free};

    if (r->free)
        links(r->free)->prev = b;

    r->free = b;
}

static void unlisted(HeapRegion *const r, Block *const b)
{
    const Links l = *links(b);

    if (l.prev)
        links(l.prev)->next = l.next;
    else
        r->free = l.next;

    if (l.next)
        links(l.next)->prev = l.prev;
}

static size_t rounded(const size_t n) { return (n + ALIGN - 1) & ~(size_t)(ALIGN - 1); }

static size_t needed(const size_t size) { return sizeof(Block) + rounded(size ? size : 1); }

static Block *next(Block *const b) { return (Block *)((uint8_t *)b + b->size); }

/* b with the free blocks after it, in region r. */
static void join(HeapRegion *const r, Block *const b)
{
    for (Block *n = next(b); (uint8_t *)n < r->hi && !n->used; n = next(b)) {
        unlisted(r, n);
        b->size += n->size;
    }
}

/* b to size bytes, its rest a free block when one fits. */
static void split(HeapRegion *const r, Block *const b, const size_t size)
{
    if (b->size - size < sizeof(Block) + ALIGN)
        return;

    Block *const rest = (Block *)((uint8_t *)b + size);
    *rest = (Block){.size = b->size - (uint32_t)size};
    listed(r, rest);

    b->size = (uint32_t)size;
}

void heap_init(Heap *const h) { *h = (Heap){.grow = HEAP_REGIONS}; }

bool heap_add(Heap *const h, void *const mem, const size_t size)
{
    uint8_t *const lo = (uint8_t *)rounded((uintptr_t)mem);
    const size_t n = (uint8_t *)mem + size > lo
                         ? (size_t)((uint8_t *)mem + size - lo) & ~(size_t)(ALIGN - 1)
                         : 0;

    if (h->n == HEAP_REGIONS)
        return false;

    if (n < sizeof(Block) + ALIGN)
        return true;

    HeapRegion *const r = &h->region[h->n++];
    *r = (HeapRegion){.lo = lo, .hi = lo + n};

    *(Block *)lo = (Block){.size = (uint32_t)n};
    listed(r, (Block *)lo);

    return true;
}

void heap_take_all(Heap *const h, const HeapSource *const s)
{
    uint32_t held = 0;

    if (!s->take(s->keep, &held))
        return;

    for (size_t size = s->largest(); size >= s->least; size = s->largest()) {
        uint32_t handle = 0;
        void *const mem = s->take(size, &handle);

        if (!mem)
            break;

        if (!heap_add(h, mem, size)) {
            s->give(handle);
            break;
        }
    }

    s->give(held);
}

static HeapRegion *region_of(const Heap *const h, const void *const p)
{
    for (uint32_t i = 0; i < h->n; i++)
        if ((const uint8_t *)p > h->region[i].lo && (const uint8_t *)p < h->region[i].hi)
            return (HeapRegion *)&h->region[i]; /* heap_after reads alone */

    return nullptr;
}

/* need bytes at the top of region r's last free block with room; null none. */
static void *take_high(HeapRegion *const r, const size_t need)
{
    Block *found = nullptr;

    for (Block *b = r->free; b; b = links(b)->next)
        join(r, b);

    for (Block *b = r->free; b; b = links(b)->next)
        if (b->size >= need && (!found || b > found))
            found = b;

    if (!found)
        return nullptr;

    if (found->size - need < sizeof(Block) + ALIGN) {
        unlisted(r, found);
        found->used = true;
        return found + 1;
    }

    found->size -= (uint32_t)need;
    Block *const b = next(found);
    *b = (Block){.size = (uint32_t)need, .used = true};

    return b + 1;
}

static void *take(Heap *const h, const size_t need)
{
    for (uint32_t i = 0; i < h->n; i++) {
        void *const p = i == h->grow ? nullptr : take_high(&h->region[i], need);

        if (p)
            return p;
    }

    return h->grow < h->n ? take_high(&h->region[h->grow], need) : nullptr;
}

bool heap_extend(Heap *const h, void *const p, const size_t size)
{
    HeapRegion *const r = region_of(h, p);
    Block *const b = (Block *)p - 1;
    const uint32_t had = b->size;
    const size_t need = needed(size);
    join(r, b);

    if (b->size >= need) {
        split(r, b, need);
        return true;
    }

    split(r, b, had);
    return false;
}

void *heap_resize(Heap *const h, void *const p, const size_t size)
{
    if (!p)
        return take(h, needed(size));

    if (heap_extend(h, p, size))
        return p;

    void *const q = take(h, needed(size));

    if (q) {
        Block *const b = (Block *)p - 1;
        memcpy(q, p, b->size - sizeof(Block));
        b->used = false;
        listed(region_of(h, p), b);
    }

    return q;
}

void heap_free(Heap *const h, void *const p)
{
    if (!p)
        return;

    Block *const b = (Block *)p - 1;
    b->used = false;
    listed(region_of(h, p), b);
}

void *heap_bottom(Heap *const h, const size_t size)
{
    const size_t need = needed(size);
    Block *best = nullptr;

    for (uint32_t i = 0; i < h->n; i++) {
        HeapRegion *const r = &h->region[i];

        for (Block *b = r->free; b; b = links(b)->next)
            join(r, b);

        for (Block *b = r->free; b; b = links(b)->next)
            if (b->size >= need && (!best || b->size > best->size)) {
                best = b;
                h->grow = i;
            }
    }

    if (!best)
        return nullptr;

    unlisted(&h->region[h->grow], best);
    split(&h->region[h->grow], best, need);
    best->used = true;
    return best + 1;
}

size_t heap_left(const Heap *const h, const void *const below)
{
    size_t n = 0;

    for (uint32_t i = 0; i < h->n; i++) {
        const HeapRegion *const r = &h->region[i];
        const uintptr_t end =
            (uintptr_t)r->hi < (uintptr_t)below ? (uintptr_t)r->hi : (uintptr_t)below;

        for (Block *b = r->free; b; b = links(b)->next) {
            const size_t to = (uintptr_t)b < end ? end - (uintptr_t)b : 0;
            n += b->size < to ? b->size : to;
        }
    }

    return n;
}

size_t heap_after(const Heap *const h, const void *const p)
{
    const HeapRegion *const r = region_of(h, p);
    const Block *const b = (const Block *)p - 1;
    size_t n = 0;

    for (const Block *f = (const Block *)((const uint8_t *)b + b->size);

         (const uint8_t *)f < r->hi && !f->used;
         f = (const Block *)((const uint8_t *)f + f->size))
        n += f->size;

    return n;
}
