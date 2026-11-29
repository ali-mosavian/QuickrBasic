/* Growable buffers on the C side's heap (plat/pmem.h). */
#ifndef UTIL_GROW_H
#define UTIL_GROW_H
#include <stdint.h>
#include <string.h>
#include "plat/pmem.h"

enum { GROW_LEAST = 64 }; /* a buffer's first items at least */

/* *items, a T * of *cap items of size bytes, holds n at least: grown by half again with resize
   (an allocator of plat/pmem.h), moved maybe, the new items zeroed. false: no memory, unchanged. */
static inline bool grow_with(
    void *(*const resize)(void *, size_t),
    void *const items,
    uint32_t *const cap,
    const uint32_t n,
    const uint32_t size
)
{
    if (n <= *cap)
        return true;

    const uint32_t half_again = *cap + *cap / 2;
    uint32_t want = half_again > n ? half_again : n;
    want = want < GROW_LEAST ? GROW_LEAST : want;

    void *old;
    memcpy(&old, items, sizeof old);
    uint8_t *const p = resize(old, (size_t)want * size);

    if (!p)
        return false;

    memset(p + (size_t)*cap * size, 0, (size_t)(want - *cap) * size);
    memcpy(items, &p, sizeof p);
    *cap = want;
    return true;
}

/* grow_with for the interpreter's own buffers (pmem_priv_resize). */
static inline bool grow_room(void *const items, uint32_t *const cap, const uint32_t n, const uint32_t size)
{
    return grow_with(pmem_priv_resize, items, cap, n, size);
}

/* grow_room for p, a T *, and its cap. */
#define GROW(p, cap, n) grow_room(&(p), &(cap), (n), sizeof *(p))
/* GROW in DOS memory (pmem_dos_resize): a buffer whose bytes have Addrs. */
#define GROW_DOS(p, cap, n) grow_with(pmem_dos_resize, &(p), &(cap), (n), sizeof *(p))

/* A body the compiler reads (comp.cbuf): *p, *cap bytes with a byte of its own before them, n bytes
   at least. DOS memory: the code holds its text's Addrs (S.LD.TXT). */
static inline bool grow_after(uint8_t **const p, uint32_t *const cap, const uint32_t n)
{
    uint8_t *block = *p ? *p - 1 : nullptr;
    uint32_t size = *p ? *cap + 1 : 0;

    if (!grow_with(pmem_dos_resize, &block, &size, n + 1, 1))
        return false;

    *p = block + 1;
    *cap = size - 1;
    return true;
}
#endif
