/* Control flow: lines, jumps, GOSUB, FOR and NEXT, SUB and FUNCTION calls, ON ERROR and RESUME.
 *
 * # How it works
 * GOSUBs, events and calls are Frames on vm.frames (flow_push, flow_find_call). A FOR loop is none: its
 * limit and step are cells the compiler gave it, its NEXT jumps back to its body. A call's frame
 * is on the data stack: its arguments' addresses above vm.fp, its locals below, an array's cell
 * among them (mem/array.c); exec_run runs PCALL and PRET inline.
 *
 * A jump op holds a Jump, a GOTO a LineRef; link_resolve set both before the run. Every line's
 * code is in the cache while linked (link_start).
 *
 * An IMPORT runs a module's code once, on a MODULE frame its END past the module's lines returns
 * from (comp/import.c).
 *
 * An error goes to flow_handler: the innermost call's ON LOCAL ERROR, else the ON ERROR of the
 * running line's module, or of the nearest caller's module with one, a call's or an IMPORT's.
 * flow_trap sets ERR, ERL and RESUME's places, then longjmps into exec_run's loop at the handler.
 *
 * # Example
 *   10 FOR i = 1 TO 3     FOR pushes a FOR frame
 *   20   PRINT i
 *   30 NEXT i             steps it, jumps back to line 20 until i is past 3
 *
 * # asm structure (retired/asm32/vm/flow.asm)
 * | asm | here | |
 * |---|---|---|
 * | ex_dcode, ex_line (the direct line) | flow_dcode | MIRROR |
 * | ex_end | flow_end | MIRROR |
 * | ex_erl | flow_erl | MIRROR |
 * | ex_gsf | flow_push | D1 |
 * | ex_hnd, g_thnd | flow_handler | MIRROR |
 * | ex_trap | flow_trap | MIRROR |
 * | ex_jump | flow_jump | MIRROR |
 * | ex_nextln | flow_nextln, also NXLN's handler | MIRROR |
 * | ex_nodir | flow_nodir | MIRROR |
 * | ex_resolve | flow_place | MIRROR |
 * | ex_setcont | flow_setcont | MIRROR |
 * | ex_stmtof | flow_stmtof | MIRROR |
 * | ex_target | flow_target | MIRROR |
 * | g_lsav, LSAVSZ | none: a call's frame on the data stack | DIVERGES |
 * | ls_mov | strg_move (mem/string.c) | MOVED |
 * | op_size | flow_opsize | MIRROR |
 * | ex_line, ex_eol, ex_gosub, ex_jumpto, ex_sbase, pr_pop, err_nf, ipsave | static | MIRROR |
 * | g_pres8, g_lres | Flow (flow.h) | MIRROR |
 * | op_eol, op_goto, op_gosub, op_on, op_ret, op_err | flow_eol, flow_goto, flow_gosub, flow_on, flow_return, flow_err | MIRROR |
 * | op_for, op_nx0, op_nextv, for_find, for_in, for_mki, for_any, for_lp | flow_i_past, flow_f_past | D2 |
 * | op_jmp, op_ijf, op_fjf, op_ijt, op_fjt, op_fpop | flow_jmp, flow_i_jf, flow_f_jf, flow_i_jt, flow_f_jt, flow_fpop | MIRROR |
 * | op_pcall, op_pret | flow_pcall, flow_pret | DIVERGES: frames on the data stack |
 * | op_onerr, op_onlerr, op_resume | flow_onerr, flow_onlerr, flow_resume | MIRROR |
 * | stopchk | exec_stopchk | MOVED |
 *
 * - D1. Frames are typed records in vm.frames; the asm keeps them as words on its control stack,
 *   the parameters and locals on its save stack.
 * - D2. FOR and NEXT compile to loads, stores, a compare and a jump (comp/control.c); PAST is the
 *   compare of a step whose sign is known only when run.
 */
#include "vm/flow.h"
#include "vm/hot.h"
#include "vm/stack.h"
#include "session.h"
#include "comp/blocks.h"
#include "comp/comp.h"
#include "comp/link.h"
#include "io/channel.h"
#include "io/errmsg.h"
#include "io/repl.h"
#include "mem/alloc.h"
#include "mem/array.h"
#include "mem/program.h"
#include "mem/string.h"
#include "mem/symbols.h"
#include "num/fpmath.h"
#include "num/single.h"
#include "vm/debug.h"
#include "vm/event.h"
#include "vm/stmts.h"

/* stopchk: the STOP check at jumps, line ends, RETURN, NEXT; true: return from the handler. */
static inline bool exec_stopchk(Session *const S) { return S->vm.stop && exec_brk(S); }

const uint8_t flow_op_sizes[O_NOPS] = {
#define OP(name, h, size, fl) size,
#include "vm/ops.def"
};

const uint8_t flow_xop_sizes[X_NOPS] = {
#define XOP(name, h, size, fl) size,
#include "vm/ops.def"
};

enum {
    DCODE_SIZE = CACHE0 - DCODE, /* the direct line's room in the cache */
};

void flow_init(Session *const S) { S->flow.text = allo_carve(&S->allo, DSZ + 2); }

static inline uint8_t *cache_at(const Allo *const al, const uint32_t off)
{
    return at(al->cache + off);
}
static inline uint32_t cache_off(const Allo *const al, const uint8_t *const p)
{
    return addr_of(p) - al->cache;
}
static inline void drop_temps(Strg *const sg) { sg->tmp_used = sg->tmp_floor; }
static inline bool is_string(const Var *const v) { return (v->info & VK_MASK) == VK_STR; }
static inline bool is_array(const Var *const v) { return v->info & VI_ARR; }

/* ---- lines ---------------------------------------------------------------------------------- */

/* A line's statement map: the entries before its code, their count just before the code. */
static Stmt *stmt_map(uint8_t *const code, uint32_t *const count)
{
    *count = rd32(addr_of(code) - 4);
    return (Stmt *)(code - 4 - *count * sizeof(Stmt));
}

uint8_t *flow_dcode(Session *const S)
{
    Addr stream = S->allo.cache + DCODE;
    S->link.lim = stream + DCODE_SIZE;

    if (!link_xlate(&S->comp, &stream) || !link_texts(&S->comp))
        repl_error(S, E_OM);

    S->link.nmiss = 0;
    link_resolve(&S->comp, DLINE, S->link.code - S->allo.cache);
    link_check(&S->comp);
    return at(S->link.code);
}

/* The direct line compiled on its own. Cold: off the hot path. */
[[gnu::cold, gnu::noinline]]
static uint8_t *direct_compiled(Session *const S)
{
    comp_line(&S->comp);
    return flow_dcode(S);
}

void flow_nextln(Session *const S)
{
    uint8_t *const code = flow_next_code(&S->vm, &S->strg, &S->prog, &S->allo);

    if (code) {
        S->vm.ip = code;
        return;
    }

    drop_temps(&S->strg);
    const uint32_t next = S->vm.line + le_get32(&prog_line(&S->prog, S->vm.line)->len);

    if (!le_get32(&prog_line(&S->prog, next)->len)) {
        S->vm.ip = cache_at(&S->allo, 0); /* CONT ends again */
        stmt_end(S);
    }

    S->vm.line = next;
    const Line *const ln = prog_line(&S->prog, next); /* len 0: the direct line, compiled */
    S->vm.ip = le_get32(&ln->len) ? cache_at(&S->allo, le_get32(&ln->code)) : direct_compiled(S);
}

void flow_jump(Session *const S, const uint32_t line)
{
    drop_temps(&S->strg);

    if (!S->link.linked)
        link_start(&S->comp);

    S->link.cursor = line;
    S->vm.line = line;
    const Line *const ln = prog_line(&S->prog, line); /* len 0: the direct line, compiled */
    S->vm.ip = le_get32(&ln->len) ? cache_at(&S->allo, le_get32(&ln->code)) : direct_compiled(S);
}

uint32_t flow_target(Vm *const vm)
{
    const uint32_t line = le_get32(&lref_at(vm->ip)->line);
    vm->ip += sizeof(LineRef);
    return line;
}

uint8_t *flow_place(const Allo *const al, const Place p) { return cache_at(al, p.code); }

Place flow_here(const Vm *const vm, const Allo *const al)
{
    return (Place){vm->line, cache_off(al, vm->ip)};
}

static void go_to(Vm *const vm, const Allo *const al, const Place p)
{
    vm->line = p.line;
    vm->ip = flow_place(al, p);
}

/* ---- frames --------------------------------------------------------------------------------- */

/* Room for one more frame: false, no memory. The frames may move. */
static bool frame_room(Session *const S)
{
    return S->vm.ftop < S->vm.fend || stack_frames(S, vm_nframes(&S->vm) + 1);
}

Frame *flow_push(Session *const S, const FrameKind kind)
{
    if (!frame_room(S))
        fault_error(&S->fault, E_OS);

    Frame *const fr = S->vm.ftop++;
    *fr = (Frame){.kind = kind, .ret = place_mk(flow_here(&S->vm, &S->allo))};

    return fr;
}

void flow_drop_calls(Session *const S)
{
    S->vm.sp = S->vm.rsp;
    S->vm.ftop = S->vm.frames;
    S->vm.fp = 0;
    stack_reset(S);
    arry_unwound(&S->arry);
}

static Frame *top_frame(Vm *const vm) { return vm->ftop > vm->frames ? vm->ftop - 1 : nullptr; }

/* Drop f and the frames above it. */
static void pop_to(Vm *const vm, const Frame *const f) { vm->ftop = vm->frames + (f - vm->frames); }

Frame *flow_find_call(Vm *const vm)
{
    for (uint32_t i = vm_nframes(vm); i-- > 0;)
        if (frame_is_call(&vm->frames[i]))
            return &vm->frames[i];

    return nullptr;
}

/* ---- GOTO, GOSUB, ON ------------------------------------------------------------------------ */

void flow_goto(Session *const S)
{
    if (exec_stopchk(S))
        return;

    flow_jump(S, flow_target(&S->vm));
}

void flow_gosub(Session *const S)
{
    if (exec_stopchk(S))
        return;

    const uint32_t line = flow_target(&S->vm);
    flow_push(S, FRAME_GOSUB);
    flow_jump(S, line);
}

/* RETURN. */
void flow_return(Session *const S)
{
    if (exec_stopchk(S))
        return;

    Frame *const f = top_frame(&S->vm);

    if (!f || (f->kind != FRAME_GOSUB && f->kind != FRAME_EVENT))
        repl_error(S, E_RG);
    if (f->kind == FRAME_EVENT)
        evnt_return(&S->evnt, &S->vm, f->event);
    if (f->kind == FRAME_EVENT && f->held)
        arry_unhold(&S->arry);

    pop_to(&S->vm, f);
    drop_temps(&S->strg);
    go_to(&S->vm, &S->allo, place_get(&f->ret));
}

/* IMPORT's run of module's code, its first line's: once a run. */
void flow_import(Session *const S)
{
    if (exec_stopchk(S))
        return;

    const uint32_t module = load32(S->vm.ip), line = load32(S->vm.ip + 4);
    S->vm.ip += 8;
    ModuMod *const m = modu_mod(&S->modu, module);

    if (m->ran)
        return;

    m->ran = true;
    flow_push(S, FRAME_MODULE);
    flow_jump(S, line);
}

/* The innermost module run's frame, nullptr none. */
static Frame *find_module(Vm *const vm)
{
    for (uint32_t i = vm_nframes(vm); i-- > 0;)
        if (vm->frames[i].kind == FRAME_MODULE)
            return &vm->frames[i];

    return nullptr;
}

/* The END past a module's lines: back to the IMPORT that ran them, its GOSUBs dropped; none, END. */
void flow_modend(Session *const S)
{
    const Frame *const f = find_module(&S->vm);

    if (!f) {
        stmt_end(S);
        return;
    }

    pop_to(&S->vm, f);
    drop_temps(&S->strg);
    go_to(&S->vm, &S->allo, place_get(&f->ret));
}

/* ON k GOTO/GOSUB: k counts from 1; 0 or past the list falls through. */
void flow_on(Session *const S)
{
    if (exec_stopchk(S))
        return;

    const uint8_t k = (uint8_t)exec_popi(&S->vm) - 1; /* 0 wraps past any count */
    const uint8_t kind = exec_u8(&S->vm);
    const uint8_t count = kind & ON_COUNT;
    const uint8_t *const lines = S->vm.ip;
    S->vm.ip += count * sizeof(LineRef);

    if (k >= count)
        return;

    const uint32_t line = le_get32(&lref_at(lines + k * sizeof(LineRef))->line);

    if (kind & ON_GOSUB)
        flow_push(S, FRAME_GOSUB);

    flow_jump(S, line);
}

void flow_eol(Session *const S)
{
    if (exec_stopchk(S))
        return;

    flow_nextln(S);
}

/* ---- jumps ---------------------------------------------------------------------------------- */

/* The Jump operand at vm->ip taken. A direct line's block jump has none: Syntax error. The stop
   check is the caller's. */
static void take_jump(Vm *const vm, Strg *const sg, const Allo *const al, Fault *const f)
{
    uint8_t *const code = flow_jump_code(vm, sg, al, vm->ip);

    if (!code)
        fault_error(f, E_SN);

    vm->ip = code;
}

static void skip_jump(Vm *const vm) { vm->ip += sizeof(Jump); }

/* JMP: a block's jump, and FOR's skip. */
void flow_jmp(Session *const S)
{
    if (!exec_stopchk(S))
        take_jump(&S->vm, &S->strg, &S->allo, &S->fault);
}

/* A SINGLE is true unless +0 or -0. */
static bool sngl_true(const Cell c) { return c.u & ~SNGL_SIGN; }

static void branch(Session *const S, const bool taken)
{
    if (taken)
        take_jump(&S->vm, &S->strg, &S->allo, &S->fault);
    else
        skip_jump(&S->vm);
}

/* The stop check comes before the pop: a stop runs the op again. */
void flow_i_jf(Session *const S)
{
    if (!exec_stopchk(S))
        branch(S, !exec_popi(&S->vm));
}
void flow_f_jf(Session *const S)
{
    if (!exec_stopchk(S))
        branch(S, !sngl_true(exec_pop(&S->vm)));
}
void flow_i_jt(Session *const S)
{
    if (!exec_stopchk(S))
        branch(S, exec_popi(&S->vm));
}
void flow_f_jt(Session *const S)
{
    if (!exec_stopchk(S))
        branch(S, sngl_true(exec_pop(&S->vm)));
}

/* ---- FOR / NEXT ----------------------------------------------------------------------------- */

typedef Status Stepper(const uint8_t *op, Addr base, bool up, bool *back);

/* I.NEXT.UP, I.NEXT.DN, I.COUNT.UP, I.COUNT.DN (comp/fuse.c): the counter stepped, back to the
   body unless past. The stop check comes first: a stop runs the op again, not stepped twice. */
static void next(Session *const S, const Addr base, const bool up, Stepper *const step)
{
    if (exec_stopchk(S))
        return;

    const uint8_t *const op = S->vm.ip - 1;
    bool back;
    fault_check(&S->fault, step(op, base, up, &back));
    S->vm.ip = (uint8_t *)op + NEXT_SIZE - sizeof(Jump);
    branch(S, back);
}

/* E.NEXT (qr/qcg.c): hot_e_next, then back to the body unless past. */
void flow_e_next(Session *const S)
{
    if (exec_stopchk(S))
        return;

    const uint8_t *const op = S->vm.ip - 1;
    const bool back = hot_e_next(op, S->vm.fp);
    S->vm.ip = (uint8_t *)op + E_NEXT_SIZE - sizeof(Jump);
    branch(S, back);
}

void flow_i_next_up(Session *const S) { next(S, 0, true, hot_next); }
void flow_i_next_dn(Session *const S) { next(S, 0, false, hot_next); }
void flow_i_next_up_l(Session *const S) { next(S, S->vm.fp, true, hot_next); }
void flow_i_next_dn_l(Session *const S) { next(S, S->vm.fp, false, hot_next); }
void flow_i_count_up(Session *const S) { next(S, 0, true, hot_count_next); }
void flow_i_count_dn(Session *const S) { next(S, 0, false, hot_count_next); }
void flow_i_count_up_l(Session *const S) { next(S, S->vm.fp, true, hot_count_next); }
void flow_i_count_dn_l(Session *const S) { next(S, S->vm.fp, false, hot_count_next); }

/* X.I.COUNT k ( n lim step -- go n' ): I.COUNT's of cells it cannot name, a generator's refs, or
   of a step whose sign is known only when run (k COUNT_BY). */
void flow_i_count(Session *const S)
{
    Vm *const v = &S->vm;
    const uint8_t k = exec_u8(v);
    const uint32_t step = exec_pop(v).u;
    const uint32_t lim = exec_pop(v).u;
    uint32_t n = exec_pop(v).u;
    const bool up = k == COUNT_BY ? !(step >> 31) : k == COUNT_UP;
    exec_pushi(v, hot_counted(&n, lim, step, up) ? -1 : 0);
    exec_pushi(v, (int32_t)n);
}

/* I.JFC ... (comp/fuse.c): an INT compare, then JF's jump unless it is true. */
#define X(name, src)                                                                               \
    void flow_##name(Session *const S)                                                             \
    {                                                                                              \
        if (exec_stopchk(S))                                                                       \
            return;                                                                                \
                                                                                                   \
        Regs r = {S->vm.ip, S->vm.sp, S->vm.fp};                                                   \
        const bool yes = hot_jfc(&r, src);                                                         \
        S->vm.ip = r.ip;                                                                           \
        S->vm.sp = r.sp;                                                                           \
        branch(S, !yes);                                                                           \
    }
HOT_JFCS(X)
#undef X

/* L.JFC ...: I.JFC's of LONGs. */
#define X(name, src)                                                                               \
    void flow_##name(Session *const S)                                                             \
    {                                                                                              \
        if (exec_stopchk(S))                                                                       \
            return;                                                                                \
                                                                                                   \
        Regs r = {S->vm.ip, S->vm.sp, S->vm.fp};                                                   \
        const bool yes = hot_ljfc(&r, src);                                                        \
        S->vm.ip = r.ip;                                                                           \
        S->vm.sp = r.sp;                                                                           \
        branch(S, !yes);                                                                           \
    }
HOT_LJFCS(X)
#undef X

/* Is x past limit, counting by step: INTs, or SINGLEs' bits? */
static bool past_limit(const bool ints, const uint32_t x, const uint32_t limit, const uint32_t step)
{
    const bool down = step >> 31;

    if (ints)
        return down ? (int32_t)x<(int32_t)limit : (int32_t)x>(int32_t) limit;

    const int c = sngl_cmp(x, limit);
    return down ? c < 0 : c > 0;
}

/* PAST ( x limit step -- flag ): a loop whose step's sign is known only when run; -1 when x is
   past limit. */
static void past(Vm *const vm, const bool ints)
{
    const uint32_t step = exec_pop(vm).u;
    const uint32_t limit = exec_pop(vm).u;
    DCell *const x = vm->sp;
    cell_set_i(x, past_limit(ints, cell_u(x), limit, step) ? -1 : 0);
}
void flow_i_past(Session *const S) { past(&S->vm, true); }
void flow_f_past(Session *const S) { past(&S->vm, false); }

/* D.PAST ( x limit step -- flag ): PAST's of DOUBLEs. */
void flow_d_past(Session *const S)
{
    const double step = exec_popd(&S->vm);
    const double limit = exec_popd(&S->vm);
    DCell *const x = S->vm.sp;
    cell_set_i(x, (step < 0 ? cell_d(x) < limit : cell_d(x) > limit) ? -1 : 0);
}

/* ---- SUB and FUNCTION ----------------------------------------------------------------------- */

/* A call's frame on the data stack: each argument a value cell, then its ref cell above it (the
   address its parameter is: a scalar's cell, an array's ArrSlot, a record's data); vm.fp the last
   argument's ref cell, the locals' cells below it (a local array's its ArrSlot). */

/* A call of proc: the frame at its npar arguments on the data stack, its n locals' cells below it
   zeroed, its frame pushed returning to ret; vm->ip then its body's code. */
static void call_into(
    Session *const S,
    const uint32_t proc,
    const uint32_t n,
    const uint16_t npar,
    const Place ret
)
{
    Vm *const vm = &S->vm;
    DCell *back = nullptr;
    const uint32_t seg = vm->stak.cur;

    if (vm->sp < vm->stklim || (uint32_t)(vm->sp - vm->stklim) < n) { /* a segment of its own */
        back = vm->sp + 2 * npar;

        if (!stack_call(S, npar, n))
            repl_error(S, E_OS);
    }

    if (!frame_room(S))
        repl_error(S, E_OS);

    const Addr caller = vm->fp;
    vm->fp = addr_of(vm->sp);
    vm->sp -= n;
    memset(vm->sp, 0, n * sizeof(Cell));
    *vm->ftop++ = (Frame){
        .kind = back ? FRAME_CALL_X : FRAME_CALL,
        .ret = place_mk(ret),
        .call = {
            .proc = le_mk32(proc),
            .temp_floor = le_mk32(S->strg.tmp_floor),
            .stack = le_mk32(addr_of(vm->sp)),
            .fp = le_mk32(vm->fp),
            .npar = le_mk16(npar),
            .caller = le_mk32(caller),
            .back = le_mk32(back ? addr_of(back) : 0),
            .seg = le_mk32(seg),
        },
    };

    S->strg.tmp_floor = S->strg.tmp_used;
}

/* PCALL proc n body: the frame at the arguments on the data stack, its n locals' cells below it
   zeroed, its frame pushed, into the body. */
void flow_pcall(Session *const S)
{
    if (exec_stopchk(S)) /* before the arguments are taken */
        return;

    Vm *const vm = &S->vm;
    uint8_t *const op = vm->ip - 1;
    const Place ret = {vm->line, cache_off(&S->allo, op + PCALL_SIZE)};

    call_into(S, load32(op + PCALL_PROC), load32(op + PCALL_CELLS), load16(op + PCALL_NPAR), ret);
    vm->ip = op + PCALL_JUMP;
    take_jump(vm, &S->strg, &S->allo, &S->fault);
}

void flow_call(Session *const S, const uint32_t proc, const uint32_t line, uint8_t *const code)
{
    Vm *const vm = &S->vm;
    const Proc *const p = blok_proc(&S->blok, proc);
    call_into(S, proc, p->nframe, p->npar, (Place){vm->line, cache_off(&S->allo, vm->ip)});

    vm->line = line;
    vm->ip = code;
}

/* End call f, the innermost, and drop the frames above it: its local arrays on the heap freed
   (CALL_X's), its frame popped, its arguments with it. */
static void end_call(Session *const S, const Frame *const f)
{
    Vm *const vm = &S->vm;
    Symb *const sy = &S->symb;
    Arry *const ar = &S->arry;
    const Call c = f->call;
    const bool x = f->kind == FRAME_CALL_X;

    if (x && c.heap) {
        for (uint32_t id = symb_first_local(sy, le_get32(&c.proc)); id; id = le_get32(&symb_varx(sy, id)->nloc)) {
            const Var *const v = symb_var(sy, id);

            if (!symb_is_local(sy, id))
                continue;

            const Addr cell = loc_frame_at(symb_loc(sy, id), le_get32(&c.fp));

            if (is_array(v)) {
                ArrSlot *const s = (ArrSlot *)at(cell);
                arry_kill(ar, le_get32(&s->hdr)); /* a frame's goes with the frame */
                s->hdr = le_mk32(0);
            } else {
                arry_kill_recs(ar, cell, 1, le_get32(&v->type)); /* a record's fields' */
            }
        }

        arry_sweep(ar);
    }

    pop_to(vm, f);
    vm->sp = (DCell *)at(
        x && le_get32(&c.back) ? le_get32(&c.back)
                               : le_get32(&c.fp) + 2 * le_get16(&c.npar) * (uint32_t)sizeof(DCell)
    );
    vm->fp = le_get32(&c.caller);
    drop_temps(&S->strg); /* the callee's */
    S->strg.tmp_floor = le_get32(&c.temp_floor);

    if (x && le_get32(&c.back))
        stack_back(S, le_get32(&c.seg), 1);
}

/* PRET: return from the call, a FUNCTION's result pushed. */
void flow_pret(Session *const S)
{
    if (exec_stopchk(S))
        return;

    const Frame *const f = flow_find_call(&S->vm);

    if (!f)
        repl_error(S, E_RG);

    const Proc *const p = blok_proc(&S->blok, le_get32(&f->call.proc));
    const bool fn = p->result; /* a record result is in the caller's place already */
    const bool text = fn && is_string(symb_var(&S->symb, p->result));
    Cell result = {};

    if (fn) { /* out of its frame before the frame goes */
        const Addr cell = symb_at(&S->symb, le_get32(&f->call.fp), p->result);

        if (text)
            strg_move(&S->strg, cell, S->flow.text);
        else
            result = load_cell(at(cell));
    }

    const Place back = place_get(&f->ret);
    end_call(S, f);
    go_to(&S->vm, &S->allo, back);

    if (!fn)
        return;

    if (!text) {
        exec_push(&S->vm, result);
        return;
    }

    if (S->strg.tmp_used >= DSZ * NTMP)
        repl_error(S, E_ST);

    const Addr t = S->strg.tmp + S->strg.tmp_used;
    S->strg.tmp_used += DSZ;
    strg_move(&S->strg, S->flow.text, t);
    exec_pusha(&S->vm, t);
}

void flow_pret_fv(Session *const S) { flow_pret(S); }
void flow_pret_fl(Session *const S) { flow_pret(S); }
void flow_pret_x(Session *const S) { flow_pret(S); }

/* ---- ON ERROR / RESUME ---------------------------------------------------------------------- */

/* ON [LOCAL] ERROR GOTO's line, 0 for GOTO 0. */
static uint32_t handler_line(Vm *const vm)
{
    if (le_get16(&lref_at(vm->ip)->num))
        return flow_target(vm);

    vm->ip += sizeof(LineRef);
    return 0;
}

/* The module line is in: its ON ERROR handler's. */
static uint32_t *module_handler(Session *const S, const uint32_t line)
{
    return &modu_mod(&S->modu, modu_of(&S->modu, le_get16(&prog_line(&S->prog, line)->file)))
                ->handler;
}

/* ON ERROR GOTO: the running line's module's handler. GOTO 0 inside the handler raises the error
   being handled. */
void flow_onerr(Session *const S)
{
    const uint32_t h = *module_handler(S, S->vm.line) = handler_line(&S->vm);

    if (!h && S->vm.err.active) {
        S->vm.err.user = S->vm.err.code;
        repl_error(S, E_USR);
    }
}

/* ON LOCAL ERROR GOTO: the running procedure's handler; in the module, ON ERROR's. */
void flow_onlerr(Session *const S)
{
    Frame *const f = flow_find_call(&S->vm);

    if (f)
        f->call.on_error = le_mk32(handler_line(&S->vm));
    else
        flow_onerr(S);
}

/* A call's frame or a module run's: a caller's place below it. */
static bool frame_is_caller(const Frame *const f)
{
    return frame_is_call(f) || f->kind == FRAME_MODULE;
}

/* Each call and module run from frame index on returned, as if the error were at its caller. */
static void unwind_to(Session *const S, const uint32_t index)
{
    for (uint32_t i = vm_nframes(&S->vm); i-- > index;) { /* by index: the frames move */
        const Frame *const f = &S->vm.frames[i];

        if (!frame_is_caller(f))
            continue;

        const Place back = place_get(&f->ret);

        if (frame_is_call(f))
            end_call(S, f);
        else
            pop_to(&S->vm, f);

        go_to(&S->vm, &S->allo, back); /* the error is now at the call */
        S->vm.opip = --S->vm.ip;
    }
}

uint32_t flow_handler(Session *const S)
{
    const uint32_t n = vm_nframes(&S->vm);
    uint32_t h = n;

    for (uint32_t i = h; i-- > 0 && h == n;)
        if (frame_is_call(&S->vm.frames[i]) && le_get32(&S->vm.frames[i].call.on_error))
            h = i;
    if (h != n) {
        unwind_to(S, h + 1);
        return le_get32(&S->vm.frames[h].call.on_error);
    }

    uint32_t line = S->vm.line, i = n; /* the running line's module, then each caller's */

    while (!*module_handler(S, line)) {
        while (i-- > 0 && !frame_is_caller(&S->vm.frames[i]))
            ;

        if (i == UINT32_MAX)
            return 0;

        line = le_get32(&S->vm.frames[i].ret.line);
    }

    unwind_to(S, i);
    return *module_handler(S, S->vm.line);
}

/* The data stack as the running procedure's body started, or the module's. */
DCell *flow_stack_base(Vm *const vm)
{
    const Frame *const f = flow_find_call(vm);
    return f ? (DCell *)at(le_get32(&f->call.stack)) : vm->rsp;
}

void flow_trap(Session *const S, const uint8_t code, const uint32_t handler)
{
    S->vm.err.code = code == E_USR ? S->vm.err.user : emsg_errnum[code];
    S->vm.err.active = true;
    S->vm.err.line = flow_erl(&S->prog, S->vm.line);
    uint32_t left;
    const Stmt *const s = flow_stmtof(&S->prog, &S->allo, S->vm.line, S->vm.opip, &left);
    const uint32_t base =
        le_get32(&prog_line(&S->prog, S->vm.line)->code); /* the map's offsets are from it */
    S->vm.err.failed = (Place){S->vm.line, base + le_get32(&s->code)};

    S->vm.err.next = (Place){S->vm.line, left > 1 ? base + le_get32(&s[1].code) : LINE_END};

    chnl_clear(&S->chnl);
    S->vm.sp = flow_stack_base(&S->vm);
    arry_unwound(&S->arry);
    flow_jump(S, handler);

    if (S->vm.running)
        longjmp(S->vm.loop, 1);

    exec_run(S);
}

uint16_t flow_erl(Prog *const pg, const uint32_t line)
{
    uint16_t erl = 0;

    for (uint32_t l = PROGBASE; l <= line && le_get32(&prog_line(pg, l)->len);

         l += le_get32(&prog_line(pg, l)->len))
        if (le_get16(&prog_line(pg, l)->num) != NONUM)
            erl = le_get16(&prog_line(pg, l)->num);
    return erl;
}

Stmt *flow_stmtof(
    const Prog *const pg,
    const Allo *const al,
    const uint32_t line,
    const uint8_t *const code,
    uint32_t *const left
)
{
    uint8_t *const base = cache_at(al, le_get32(&prog_line(pg, line)->code));
    const uint32_t off = (uint32_t)(code - base);
    Stmt *s = stmt_map(base, left);

    for (; *left > 1 && le_get32(&s[1].code) <= off; s++)
        (*left)--;

    return s;
}

/* RESUME, RESUME NEXT, RESUME line. */
void flow_resume(Session *const S)
{
    if (exec_stopchk(S))
        return;
    if (!S->vm.err.active) {
        fault_qberr(&S->fault, QB_RESUME_NO_ERROR);
    }

    S->vm.err.active = false;
    S->vm.err.code = 0;
    S->vm.sp = flow_stack_base(&S->vm);
    arry_unwound(&S->arry);
    const ResumeMode mode = exec_u8(&S->vm);

    if (mode == RESUME_LINE) {
        flow_jump(S, flow_target(&S->vm));
        return;
    }

    const Place p = mode == RESUME_NEXT ? S->vm.err.next : S->vm.err.failed;
    drop_temps(&S->strg);
    S->vm.line = p.line;

    if (p.code == LINE_END)
        flow_nextln(S);
    else
        S->vm.ip = flow_place(&S->allo, p);
}

/* A compile error, raised when its statement runs. */
void flow_err(Session *const S) { repl_error(S, ((const ErrOp *)S->vm.opip)->code); }

/* ---- the rest ------------------------------------------------------------------------------- */

void flow_setcont(Vm *const vm, const Allo *const al)
{
    if (vm->line != DLINE)
        vm->cont = flow_here(vm, al);
}

void flow_end(Session *const S)
{
    if (S->dbug.probing)
        dbug_done(S);

    fault_check(&S->fault, chnl_closeall(&S->chnl));
    natv_stop(&S->natv);
    flow_drop_calls(S);
    repl_ready(S);
}

void flow_nodir(Session *const S)
{
    if (S->vm.line == DLINE)
        repl_error(S, E_ID);
}
