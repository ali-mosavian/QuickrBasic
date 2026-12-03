/* The profiler: where a run spends its time, sampled.
 *
 * # How it works
 * While it is on, the platform's sampling timer (pclk_sample, each 0.1 ms or so) sets SF_PROF in
 * vm.stop and counts its periods; the next STOP check takes a sample (exec_brk). A sample weighs
 * the periods since the one before, or since the run went on (prof_resume): the timer's own count,
 * so a late wake costs nothing and no clock is read, and a long native call or a wait for a key is
 * its caller's. The innermost procedure on the call stack adds the weight to its self; each
 * procedure on the stack to its total, once however deep it recurs. Procedure 0 is the module: its
 * total is the whole.
 */
#ifndef CORE_VM_PROFILE_H
#define CORE_VM_PROFILE_H
#include "vm/exec.h"

/* A procedure's nanoseconds: in its own lines, and with its calls; seen, the sample that last
   added to its total. */
typedef struct prof_proc_t {
    uint64_t self, total;
    uint32_t seen;
} prof_proc_t;

typedef struct prof_t {
    bool         on;
    uint32_t     period;  /* the sampling timer's, ns; 0 none on this platform */
    uint32_t     samples; /* since prof_clear */
    uint64_t     ns;      /* their time */
    uint32_t     last;    /* the timer's periods at the last sample, or as the run went on */
    prof_proc_t *procs;   /* by procedure number, nprocs of them */
    uint32_t     nprocs;
} prof_t;

/* A sample of the run vm is in, the timer at periods (pclk_sampled). Out of memory: a new
   procedure's not counted. */
void prof_sample(prof_t *p, const Vm *vm, uint32_t periods);
/* The run goes on, the timer at periods: the time before not sampled. */
void prof_resume(prof_t *p, uint32_t periods);
/* No samples. */
void prof_clear(prof_t *p);
/* Procedure proc's nanoseconds, none past those counted. */
prof_proc_t prof_proc(const prof_t *p, uint32_t proc);
#endif
