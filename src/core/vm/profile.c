#include "vm/profile.h"
#include "plat/pmem.h"
#include "util/grow.h"

enum : uint32_t { MAP_LEAST = 64 }; /* a map's first slots */

/* Key k's first slot in a map of cap slots. */
static uint32_t
map_home(const uint64_t k, const uint32_t cap)
{
    return (uint32_t) ((k * 0x9E3779B97F4A7C15u) >> 32) & (cap - 1);
}

/* Key k's slot in m, the empty one it would take if none. */
static prof_slot_t *
map_slot(const prof_map_t *const m, const uint64_t k)
{
    uint32_t i = map_home(k, m->cap);

    while (m->slots[i].key && m->slots[i].key != k + 1)
        i = (i + 1) & (m->cap - 1);

    return &m->slots[i];
}

/* m with twice the slots, or its first. false: no memory. */
static bool
map_grow(prof_map_t *const m)
{
    const uint32_t     cap   = m->cap ? 2 * m->cap : MAP_LEAST;
    prof_slot_t *const slots = pmem_resize(nullptr, cap * sizeof *slots);

    if (!slots)
        return false;

    memset(slots, 0, cap * sizeof *slots);
    const prof_map_t old = *m;
    *m                   = (prof_map_t) { slots, cap, old.used };

    for (uint32_t i = 0; i < old.cap; i++)
        if (old.slots[i].key)
            *map_slot(m, old.slots[i].key - 1) = old.slots[i];

    pmem_free(old.slots);
    return true;
}

/* Sample stamp's weight w added to key k's slot in m, once. Out of memory: a new key's not. */
static void
map_add(prof_map_t *const m, const uint64_t k, const uint32_t stamp, const uint64_t w)
{
    if (2 * (m->used + 1) > m->cap && !map_grow(m))
        return;

    prof_slot_t *const s = map_slot(m, k);

    if (!s->key) {
        s->key = k + 1;
        m->used++;
    }

    if (s->seen != stamp) {
        s->seen = stamp;
        s->ns += w;
    }
}

static void
map_clear(prof_map_t *const m)
{
    if (m->slots)
        memset(m->slots, 0, m->cap * sizeof *m->slots);

    m->used = 0;
}

/* Sample stamp's weight w added to procedure proc's total; its self's too when it is the
   innermost. */
static void
count(prof_t *const p, const uint32_t proc, const uint32_t stamp, const uint64_t w, const bool inner)
{
    if (!GROW(p->procs, p->nprocs, proc + 1))
        return;

    prof_proc_t *const q = &p->procs[proc];

    if (inner)
        q->self += w;

    if (q->seen != stamp) {
        q->seen = stamp;
        q->total += w;
    }
}

/* Node parent's child for proc's index slot: the empty one it would take if none. */
static uint32_t *
index_slot(const prof_t *const p, const uint32_t parent, const uint32_t proc)
{
    uint32_t i = map_home((uint64_t) parent << 32 | proc, p->index_cap);

    for (; p->index[i]; i = (i + 1) & (p->index_cap - 1)) {
        const prof_node_t *const n = &p->nodes[p->index[i] - 1];

        if (n->parent == parent && n->proc == proc)
            break;
    }

    return &p->index[i];
}

/* p's index with twice the slots, or its first, made from the nodes. false: no memory. */
static bool
index_grow(prof_t *const p)
{
    const uint32_t  cap   = p->index_cap ? 2 * p->index_cap : MAP_LEAST;
    uint32_t *const index = pmem_resize(nullptr, cap * sizeof *index);

    if (!index)
        return false;

    memset(index, 0, cap * sizeof *index);
    pmem_free(p->index);
    p->index     = index;
    p->index_cap = cap;

    for (uint32_t i = 0; i < p->nnodes; i++)
        *index_slot(p, p->nodes[i].parent, p->nodes[i].proc) = i + 1;

    return true;
}

/* Node parent's child for proc, made if new; PROF_NONE out of memory. */
static uint32_t
child(prof_t *const p, const uint32_t parent, const uint32_t proc)
{
    if (2 * (p->nnodes + 1) > p->index_cap && !index_grow(p))
        return PROF_NONE;

    uint32_t *const s = index_slot(p, parent, proc);

    if (*s)
        return *s - 1;
    if (!GROW(p->nodes, p->nodes_cap, p->nnodes + 1))
        return PROF_NONE;

    p->nodes[p->nnodes] = (prof_node_t) { .parent = parent, .proc = proc };
    *s                  = ++p->nnodes;
    return p->nnodes - 1;
}

/* The node of proc on the path from node up, PROF_NONE none. */
static uint32_t
on_path(const prof_t *const p, uint32_t node, const uint32_t proc)
{
    for (; node != PROF_NONE; node = p->nodes[node].parent)
        if (p->nodes[node].proc == proc)
            return node;

    return PROF_NONE;
}

/* Sample stamp's weight w added to the path of vm's calls, then leaf's (PROF_NONE none): each
   node's total once, the last's self. The last node, PROF_NONE out of memory. */
static uint32_t
path_add(prof_t *const p, const Vm *const vm, const uint32_t leaf, const uint32_t stamp,
         const uint64_t w)
{
    uint32_t node = child(p, PROF_NONE, 0);

    for (uint32_t i = 0; node != PROF_NONE; i++) {
        prof_node_t *const n = &p->nodes[node];

        if (n->seen != stamp) {
            n->seen = stamp;
            n->total += w;
        }

        for (; i < vm_nframes(vm) && !frame_is_call(&vm->frames[i]); i++)
            ;

        const bool     past = i >= vm_nframes(vm);
        const uint32_t proc = past ? leaf : vm->frames[i].call.proc;

        if (past && (proc == PROF_NONE || i > vm_nframes(vm))) {
            n->self += w;
            return node;
        }

        const uint32_t up = on_path(p, node, proc);

        if (up != PROF_NONE)
            p->nodes[up].recursive = true;

        node = up != PROF_NONE ? up : child(p, node, proc);
    }

    return PROF_NONE;
}

/* A call of vm's path's last, then leaf's (PROF_NONE none), counted. */
static void
called(prof_t *const p, const Vm *const vm, const uint32_t leaf)
{
    const uint32_t node = path_add(p, vm, leaf, 0, 0); /* no time: no stamp needed */

    if (node != PROF_NONE)
        p->nodes[node].calls++;
}

void
prof_enter(prof_t *const p, const Vm *const vm)
{
    called(p, vm, PROF_NONE);
}

/* A sample, the timer at periods, of vm's calls, then leaf's (PROF_NONE none). */
static void
sample(prof_t *const p, const Vm *const vm, const uint32_t periods, const uint32_t leaf)
{
    const uint32_t stamp = ++p->samples;
    const uint64_t w     = (uint64_t) (periods - p->last) * p->period; /* it wraps */
    bool           inner = true;
    p->last              = periods;
    p->ns += w;

    if (vm->line != DLINE)
        map_add(&p->lines, vm->line, stamp, w);

    if (leaf != PROF_NONE) { /* the self a native call's; a procedure's own counted */
        if (leaf < PROF_KEYWORD)
            count(p, leaf, stamp, w, true);

        inner = false;
    }

    for (uint32_t i = vm_nframes(vm); i-- > 0;)
        if (frame_is_call(&vm->frames[i])) {
            count(p, vm->frames[i].call.proc, stamp, w, inner);
            inner = false;
        }

    count(p, 0, stamp, w, inner);
    path_add(p, vm, leaf, stamp, w);
}

void
prof_sample(prof_t *const p, const Vm *const vm, const uint32_t periods)
{
    sample(p, vm, periods, PROF_NONE);
}

void
prof_call(prof_t *const p, Vm *const vm, const uint32_t leaf, const uint32_t before,
          const uint32_t after)
{
    const uint32_t to_before = before - p->last, to_after = after - p->last; /* they wrap */
    called(p, vm, leaf);

    if (!to_after) /* none, or an inner call's taken */
        return;

    if (to_before && to_before < to_after)
        sample(p, vm, before, PROF_NONE);

    sample(p, vm, after, leaf);
    vm->stop &= (uint8_t) ~SF_PROF;
}

void
prof_resume(prof_t *const p, const uint32_t periods)
{
    p->last = periods;
}

void
prof_clear(prof_t *const p)
{
    p->samples = 0;
    p->ns      = 0;
    map_clear(&p->lines);
    p->nnodes = 0;

    if (p->index)
        memset(p->index, 0, p->index_cap * sizeof *p->index);

    if (p->procs)
        memset(p->procs, 0, p->nprocs * sizeof *p->procs);
}

prof_proc_t
prof_proc(const prof_t *const p, const uint32_t proc)
{
    return proc < p->nprocs ? p->procs[proc] : (prof_proc_t) {};
}

uint64_t
prof_line(const prof_t *const p, const uint32_t line)
{
    return p->lines.cap ? map_slot(&p->lines, line)->ns : 0;
}

/* m's slots from *at on: the next used one's key and nanoseconds, *at past it; false none. */
static bool
map_next(const prof_map_t *const m, uint32_t *const at, uint64_t *const key, uint64_t *const ns)
{
    for (; *at < m->cap; ++*at)
        if (m->slots[*at].key) {
            *key = m->slots[*at].key - 1;
            *ns  = m->slots[(*at)++].ns;
            return true;
        }

    return false;
}

bool
prof_line_next(const prof_t *const p, uint32_t *const at, uint32_t *const line, uint64_t *const ns)
{
    uint64_t key;

    if (!map_next(&p->lines, at, &key, ns))
        return false;

    *line = (uint32_t) key;
    return true;
}
