#include "vm/profile.h"
#include "util/grow.h"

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

    for (uint32_t i = vm_nframes(vm); i-- > 0;) {
        const Frame *const f = &vm->frames[i];

        if (!frame_is_call(f))
            continue;

        count(p, f->call.proc, stamp, w, inner);
        inner = false;
    }

    count(p, 0, stamp, w, inner);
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

    if (p->procs)
        memset(p->procs, 0, p->nprocs * sizeof *p->procs);
}

prof_proc_t
prof_proc(const prof_t *const p, const uint32_t proc)
{
    return proc < p->nprocs ? p->procs[proc] : (prof_proc_t) {};
}
