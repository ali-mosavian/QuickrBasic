/* The platform's memory: one heap (util/heap.h) over everything the host gives.
 *
 * # How it works
 * pmem_init sets mem_base (Addr 0) and makes every block the host gives a region of the heap:
 * the C side's buffers, the runtime's, the arena's regions and blocks, the heap arrays, and at the
 * bottom of the largest the BASIC heap, which grows up into the room after it (pmem_bottom,
 * pmem_extend). Each block is an Addr's. DOS32: DPMI's largest block, less what DOS/32A keeps, and DOS's largest
 * block under 1 MB, less what SHELL and the sound card's buffer need.
 */
#ifndef PLAT_PMEM_H
#define PLAT_PMEM_H
#include "base.h"

/* The heap made, mem_base set. false: no memory. */
bool pmem_init(void);

/* Two allocators, each site calling one by name:
   - pmem_dos_*: DOS memory, what a BASIC program can address (the BASIC heap, the data stack's
     segments, the channels' buffers);
   - pmem_priv_*: the interpreter's own buffers. On DOS32 the one heap's; on the other hosts a heap
     outside mem_base, each block with an equal zeroed reservation in it, so FRE and every Addr stay
     as one heap gave them.
   p (from the same allocator, or null) as size bytes, its first bytes kept, 16-aligned: in place
   or moved. Null: none left, p kept. */
void *pmem_dos_resize(void *p, size_t size);
void pmem_dos_free(void *p);
void *pmem_priv_resize(void *p, size_t size);
void pmem_priv_free(void *p);
/* size bytes at the bottom of the largest room, to grow in place: the BASIC heap's. Null none. */
void *pmem_bottom(size_t size);
/* p as size bytes, in place only; false: no room after it, p kept. */
bool pmem_extend(void *p, size_t size);
/* The free bytes after p: what pmem_extend can add. */
size_t pmem_after(const void *p);
/* The free bytes under below, every region's: what blocks can still take, about. */
size_t pmem_left(const void *below);
#endif
