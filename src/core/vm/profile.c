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

void
prof_sample(prof_t *const p, const Vm *const vm, const uint32_t periods)
{
    const uint32_t stamp = ++p->samples;
    const uint64_t w     = (uint64_t) (periods - p->last) * p->period; /* it wraps */
    bool           inner = true;
    p->last              = periods;
    p->ns += w;

    uint32_t callee = 0; /* the call inside the one found next, inner true none */

    if (vm->line != DLINE)
        map_add(&p->lines, vm->line, stamp, w);

    for (uint32_t i = vm_nframes(vm); i-- > 0;) {
        const Frame *const f = &vm->frames[i];

        if (!frame_is_call(f))
            continue;

        count(p, f->call.proc, stamp, w, inner);

        if (!inner)
            map_add(&p->calls, (uint64_t) f->call.proc << 32 | callee, stamp, w);

        callee = f->call.proc;
        inner  = false;
    }

    count(p, 0, stamp, w, inner);

    if (!inner)
        map_add(&p->calls, callee, stamp, w);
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
    map_clear(&p->calls);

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

bool
prof_call_next(const prof_t *const p, uint32_t *const at, uint32_t *const caller,
               uint32_t *const callee, uint64_t *const ns)
{
    uint64_t key;

    if (!map_next(&p->calls, at, &key, ns))
        return false;

    *caller = (uint32_t) (key >> 32);
    *callee = (uint32_t) key;
    return true;
}
