/* The profiler: where a run spends its time, sampled.
 *
 * # How it works
 * While it is on, the platform's sampling timer (pclk_sample, each 0.1 ms or so) sets SF_PROF in
 * vm.stop and counts its periods; the next STOP check takes a sample (exec_brk). A sample weighs
 * the periods since the one before, or since the run went on (prof_resume): the timer's own count,
 * so a late wake costs nothing and no clock is read, and a long native call or a wait for a key is
 * its caller's. The innermost procedure on the call stack adds the weight to its self; each
 * procedure on the stack to its total, once however deep it recurs. Procedure 0 is the module: its
 * total is the whole. The running line adds it too, in a map keyed by the line, open-addressed,
 * grown at half full.
 *
 * The call stack is a path in a tree from the module down: a node by its parent and procedure,
 * found by an index of the same kind. Its self and total are the path's, so a procedure called
 * from two places has a node under each. A call of a procedure already on the path folds into
 * that procedure's node, marked recursive: a recursion's depth makes no nodes.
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

/* A map's slot: its key + 1 (0 empty), its nanoseconds, the sample that last added to them. */
typedef struct prof_slot_t {
    uint64_t key, ns;
    uint32_t seen;
} prof_slot_t;

/* Slots by key, cap of them, a power of 2. */
typedef struct prof_map_t {
    prof_slot_t *slots;
    uint32_t     cap, used;
} prof_map_t;

/* A call path's node: its parent's (PROF_NONE the module's), its procedure, and the path's
   nanoseconds: in its own lines, and with its calls; seen, the sample that last added to total. */
typedef struct prof_node_t {
    uint32_t parent, proc;
    uint64_t self, total;
    uint32_t seen;
    bool     recursive; /* a call of its procedure, deeper, folded into it */
} prof_node_t;

enum : uint32_t { PROF_NONE = UINT32_MAX };

typedef struct prof_t {
    bool         on;
    uint32_t     period;  /* the sampling timer's, ns; 0 none on this platform */
    uint32_t     samples; /* since prof_clear */
    uint64_t     ns;      /* their time */
    uint32_t     last;    /* the timer's periods at the last sample, or as the run went on */
    prof_proc_t *procs;   /* by procedure number, nprocs of them */
    uint32_t     nprocs;
    prof_map_t   lines; /* by the program line */
    prof_node_t *nodes; /* the call tree, nnodes of them, the module's first; a parent before
                           its children */
    uint32_t  nnodes, nodes_cap;
    uint32_t *index; /* a node + 1 by its parent and procedure, 0 empty; index_cap */
    uint32_t  index_cap;
} prof_t;

/* A sample of the run vm is in, the timer at periods (pclk_sampled). Out of memory: a new
   procedure, line or path not counted. */
void prof_sample(prof_t *p, const Vm *vm, uint32_t periods);
/* The run goes on, the timer at periods: the time before not sampled. */
void prof_resume(prof_t *p, uint32_t periods);
/* No samples. */
void prof_clear(prof_t *p);
/* Procedure proc's nanoseconds, none past those counted. */
prof_proc_t prof_proc(const prof_t *p, uint32_t proc);
/* Program line line's nanoseconds. */
uint64_t prof_line(const prof_t *p, uint32_t line);
/* The lines from slot *at on: the next one's program line and nanoseconds, *at past it; false
   none. */
bool prof_line_next(const prof_t *p, uint32_t *at, uint32_t *line, uint64_t *ns);

#endif
