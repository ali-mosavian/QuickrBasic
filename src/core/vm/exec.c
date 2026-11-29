/* The executor: the dispatch loop, the STOP check, array, record and parameter access, the
 * string ops, CALL.
 *
 * # How it works
 * exec_run reads the op at vm.ip, keeps its place in vm.opip and calls its handler through a table
 * built from ops.def (exec.h). exec_until runs ops to an end address. exec_brk is the STOP check:
 * it counts ticks, runs an event, or raises BREAK.
 *
 * An array element is found by exec_elem1 (one subscript) or exec_elem (n subscripts), straight
 * from its header when it counts from 0 and the subscript is in range. A record is made, zeroed,
 * at its first use (exec_record). A parameter's cell is its argument's.
 *
 * K handlers (ops.def) are called by CALL through a second table.
 *
 * # Example
 *   A(3) = 7      pushes the value, then I_ST_A1 stores it at A's element 3
 *
 * # asm structure (retired/asm32/vm/exec.asm)
 * | asm | here | |
 * |---|---|---|
 * | ex_lp | exec_run | MIRROR |
 * | ex_brk | exec_brk | MIRROR |
 * | arr_r1, arr_pn | exec_elem1, exec_elem | MIRROR |
 * | rec_get | exec_record | MIRROR |
 * | int_div | exec_idiv | MIRROR |
 * | g_ops, g_calls | ops, calls (tables from ops.def) | MIRROR |
 * | g_bflt | operands.c's tables | MOVED |
 * | g_fntab | funcs.c's fn1 table | MOVED |
 * | op_call | exec_call | MIRROR |
 * | op_sldt | exec_s_ld_txt | MIRROR |
 * | op_raddr, op_raddra, op_pref, op_vaddr, op_vld, op_vst | exec_r_addr, exec_ra_addr, exec_p_ref, exec_v_addr, exec_v_ld, exec_v_st | MIRROR |
 * | op_flld, op_flst, op_ichk16, op_sfld, op_sfst, op_rcopy | exec_fl_ld, exec_fl_st, exec_i_chk16, exec_sf_ld, exec_sf_st, exec_r_copy | MIRROR |
 * | (none) | exec_i_chk8, exec_n_ld_a, exec_n_st_a, exec_p_refn, exec_v_ref | NEW |
 * | op_ilda1, op_flda1, op_slda1, op_lda, op_slda | exec_i_ld_a1, exec_f_ld_a1, exec_s_ld_a1, exec_i_ld_a, exec_s_ld_a | MIRROR |
 * | op_sstv, op_ista1, op_fsta1, op_ssta1, op_istan, op_fstan, op_sstan | exec_s_st_v, exec_i_st_a1, exec_f_st_a1, exec_s_st_a1, exec_i_st_a, exec_f_st_a, exec_s_st_a | MIRROR |
 * | ex_cmpt | static | MIRROR |
 * | op_scmp, op_sif, op_scat | exec_s_cmp, exec_s_if, exec_s_cat | MIRROR |
 * | g_stkb, STKTOP | vm.stak's first segment, from the heap's top (vm/stack.c) | D1 |
 *
 * - D1. The data stack is segments from the heap's top, grown as calls nest; the asm's is a fixed
 *   buffer.
 */
#include "vm/exec.h"
#include "session.h"
#include "comp/link.h"
#include "io/file.h"
#include "io/repl.h"
#include "mem/alloc.h"
#include "mem/array.h"
#include "mem/copy.h"
#include "mem/string.h"
#include "mem/symbols.h"
#include "mem/program.h"
#include "num/double.h"
#include "num/fpmath.h"
#include "plat/pclk.h"
#include "plat/pkey.h"
#include "vm/debug.h"
#include "vm/event.h"
#include "vm/flow.h"
#include "vm/hot.h"
#include "vm/stack.h"
#include "vm/stmts.h"

#define OP(name, h, size, fl) void h(Session *S);
#include "vm/ops.def"
#define XOP(name, h, size, fl) void h(Session *S);
#include "vm/ops.def"
#define K(name, h) void h(Session *S);
#include "vm/ops.def"

typedef void Handler(Session *S);

static Handler *const ops[O_NOPS] = {
#define OP(name, h, size, fl) h,
#include "vm/ops.def"
};

static const uint8_t flags[O_NOPS] = {
#define OP(name, h, size, fl) fl,
#include "vm/ops.def"
};

static Handler *const xops[X_NOPS] = {
#define XOP(name, h, size, fl) h,
#include "vm/ops.def"
};

static const uint8_t xflags[X_NOPS] = {
#define XOP(name, h, size, fl) fl,
#include "vm/ops.def"
};

static Handler *const calls[K_N] = {
#define K(name, h) h,
#include "vm/ops.def"
};

uint8_t exec_flags(const uint8_t op) { return flags[op]; }

uint8_t exec_opflags(const uint8_t *const op)
{
    return op[0] == O_X ? xflags[op[1]] : flags[op[0]];
}

/* X: the X op its byte names. */
void exec_x(Session *const S) { xops[exec_u8(&S->vm)](S); }

void exec_until(Session *const S, const uint8_t *const end)
{
    Vm *const v = &S->vm;

    while (v->ip != end) {
        v->opip = v->ip;
        exec_counted(v, v->ip);
        ops[*v->ip++](S);
    }
}

void exec_init(Session *const S)
{
    stack_init(S);
    pkey_init(&S->vm.stop, SF_TICK);
    pclk_init(&S->vm.stop, SF_TICK);
}

/* The header of the 1-D array an X.A1 op's cell operand names: in the frame (X.A1F), or its slot's
   (0: none yet). */
static inline Addr hdr1(const uint8_t *const cell, const Addr fp, const bool frame)
{
    if (frame)
        return fp + load32(cell);

    return le_get32(&((const ArrSlot *)at(loc_at((Loc){(int32_t)load32(cell)}, fp)))->hdr);
}

/* Element sub of the 1-D array at hdr, size bytes each, to *e; false: no header, it does not count
   from 0 (fast 0: not 1-D either), or sub is out of its range, for arry_ref. */
static inline bool elem1_fast(
    const Addr hdr,
    const int32_t sub,
    const uint32_t size,
    const bool frame,
    Addr *const e
)
{
    if (!frame && !hdr)
        return false;

    const ArrayHdr *const a = (const ArrayHdr *)at(hdr);

    if ((uint32_t)sub >= le_get32(&a->fast))
        return false;

    *e = (frame ? hdr + ARRY_FRAME_HDR1 : le_get32(&a->data)) + (uint32_t)sub * size;
    return true;
}

/* The element of a at the n subscripts on the stack at sp (the last on top), each in range: its
   index; false: not so, for arry_ref. */
static inline bool elem_index(
    const ArrayHdr *const a,
    const DCell *const sp,
    const uint8_t n,
    uint32_t *const idx
)
{
    if (n == 1 && le_get32(&a->fast)) { /* a 1-D from 0: fast its count, a list's its length (mem/array.c) */
        *idx = cell_u(sp);
        return (uint32_t)cell_i(sp) < le_get32(&a->fast);
    }

    if (a->dims != n)
        return false;

    uint32_t k = 0;

    for (uint8_t i = n; i-- > 0;) {
        const uint32_t r = (uint32_t)cell_i(&sp[n - 1 - i]) - le_get32(&a->count[n + i]);

        if (r >= le_get32(&a->count[i]))
            return false;

        k = k * le_get32(&a->count[i]) + r;
    }

    *idx = k;
    return true;
}

/* FE.ADDR ( a s.. -- e ) of a record's array field, made, each subscript in range; false: the
   handler's. */
static inline bool fe_addr(Regs *const r)
{
    const uint8_t n = r->ip[5];
    const ArrSlot *const s = (const ArrSlot *)at(cell_a(&r->sp[n]) + load32(r->ip + 1));
    uint32_t idx;

    if (!le_get32(&s->hdr) || !elem_index((const ArrayHdr *)at(le_get32(&s->hdr)), r->sp, n, &idx))
        return false;

    r->sp += n;
    cell_set_a(
        r->sp,
        le_get32(&((const ArrayHdr *)at(le_get32(&s->hdr)))->data) + idx * load32(r->ip + 6)
    );
    r->ip += 10;
    return true;
}

/* FX.IDX ( a s -- e ) of a fixed array field, ours, s in range; false: out of it. */
static inline bool fx_idx(Regs *const r)
{
    const uint32_t k = (uint32_t)cell_i(r->sp) - load32(r->ip + 5); /* past count when under lb */

    if (k >= load32(r->ip + 9))
        return false;

    r->sp++;
    cell_set_a(r->sp, cell_a(r->sp) + load32(r->ip + 1) + k * load32(r->ip + 13));
    r->ip += 17;
    return true;
}

/* X.LD.A1 ( sub -- x ) in range; false: the handler's. */
static inline bool ld_a1(Regs *const r, const Addr fp, const bool frame)
{
    Addr e;

    if (!elem1_fast(hdr1(r->ip + 1 + VID, fp, frame), cell_i(r->sp), VS, frame, &e))
        return false;

    r->ip += 1 + VID + VCELL;
    cell_set_a(r->sp, rd32(e));
    return true;
}

/* X.ST.A1 ( sub x -- ) in range; false: the handler's. */
static inline bool st_a1(Regs *const r, const Addr fp, const bool frame)
{
    Addr e;

    if (!elem1_fast(hdr1(r->ip + 1 + VID, fp, frame), cell_i(&r->sp[1]), VS, frame, &e))
        return false;

    r->ip += 1 + VID + VCELL;
    wr32(e, cell_u(r->sp));
    r->sp += 2;
    return true;
}

/* RA.ADDR ( sub -- a ) of a 1-D record array from 0, in range; false: the handler's. */
static inline bool ra_addr1(Regs *const r)
{
    const ArrSlot *const s =
        (const ArrSlot *)at(loc_at((Loc){(int32_t)load32(r->ip + 1 + VID)}, r->fp));

    if (!le_get32(&s->hdr) || r->ip[1 + VID + VCELL] != 1)
        return false;

    const ArrayHdr *const a = (const ArrayHdr *)at(le_get32(&s->hdr));

    if ((uint32_t)cell_i(r->sp) >= le_get32(&a->fast))
        return false;

    cell_set_a(r->sp, le_get32(&a->data) + (uint32_t)cell_i(r->sp) * le_get32(&a->size));
    r->ip += 2 + VID + VCELL;
    return true;
}

/* F.LD.L.MUL's product of two locals. */
static inline Sngl product(const Regs *const r)
{
    return fmth_mul(rd32(r->fp + load32(r->ip + 1)), rd32(r->fp + load32(r->ip + 2 + VCELL)));
}

/* F.LD.L.MAD's, a SINGLE before the sum as apart: an x87 kept it at 64 bits. */
static inline Sngl summand(const Regs *const r)
{
    Sngl p = product(r);
    __asm__("" : "+r"(p));
    return p;
}

/* FL.LD ( a -- x ) and FL.ST ( a x -- ) of a field not a DOUBLE, a store in range; false: the
   handler's. */
static inline bool fl_ld(Regs *const r)
{
    const uint8_t type = r->ip[3];
    const Addr a = cell_a(r->sp) + load16(r->ip + 1);

    if (type == ET_R8)
        return false;

    cell_set_i(r->sp, type < ET_SH ? (int32_t)rd32(a) : narrow_ld(a, type));
    r->ip += 4;
    return true;
}

static inline bool fl_st(Regs *const r)
{
    const uint8_t type = r->ip[3];
    const Cell x = cell_get(r->sp);
    const Addr a = cell_a(&r->sp[1]) + load16(r->ip + 1);

    if (type < ET_SH) {
        if (type == ET_R8)
            return false;

        wr32(a, x.u);
    } else if (narrow_fits(type, x))
        narrow_wr(a, type, x);
    else
        return false;

    r->sp += 2;
    r->ip += 4;
    return true;
}

typedef enum : uint8_t { CELL_NUMBER, CELL_DOUBLE, CELL_STRING } CellKind;

/* V.LD ( -- x ) and V.ST ( x -- ) of a number parameter, through its argument's address; false: the
   handler's, a narrow element's tagged ref too. */
static inline bool v_ld(Regs *const r)
{
    const uint32_t ref = rd32(r->fp + load32(r->ip + 1));

    if (r->ip[1 + VID] != CELL_NUMBER || ref > REF_ADDR)
        return false;

    cell_set_u((--r->sp), rd32(ref));
    r->ip += 2 + VID;
    return true;
}

static inline bool v_st(Regs *const r)
{
    const uint32_t ref = rd32(r->fp + load32(r->ip + 1));

    if (r->ip[1 + VID] != CELL_NUMBER || ref > REF_ADDR)
        return false;

    wr32(ref, cell_u(r->sp++));
    r->ip += 2 + VID;
    return true;
}

/* R.ADDR ( -- a ) of a parameter's record or one made; false: the handler's (one to make). */
static inline bool r_addr(Regs *const r)
{
    const Loc loc = {(int32_t)load32(r->ip + 1 + VID)};

    const Addr a = loc_at(loc, r->fp);

    if (loc_is_ref(loc))
        cell_set_a((--r->sp), a);
    else if (le_get32(&((const ArrSlot *)at(a))->hdr))
        cell_set_a(
            (--r->sp),
            le_get32(&((const ArrayHdr *)at(le_get32(&((const ArrSlot *)at(a))->hdr)))->data)
        );
    else
        return false;

    r->ip += 1 + VID + VCELL;
    return true;
}

/* The ops exec_run runs inline (vm/hot.h): name, handler. */
#define HOT_OPS(X)                                                                                 \
    X(i_ld_v, oper_i_ld_v)                                                                         \
    X(i_st_v, oper_i_st_v)                                                                         \
    X(f_st_v, oper_f_st_v)                                                                         \
    X(i_ld_u8, oper_i_ld_u8)                                                                       \
    X(i_ld_i16, oper_i_ld_i16)                                                                     \
    X(i_ld_i32, oper_i_ld_i32)                                                                     \
    X(f_ld_f32, oper_f_ld_f32)                                                                     \
    X(i_cmp, oper_i_cmp)                                                                           \
    X(i_cmp_v, oper_i_cmp_v)                                                                       \
    X(i_cmp_u8, oper_i_cmp_u8)                                                                     \
    X(f_ld_u8, oper_f_ld_u8)                                                                       \
    X(f_ld_vi, oper_f_ld_vi)                                                                       \
    X(f_neg, oper_f_neg)                                                                           \
    X(i_not, oper_i_not)                                                                           \
    X(drop, oper_drop)                                                                             \
    X(i_tof, oper_i_tof)                                                                           \
    X(f_cmp, oper_f_cmp)                                                                           \
    X(f_cmp_v, oper_f_cmp_v)                                                                       \
    X(f_cmp_vi, oper_f_cmp_vi)                                                                     \
    X(f_cmp_u8, oper_f_cmp_u8)                                                                     \
    X(f_cmp_f32, oper_f_cmp_f32)                                                                   \
    X(i_cmp_i16, oper_i_cmp_i16)                                                                   \
    X(i_set_u8, oper_i_set_u8)                                                                     \
    X(i_set_i16, oper_i_set_i16)                                                                   \
    X(i_set_i32, oper_i_set_i32)                                                                   \
    X(i_mov, oper_i_mov)                                                                           \
    X(d_ld_v, dubl_ldv)                                                                            \
    X(d_st_v, dubl_stv)                                                                            \
    X(d_ld_k, dubl_ldk)                                                                            \
    X(d_neg, dubl_neg)                                                                             \
    X(d_cmp, dubl_cmp)                                                                             \
    X(i_tod, dubl_itod)                                                                            \
    X(f_tod, dubl_ftod)                                                                            \
    X(d_tof, dubl_tof)                                                                             \
    X(i_ld_l, oper_i_ld_l)                                                                         \
    X(i_st_l, oper_i_st_l)                                                                         \
    X(f_st_l, oper_f_st_l)                                                                         \
    X(f_ld_li, oper_f_ld_li)                                                                       \
    X(i_cmp_l, oper_i_cmp_l)                                                                       \
    X(f_cmp_l, oper_f_cmp_l)                                                                       \
    X(f_cmp_li, oper_f_cmp_li)                                                                     \
    X(d_ld_l, oper_d_ld_l)                                                                         \
    X(d_st_l, oper_d_st_l)                                                                         \
    X(i_tol, oper_i_tol)                                                                           \
    X(l_cmp, oper_l_cmp)

/* The fused LONG stores, which may fail: name, handler, size. */
#define HOT_LTOS(X)                                                                                \
    X(l_to_v, oper_l_to_v, 2 + VCELL)                                                              \
    X(l_to_l, oper_l_to_l, 2 + VCELL)

/* The ops on a narrow field of a record in cells, a store's may fail: name, handler, size. */
#define HOT_NARROWS(X)                                                                             \
    X(n_ld_v, exec_n_ld_v, 2 + VCELL)                                                              \
    X(n_ld_l, exec_n_ld_l, 2 + VCELL)                                                              \
    X(n_st_v, exec_n_st_v, 2 + VCELL)                                                              \
    X(n_st_l, exec_n_st_l, 2 + VCELL)

/* The ops on a record parameter's number field, a store's may fail: name, handler, size. */
#define HOT_PFIELDS(X)                                                                             \
    X(p_fl_ld, exec_p_fl_ld, 4 + VID)                                                              \
    X(p_fl_st, exec_p_fl_st, 4 + VID)

/* f_ld_f32's and f_st_v's run as i_ld_i32's and i_st_v's. */
static inline Status hot_f_st_v(Regs *const r) { return hot_i_st_v(r); }
static inline Status hot_f_st_l(Regs *const r) { return hot_i_st_l(r); }
static inline Status hot_f_ld_f32(Regs *const r) { return hot_i_ld_i32(r); }

/* Every hot op, as HOT_EACH(name, handler, size): exec_run's label hot_name for the handler's
   opcodes, which runs hot_name inline. A failing one leaves through fail at its own start, size
   bytes back: kept apart, it held a register in every op. Size 0: a one-byte op that may fail,
   stepped past once it ran, its failure at r.ip; stepped first, int_index ran 2% more
   instructions. */
#define HOT_OP_EACH(name, handler) HOT_EACH(name, handler, 1)
#define HOT_FAIL_EACH(name, handler) HOT_EACH(name, handler, 0)
#define HOT_INT_EACH(name, src, op) HOT_EACH(name, oper_##name, hot_size(src))
#define HOT_FLT_EACH(name, src, op) HOT_EACH(name, oper_##name, hot_fsize(src))
#define HOT_INT_ST_EACH(NAME, name, src, op)                                                       \
    HOT_EACH(name##_st, oper_##name##_st, hot_size(src) + 2 * VCELL)
#define HOT_LONG_EACH(name, src, op) HOT_EACH(name, oper_##name, hot_lsize(src))
#define HOT_ALL()                                                                                  \
    HOT_OPS(HOT_OP_EACH)                                                                           \
    HOT_INTS(HOT_INT_EACH)                                                                         \
    HOT_FLTS(HOT_FLT_EACH)                                                                         \
    HOT_INT_STS(HOT_INT_ST_EACH)                                                                   \
    HOT_FAILS(HOT_FAIL_EACH)                                                                       \
    HOT_LONGS(HOT_LONG_EACH)                                                                       \
    HOT_LTOS(HOT_EACH)                                                                             \
    HOT_NARROWS(HOT_EACH)                                                                          \
    HOT_PFIELDS(HOT_EACH)

/* A CMPIF, an IF: true, on; false, the line ends (flow_nextln) unless it is the program's last or
   the direct line: then the op's handler, which nothing here has changed. */
#define CMPIF_RUN(name, handler, src, rel)                                                         \
    cmpif_##name:                                                                                  \
    {                                                                                              \
        Regs t = {r.ip + 1, r.sp, r.fp};                                                           \
        const uint8_t got = rel(&t, src);                                                          \
                                                                                                   \
        if (got & hot_u8(&t)) {                                                                    \
            r = t;                                                                                 \
            goto next;                                                                             \
        }                                                                                          \
                                                                                                   \
        uint8_t *const code = flow_next_code(v, &S->strg, &S->prog, &S->allo);                     \
                                                                                                   \
        if (!code)                                                                                 \
            goto slow;                                                                             \
                                                                                                   \
        r = (Regs){code, t.sp, t.fp};                                                              \
    }                                                                                              \
    goto next;

/* A compare-and-branch: its compare, yes on t, true, past it; else JF's jump, a stop and a jump
   not resolved its handler's. */
#define JFC_RUN(name, yes)                                                                         \
    name: {                                                                                        \
        Regs t = {r.ip + 1, r.sp, r.fp};                                                           \
                                                                                                   \
        if (yes) {                                                                                 \
            r = (Regs){t.ip + sizeof(Jump), t.sp, t.fp};                                           \
            goto next;                                                                             \
        }                                                                                          \
                                                                                                   \
        if (v->stop)                                                                               \
            goto slow;                                                                             \
                                                                                                   \
        uint8_t *const code = flow_jump_code(v, &S->strg, &S->allo, t.ip);                         \
                                                                                                   \
        if (!code)                                                                                 \
            goto slow;                                                                             \
                                                                                                   \
        r = (Regs){code, t.sp, t.fp};                                                              \
    }                                                                                              \
    goto next;

/* A handler and the label exec_loop runs its ops at. */
typedef struct {
    Handler *h;
    void *at;
} HotAt;

/* Each op's label, by its handler's entry in hot (to the null handler's, cold's); EOL.TO's eol_to.
   A hash of the handlers: comparing each op's against each entry ran 190K instructions a run. An
   X op's is cold's: a label of its own, dispatching by its byte, cost QBasic's loops 2 to 5%. */
static void label_ops(void *at_op[static 256], const HotAt *const hot, void *const eol_to)
{
    enum { SLOTS = 512 };

    const HotAt *slot[SLOTS] = {};

    uint32_t n = 0;

    for (; hot[n].h; n++) {
        uint32_t s = (uint32_t)((uintptr_t)hot[n].h >> 2) * 2654435761u >> 23;

        while (slot[s] && slot[s]->h != hot[n].h)
            s = (s + 1) & (SLOTS - 1);

        slot[s] = &hot[n]; /* a handler listed again: the later entry's, as the ifs had it */
    }

    for (uint32_t i = 0; i < 256; i++) {
        Handler *const h = i < O_NOPS ? ops[i] : nullptr;
        uint32_t s = (uint32_t)((uintptr_t)h >> 2) * 2654435761u >> 23;
        at_op[i] = hot[n].at;

        for (; h && slot[s]; s = (s + 1) & (SLOTS - 1))
            if (slot[s]->h == h) {
                at_op[i] = slot[s]->at;
                break;
            }
    }

    at_op[O_EOL_TO] = eol_to;
}

/* The loop: ip and sp in registers (r), a hot op inline, the rest through the ops table with
   vm.ip, vm.sp and vm.opip stored around it. */
[[noreturn, gnu::noinline]]
static void exec_loop(Session *const S)
{
    Vm *const v = &S->vm;
    static void *at_op[256]; /* each op's label: its hot code, else cold */

    if (!at_op[0])
        label_ops(
            at_op,
            (const HotAt[]){
#define HOT_EACH(name, handler, size) {handler, &&hot_##name},
#define CMPIF_EACH(name, handler, src, rel) {handler, &&cmpif_##name},
#define JFC_EACH(name, src) {flow_##name, &&name},
                HOT_ALL() HOT_CMPIFS(CMPIF_EACH) HOT_JFCS(JFC_EACH) HOT_LJFCS(JFC_EACH)
#undef HOT_EACH
#undef CMPIF_EACH
#undef JFC_EACH
                    {flow_i_jt, &&i_jt},
                {flow_f_jf, &&f_jf},
                {flow_f_jt, &&f_jt},
                {flow_jmp, &&jmp},
                {oper_i_if, &&i_if},
                {flow_nextln, &&nxln},
                {flow_gosub, &&gosub},
                {flow_return, &&ret},
                {flow_pcall, &&pcall},
                {flow_pret, &&pret},
                {flow_pret_fv, &&pret_fv},
                {flow_pret_fl, &&pret_fl},
                {flow_i_jf, &&i_jf},
                {flow_i_next_up, &&i_next_up},
                {flow_i_next_dn, &&i_next_dn},
                {flow_i_next_up_l, &&i_next_up_l},
                {flow_i_next_dn_l, &&i_next_dn_l},
                {flow_i_count_up, &&i_count_up},
                {flow_i_count_dn, &&i_count_dn},
                {flow_i_count_up_l, &&i_count_up_l},
                {flow_i_count_dn_l, &&i_count_dn_l},
                {flow_e_next, &&e_next},
                {flow_eol, &&eol},
                {dbug_dbg, &&dbg},
                {exec_i_ld_a1, &&i_ld_a1},
                {exec_f_ld_a1, &&i_ld_a1},
                {exec_i_st_a1, &&i_st_a1},
                {exec_f_st_a1, &&i_st_a1},
                {exec_i_ld_a1f, &&i_ld_a1f},
                {exec_f_ld_a1f, &&i_ld_a1f},
                {exec_i_st_a1f, &&i_st_a1f},
                {exec_f_st_a1f, &&i_st_a1f},
                {exec_ra_addr, &&ra_addr},
                {exec_ra_fl_ld, &&ra_fl_ld},
                {oper_f_ld_l_mul, &&f_ld_l_mul},
                {oper_f_ld_l_mad, &&f_ld_l_mad},
                {oper_i_ld_l_ra, &&i_ld_l_ra},
                {oper_i_ld_l_ra_fl, &&i_ld_l_ra_fl},
                {exec_fl_ld, &&fl_ld},
                {exec_fl_st, &&fl_st},
                {exec_v_ld, &&v_ld},
                {exec_v_st, &&v_st},
                {exec_r_addr, &&r_addr},
                {exec_fe_addr, &&fe_addr},
                {exec_fx_idx, &&fx_idx},
                {exec_call, &&call},
                {exec_byval, &&byval},
                {nullptr, &&cold},
            },
            &&eol_to
        );

    Regs r = {v->ip, v->sp, v->fp};

    uint8_t *op; /* a failed op's */
    Status st;

next: /* r.ip at the op: each label steps past it */
    exec_counted(v, r.ip);
    goto *at_op[*r.ip];

/* An op's handler, from the ops table: vm.ip, vm.sp and vm.opip stored around it. cold is the
   dispatch's, slow a hot op's way out: one label for both had every dispatch copy ip and sp into
   the registers the fallbacks left them in, three instructions an op. Each dispatches the next op
   itself: through next, every hot op copied ip through another register, two instructions. */
#define COLD_RUN()                                                                                 \
    v->ip = r.ip + 1;                                                                              \
    v->sp = r.sp;                                                                                  \
    v->opip = r.ip;                                                                                \
    ops[*r.ip](S);                                                                                 \
    r = (Regs){v->ip, v->sp, v->fp};                                                               \
    exec_counted(v, r.ip);                                                                         \
    goto *at_op[*r.ip];

cold:
    COLD_RUN()
slow:
    COLD_RUN()

#define HOT_EACH(name, handler, size)                                                              \
    hot_##name : if (size) r.ip++;                                                                 \
    st = hot_##name(&r);                                                                           \
    if (st != ST_OK) {                                                                             \
        op = r.ip - (size);                                                                        \
        goto fail;                                                                                 \
    }                                                                                              \
    if (!(size))                                                                                   \
        r.ip++;                                                                                    \
    goto next;
    HOT_ALL()
#undef HOT_EACH
    HOT_CMPIFS(CMPIF_RUN)

/* A jump: past it, or to its target; a stop, a jump not resolved: its handler's. */
#define JUMP_ON(taken, pop)                                                                        \
    if (!(taken)) {                                                                                \
        r.sp++;                                                                                    \
        r.ip += JSIZE;                                                                             \
        goto next;                                                                                 \
    }                                                                                              \
                                                                                                   \
    if (v->stop)                                                                                   \
        goto slow;                                                                                 \
                                                                                                   \
    {                                                                                              \
        uint8_t *const code = flow_jump_code(v, &S->strg, &S->allo, r.ip + 1);                     \
                                                                                                   \
        if (!code)                                                                                 \
            goto slow;                                                                             \
                                                                                                   \
        r.sp += (pop);                                                                             \
        r.ip = code;                                                                               \
    }                                                                                              \
    goto next;

i_jt:
    JUMP_ON(cell_i(r.sp), 1)
f_jf:
    JUMP_ON(!(cell_u(r.sp) & ~SNGL_SIGN), 1)
f_jt:
    JUMP_ON(cell_u(r.sp) & ~SNGL_SIGN, 1)

jmp:
    JUMP_ON(true, 0)

/* IF: true, on; false, the line ends as a CMPIF's. */
#define IF_RUN(yes)                                                                                \
    if (yes) {                                                                                     \
        r.sp++;                                                                                    \
        r.ip++;                                                                                    \
        goto next;                                                                                 \
    }                                                                                              \
                                                                                                   \
    {                                                                                              \
        uint8_t *const code = flow_next_code(v, &S->strg, &S->prog, &S->allo);                     \
                                                                                                   \
        if (!code)                                                                                 \
            goto slow;                                                                             \
                                                                                                   \
        r.sp++;                                                                                    \
        r.ip = code;                                                                               \
    }                                                                                              \
    goto next;

i_if:
    IF_RUN(cell_i(r.sp))

nxln: /* to the next stored line; the program's end, the direct line: flow_nextln's */
{
    uint8_t *const code = flow_next_code(v, &S->strg, &S->prog, &S->allo);

    if (!code)
        goto slow;

    r.ip = code;
}

    goto next;

gosub: /* a frame to come back to, then the line; a stop, not linked, frames to grow, the direct line:
          flow_gosub's */
    if (v->stop || !S->link.linked || v->ftop == v->fend)
        goto slow;

    {
        const uint32_t line = le_get32(&lref_at(r.ip + 1)->line);
        const Line *const ln = prog_line(&S->prog, line);

        if (!le_get32(&ln->len))
            goto slow;

        const Place back = {v->line, addr_of(r.ip + 1 + sizeof(LineRef)) - S->allo.cache};

        Frame *const f = v->ftop++;
        f->kind = FRAME_GOSUB;
        f->ret = place_mk(back);

        S->strg.tmp_used = S->strg.tmp_floor;
        S->link.cursor = line;
        v->line = line;
        r.ip = at(S->allo.cache + le_get32(&ln->code));
    }

    goto next;

ret: /* RETURN to a GOSUB's frame; a stop, an event's frame, none: flow_return's */
    if (v->stop || v->ftop[-1].kind != FRAME_GOSUB) /* none: the floor's FRAME_NONE */
        goto slow;

    {
        const Place back = place_get(&(--v->ftop)->ret);
        S->strg.tmp_used = S->strg.tmp_floor;
        v->line = back.line;
        r.ip = at(S->allo.cache + back.code);
    }

    goto next;

pcall: /* PCALL proc n npar body: the frame at the arguments, n local cells zeroed below it, pushed,
          into the body; a stop, a limit: flow_pcall's */
    if (v->stop)
        goto slow;

    {
        const uint32_t n = load32(r.ip + PCALL_CELLS);
        const Jump *const j = jump_at(r.ip + PCALL_JUMP);

        if (r.sp < v->stklim || (uint32_t)(r.sp - v->stklim) < n || v->ftop == v->fend ||
            le_get32(&j->dest) <= TO_NEXT_STMT)
            goto slow;

        const Addr fp = addr_of(r.sp);
        Frame *const f = v->ftop++; /* field by field: no padding zeroed */
        f->kind = FRAME_CALL;
        f->ret = place_mk((Place){v->line, addr_of(r.ip + PCALL_SIZE) - S->allo.cache});

        f->call.proc = le_mk32(load32(r.ip + PCALL_PROC));
        f->call.temp_floor = le_mk32(S->strg.tmp_floor);
        f->call.fp = le_mk32(fp);
        f->call.npar = le_mk16(load16(r.ip + PCALL_NPAR));
        f->call.caller = le_mk32(r.fp);
        f->call.on_error = le_mk32(0);
        r.fp = v->fp = fp;
        r.sp -= n;

        for (uint32_t i = 0; i < n; i++)
            cell_put(&r.sp[i], (Cell){});

        f->call.stack = le_mk32(addr_of(r.sp));
        S->strg.tmp_floor = S->strg.tmp_used;
        v->line = le_get32(&j->line);
        r.ip = at(S->allo.cache + le_get32(&j->dest));
    }

    goto next;

/* PRET: the call on the top frame ended, its arguments popped; a stop, another frame on top:
   flow_pret's. */
#define PRET_RUN(result)                                                                           \
    if (v->stop || v->ftop[-1].kind != FRAME_CALL)                                                 \
        goto slow;                                                                                 \
                                                                                                   \
    {                                                                                              \
        const Frame *const f = v->ftop - 1;                                                        \
        const Call c = f->call;                                                                    \
        const Place back = place_get(&f->ret);                                                     \
        [[maybe_unused]]                                                                           \
        const Cell x = (result);                                                                   \
        v->ftop--;                                                                                 \
        r.sp = (DCell *)at(le_get32(&c.fp)) + 2 * le_get16(&c.npar);                               \
        r.fp = v->fp = le_get32(&c.caller);                                                        \
        S->strg.tmp_used = S->strg.tmp_floor; /* the callee's */                                   \
        S->strg.tmp_floor = le_get32(&c.temp_floor);                                               \
        v->line = back.line;                                                                       \
        r.ip = at(S->allo.cache + back.code);                                                      \
        PRET_PUSH                                                                                  \
    }                                                                                              \
    goto next;

#define PRET_PUSH

pret: /* a SUB's */
    PRET_RUN((Cell){})
#undef PRET_PUSH
#define PRET_PUSH cell_put(--r.sp, x);
pret_fv: /* a FUNCTION's number: its result's cell */
    PRET_RUN(load_cell(at(load32(r.ip + 5))))
pret_fl: /*   in the frame */
    PRET_RUN(load_cell(at(r.fp + load32(r.ip + 5))))
#undef PRET_PUSH

i_jf: /* JF: past its jump, or to its target; a stop, a jump not resolved: flow_i_jf's */
    if (cell_i(r.sp)) {
        r.sp++;
        r.ip += JSIZE;
        goto next;
    }

    if (v->stop)
        goto slow;

    {
        uint8_t *const code = flow_jump_code(v, &S->strg, &S->allo, r.ip + 1);

        if (!code)
            goto slow;

        r.sp++;
        r.ip = code;
    }

    goto next;

/* NEXT: stepped by step (hot_next, hot_count_next), back to the body until past; a stop, a jump not
   resolved: its handler's. */
#define NEXT_RUN(step, base, up)                                                                   \
    {                                                                                              \
        const Jump *const j = jump_at(r.ip + NEXT_SIZE - sizeof(Jump));                                  \
                                                                                                   \
        if (v->stop || le_get32(&j->dest) <= TO_NEXT_STMT)                                                     \
            goto slow;                                                                             \
                                                                                                   \
        bool back;                                                                                 \
                                                                                                   \
        if ((st = step(r.ip, base, up, &back)) != ST_OK) {                                         \
            op = r.ip;                                                                             \
            goto fail;                                                                             \
        }                                                                                          \
                                                                                                   \
        if (!back) {                                                                               \
            r.ip += NEXT_SIZE;                                                                     \
            goto next;                                                                             \
        }                                                                                          \
                                                                                                   \
        S->strg.tmp_used = S->strg.tmp_floor;                                                      \
        v->line = le_get32(&j->line);                                                                          \
        r.ip = at(S->allo.cache + le_get32(&j->dest));                                                         \
    }                                                                                              \
    goto next;

i_next_up:
    NEXT_RUN(hot_next, 0, true)
i_next_dn:
    NEXT_RUN(hot_next, 0, false)
i_next_up_l:
    NEXT_RUN(hot_next, r.fp, true)
i_next_dn_l:
    NEXT_RUN(hot_next, r.fp, false)
i_count_up:
    NEXT_RUN(hot_count_next, 0, true)
i_count_dn:
    NEXT_RUN(hot_count_next, 0, false)
i_count_up_l:
    NEXT_RUN(hot_count_next, r.fp, true)
i_count_dn_l:
    NEXT_RUN(hot_count_next, r.fp, false)

e_next: /* for x in a's next: flow_e_next's */
{
    const Jump *const j = (const Jump *)(r.ip + E_NEXT_SIZE - sizeof(Jump));

    if (v->stop || le_get32(&j->dest) <= TO_NEXT_STMT)
        goto slow;

    if (!hot_e_next(r.ip, r.fp)) {
        r.ip += E_NEXT_SIZE;
        goto next;
    }

    S->strg.tmp_used = S->strg.tmp_floor;
    v->line = le_get32(&j->line);
    r.ip = at(S->allo.cache + le_get32(&j->dest));
}

    goto next;

#define JFC_I(name, src) JFC_RUN(name, hot_jfc(&t, src))
#define JFC_L(name, src) JFC_RUN(name, hot_ljfc(&t, src))
    HOT_JFCS(JFC_I)
    HOT_LJFCS(JFC_L)
#undef JFC_I
#undef JFC_L

dbg: /* a statement's start, where nothing could stop; else dbug_dbg's */
    if (v->line != DLINE && dbug_may_stop(&S->dbug, prog_line(&S->prog, v->line)->flags))
        goto slow;

    r.ip++;
    goto next;

eol: /* to the next stored line; a stop, the end, the direct line: flow_eol's */
    if (v->stop)
        goto slow;

    {
        uint8_t *const code = flow_next_code(v, &S->strg, &S->prog, &S->allo);

        if (!code)
            goto slow;

        r.ip = code;
    }

    goto next;

eol_to: /* to the next line link_resolve set; a stop, the last line: flow_eol's */
    if (v->stop || !load32(r.ip + 1))
        goto slow;

    S->strg.tmp_used = S->strg.tmp_floor;
    v->line = load32(r.ip + 1);
    r.ip = at(S->allo.cache + load32(r.ip + 5));
    goto next;

i_ld_a1: /* a 1-D array's element counting from 0, in range; else exec_i_ld_a1's */
    if (!ld_a1(&r, r.fp, false))
        goto slow;

    goto next;

i_ld_a1f: /* vm.fp: reading r.fp kept it in a register, 6% on every loop */
    if (!ld_a1(&r, v->fp, true))
        goto slow;

    goto next;

i_st_a1:

    if (!st_a1(&r, r.fp, false))
        goto slow;

    goto next;

i_st_a1f:

    if (!st_a1(&r, v->fp, true))
        goto slow;

    goto next;

call: /* INT of a SINGLE inline: the CALL's way through func_fn1 was 89 instructions on DOS */
    if (r.ip[1] != K_FN_INT)
        goto cold;

    cell_set_a(r.sp, fmth_floor(cell_u(r.sp)));
    r.ip += 2;
    goto next;

ra_addr:

    if (!ra_addr1(&r))
        goto slow;

    goto next;

ra_fl_ld: /* the FL.LD after it without its dispatch */
    if (!ra_addr1(&r))
        goto slow;

    goto fl_ld;

i_ld_l_ra: /* the RA.ADDR after it without its dispatch */
    cell_set_i((--r.sp), (int32_t)rd32(r.fp + load32(r.ip + 1)));
    r.ip += 1 + VCELL;

    if (!ra_addr1(&r))
        goto slow;

    goto next;

i_ld_l_ra_fl: /*   the RA.FL.LD and its FL.LD */
    cell_set_i((--r.sp), (int32_t)rd32(r.fp + load32(r.ip + 1)));
    r.ip += 1 + VCELL;

    if (!ra_addr1(&r))
        goto slow;

    goto fl_ld;

f_ld_l_mad: /* the F.MUL.L and F.ADD after it */
    cell_set_u(r.sp, fmth_add(cell_u(r.sp), summand(&r)));
    r.ip += 2 * (1 + VCELL) + 1;
    goto next;

f_ld_l_mul: /* the F.MUL.L after it without its dispatch */
    cell_set_u((--r.sp), product(&r));
    r.ip += 2 * (1 + VCELL);
    goto next;

byval: /* a number's inline, a string's copied by the handler: 540 a frame of MEADOW's natives'
          arguments went through the ops table */
    if (r.ip[1])
        goto slow;

    {
        const Addr a = addr_of(r.sp);

        cell_set_a((--r.sp), a);
    }

    r.ip += 2;
    goto next;

fl_ld:

    if (!fl_ld(&r))
        goto slow;

    goto next;

fl_st:

    if (!fl_st(&r))
        goto slow;

    goto next;

v_ld:

    if (!v_ld(&r))
        goto slow;

    goto next;

v_st:

    if (!v_st(&r))
        goto slow;

    goto next;

r_addr:

    if (!r_addr(&r))
        goto slow;

    goto next;

fe_addr:

    if (!fe_addr(&r))
        goto slow;

    goto next;

fx_idx:

    if (!fx_idx(&r))
        goto slow;

    goto next;

fail:
    v->ip = r.ip;
    v->sp = r.sp;
    v->opip = op;
    fault_status(&S->fault, st);
}

/* The loop is its own function: setjmp here, where it wants the frame pointer, leaves the loop its
   seventh register. */
void exec_run(Session *const S)
{
    setjmp(S->vm.loop);
    S->vm.running = true;
    exec_loop(S);
}

bool exec_brk(Session *const S)
{
    if (S->vm.stop & SF_TICK)
        evnt_poll(&S->evnt, &S->vm);
    if (!S->vm.stop)
        return false;
    if (!(S->vm.stop & SF_BRK))
        return evnt_run(S);

    pkey_flush(); /* the Ctrl+C, not a key for the editor */
    S->vm.ip = S->vm.opip;

    if (S->dbug.emit && S->vm.line != DLINE) { /* the IDE: on to the next statement's start */
        S->vm.stop = 0;
        S->dbug.mode = DM_STEP;
        return true;
    }

    stmt_stop(S);
}

int32_t exec_idiv(Fault *const f, const int32_t a, const int32_t b, int32_t *const rem)
{
    int32_t q;
    fault_check(f, hot_idiv(a, b, &q, rem));
    return q;
}

/* ---- arrays and records --------------------------------------------------------------------- */

/* An FA op's operands at vm->ip: its id to *id, its cell. */
static ArrSlot *op_slot(Vm *const vm, uint32_t *const id)
{
    *id = exec_u32(vm);
    return (ArrSlot *)at(loc_at((Loc){(int32_t)exec_u32(vm)}, vm->fp));
}

Addr exec_elem1(Session *const S, const int32_t sub, const uint32_t size, const bool frame)
{
    Vm *const vm = &S->vm;
    const Addr h = hdr1(vm->ip + VID, vm->fp, frame);
    Addr e;

    if (elem1_fast(h, sub, size, frame, &e)) {
        vm->ip += VID + VCELL;
        return e;
    }

    const uint32_t id = exec_u32(vm);
    const Loc c = {(int32_t)exec_u32(vm)};

    ArrSlot *const s = frame ? arry_slot(&S->arry, id) : (ArrSlot *)at(loc_at(c, vm->fp));
    S->arry.subs[0] = sub;
    return arry_ref(&S->arry, s, id, 1); /* frame: DIMmed not yet, or from 1 */
}

Addr exec_elem(Arry *const ar, Vm *const vm)
{
    uint32_t id;
    ArrSlot *const s = op_slot(vm, &id);
    const uint8_t n = exec_u8(vm);

    uint32_t idx;

    if (le_get32(&s->hdr) && elem_index(
                                 (const ArrayHdr *)at(le_get32(&s->hdr)),
                                 vm->sp,
                                 n,
                                 &idx
                             )) { /* from its header */
        vm->sp += n;
        return le_get32(&((const ArrayHdr *)at(le_get32(&s->hdr)))->data) +
               idx * arry_esize(ar, id);
    }

    for (uint8_t i = n; i-- > 0;)
        ar->subs[i] = exec_popi(vm);

    return arry_ref(ar, s, id, n);
}

/* A record's array field's element ( a s1..sn -- e ), ours: its cell off bytes into the record.
   Subscript out of range: empty, n not its dimensions, past its bounds. */
void exec_fe_addr(Session *const S)
{
    const uint32_t off = exec_u32(&S->vm);
    const uint8_t n = exec_u8(&S->vm);
    (void)exec_u32(&S->vm); /* the element's size: the header's */

    for (uint8_t i = n; i-- > 0;)
        S->arry.subs[i] = exec_popi(&S->vm);

    ArrSlot *const s = (ArrSlot *)at(cell_a(S->vm.sp) + off);

    if (!le_get32(&s->hdr))
        arry_bad_sub(&S->arry);

    cell_set_a(S->vm.sp, arry_ref(&S->arry, s, 0, n));
}

/* A fixed array field's element ( a s -- e ), ours: FX.IDX's. Subscript out of range. */
void exec_fx_idx(Session *const S)
{
    Regs r = {S->vm.ip - 1, S->vm.sp, S->vm.fp}; /* vm.ip at its operands */

    if (!fx_idx(&r))
        arry_bad_sub(&S->arry);

    S->vm.ip = r.ip;
    S->vm.sp = r.sp;
}

ArrSlot *exec_arrayop(Arry *const ar, Vm *const vm, ArrView *const v)
{
    const Addr top = exec_popa(vm);

    if (top & ARR_FIELD) {
        *v = arry_view_field(ar, exec_popa(vm), top & ~ARR_FIELD);
        return nullptr;
    }

    ArrSlot *const s = (ArrSlot *)at(top);

    if (le_get32(&s->hdr))
        *v = arry_view(le_get32(&s->hdr));

    return s;
}

Addr exec_record(Arry *const ar, ArrSlot *const s, const uint32_t id)
{
    if (le_get32(&s->hdr))
        return le_get32(&s->hdr);

    ar->counts[0] = 1;
    ar->lbounds[0] = 0;
    return arry_new(ar, id, 1, false);
}

void exec_i_ld_a1(Session *const S)
{
    exec_pusha(&S->vm, rd32(exec_elem1(S, exec_popi(&S->vm), VS, false)));
}
void exec_f_ld_a1(Session *const S) { exec_i_ld_a1(S); }
void exec_s_ld_a1(Session *const S)
{
    exec_pusha(&S->vm, exec_elem1(S, exec_popi(&S->vm), DSZ, false));
}
void exec_i_ld_a(Session *const S) { exec_pusha(&S->vm, rd32(exec_elem(&S->arry, &S->vm))); }
void exec_s_ld_a(Session *const S) { exec_pusha(&S->vm, exec_elem(&S->arry, &S->vm)); }

void exec_i_st_a1(Session *const S)
{
    const uint32_t x = exec_pop(&S->vm).u;
    wr32(exec_elem1(S, exec_popi(&S->vm), VS, false), x);
}
void exec_f_st_a1(Session *const S) { exec_i_st_a1(S); }

void exec_s_st_a1(Session *const S)
{
    const Addr s = exec_popa(&S->vm);
    strg_set(&S->strg, s, exec_elem1(S, exec_popi(&S->vm), DSZ, false));
}

void exec_i_ld_a1f(Session *const S)
{
    exec_pusha(&S->vm, rd32(exec_elem1(S, exec_popi(&S->vm), VS, true)));
}
void exec_f_ld_a1f(Session *const S) { exec_i_ld_a1f(S); }
void exec_s_ld_a1f(Session *const S)
{
    exec_pusha(&S->vm, exec_elem1(S, exec_popi(&S->vm), DSZ, true));
}

void exec_i_st_a1f(Session *const S)
{
    const uint32_t x = exec_pop(&S->vm).u;
    wr32(exec_elem1(S, exec_popi(&S->vm), VS, true), x);
}
void exec_f_st_a1f(Session *const S) { exec_i_st_a1f(S); }

void exec_s_st_a1f(Session *const S)
{
    const Addr s = exec_popa(&S->vm);
    strg_set(&S->strg, s, exec_elem1(S, exec_popi(&S->vm), DSZ, true));
}

void exec_i_st_a(Session *const S)
{
    const uint32_t x = exec_pop(&S->vm).u;
    wr32(exec_elem(&S->arry, &S->vm), x);
}
void exec_f_st_a(Session *const S) { exec_i_st_a(S); }

void exec_s_st_a(Session *const S)
{
    const Addr s = exec_popa(&S->vm);
    strg_set(&S->strg, s, exec_elem(&S->arry, &S->vm));
}

/* A record's address, the record made at its first use. A parameter's ref cell holds its
   argument's address: a record's, an element's, a field's. */
void exec_r_addr(Session *const S)
{
    const uint32_t id = exec_u32(&S->vm);
    const Loc loc = {(int32_t)exec_u32(&S->vm)};

    const Addr a = loc_at(loc, S->vm.fp);

    if (loc_is_ref(loc)) {
        exec_pusha(&S->vm, a);
        return;
    }

    const ArrayHdr *const h = (const ArrayHdr *)at(exec_record(&S->arry, (ArrSlot *)at(a), id));
    exec_pusha(&S->vm, le_get32(&h->data));
}

/* A record array's element. */
void exec_ra_addr(Session *const S) { exec_pusha(&S->vm, exec_elem(&S->arry, &S->vm)); }
void exec_ra_fl_ld(Session *const S) { exec_ra_addr(S); } /* its FL.LD dispatched after it */

/* Record b's n bytes over record a's. */
void exec_r_copy(Session *const S)
{
    const Addr b = exec_popa(&S->vm);
    const Addr a = exec_popa(&S->vm);
    copy_mem(a, b, exec_u16(&S->vm));
}

/* a = b of records of a TYPE with STRINGs or arrays ( a b t -- ), ours: b's bytes over a's, then
   a's STRINGs and arrays its own copies; its old arrays freed. */
void exec_r_copys(Session *const S)
{
    const TypeDef *const td = decl_type(&S->decl, exec_pop(&S->vm).u);
    const Addr b = exec_popa(&S->vm);
    const Addr a = exec_popa(&S->vm);

    if (a == b)
        return;

    for (uint32_t i = 0; i < td->nslot; i++) /* a's arrays go, ours */
        arry_kill(&S->arry, le_get32(&((const ArrSlot *)at(a + td->slots[i]))->hdr));

    copy_mem(a, b, td->size);
    arry_copy_rec(&S->arry, a, b, td);
    arry_sweep(&S->arry);
}

/* SWAP a, b of records of a TYPE ( a b t -- ). */
void exec_r_swap(Session *const S)
{
    const TypeDef *const td = decl_type(&S->decl, exec_pop(&S->vm).u);
    const Addr b = exec_popa(&S->vm);
    const Addr a = exec_popa(&S->vm);

    if (a != b)
        arry_swap_rec(&S->arry, a, b, td);
}

void exec_r_clear(Session *const S)
{
    const TypeDef *const td = decl_type(&S->decl, exec_pop(&S->vm).u);
    const Addr a = exec_popa(&S->vm);

    for (uint32_t i = 0; i < td->nslot; i++) /* its arrays go */
        arry_kill(&S->arry, le_get32(&((const ArrSlot *)at(a + td->slots[i]))->hdr));

    memset(at(a), 0, td->size);
    arry_empty_cells(a, 1, td);

    if (td->nslot)
        arry_sweep(&S->arry);
}

/* ---- record fields -------------------------------------------------------------------------- */

static Cell cell_at(const Addr a) { return load_cell(at(a)); }

/* x to a narrow number's bytes at a. Overflow: x past its range. */
static void narrow_st(Session *const S, const Addr a, const uint8_t type, const Cell x)
{
    if (!narrow_fits(type, x))
        repl_error(S, E_OV);

    narrow_wr(a, type, x);
}

/* A record's number field: a narrow one, a DOUBLE, else 4 bytes. */
void exec_fl_ld(Session *const S)
{
    const Addr a = exec_popa(&S->vm) + exec_u16(&S->vm);
    const uint8_t type = exec_u8(&S->vm);

    if (et_narrow(type))
        exec_pushi(&S->vm, narrow_ld(a, type));
    else if (type == ET_R8)
        exec_push(&S->vm, cell_at(a));
    else
        exec_pusha(&S->vm, rd32(a));
}

/* Overflow: a narrow field's past its range. */
void exec_fl_st(Session *const S)
{
    const uint16_t off = exec_u16(&S->vm);
    const uint8_t type = exec_u8(&S->vm);
    const Cell x = exec_pop(&S->vm);
    const Addr a = exec_popa(&S->vm) + off;

    if (type == ET_R8)
        store_cell(at(a), x);
    else if (et_narrow(type))
        narrow_st(S, a, type, x);
    else
        wr32(a, x.u);
}

void exec_n_ld_v(Session *const S) { hot_op(S, hot_n_ld_v); }
void exec_n_ld_l(Session *const S) { hot_op(S, hot_n_ld_l); }
void exec_n_st_v(Session *const S) { hot_op(S, hot_n_st_v); }
void exec_n_st_l(Session *const S) { hot_op(S, hot_n_st_l); }
void exec_p_fl_ld(Session *const S) { hot_op(S, hot_p_fl_ld); }
void exec_p_fl_st(Session *const S) { hot_op(S, hot_p_fl_st); }

/* N.LD.A id cell n et: a narrow array's element. */
void exec_n_ld_a(Session *const S)
{
    const Addr e = exec_elem(&S->arry, &S->vm);
    exec_pushi(&S->vm, narrow_ld(e, exec_u8(&S->vm)));
}

/* N.ST.A id cell n et ( subs x -- ). */
void exec_n_st_a(Session *const S)
{
    const Cell x = exec_pop(&S->vm);
    const Addr e = exec_elem(&S->arry, &S->vm);
    narrow_st(S, e, exec_u8(&S->vm), x);
}

/* A SHORT's value. Overflow past 16 bits. */
void exec_i_chk16(Session *const S) { hot_op(S, hot_i_chk16); }

/* A BYTE's value. Overflow past 0 .. 255. */
void exec_i_chk8(Session *const S) { hot_op(S, hot_i_chk8); }

/* A STRING * n field, as a temporary. */
void exec_sf_ld(Session *const S)
{
    const uint16_t off = exec_u16(&S->vm);
    const uint16_t n = exec_u16(&S->vm);

    if (!n) { /* a STRING's, ours: its Desc */
        cell_set_a(S->vm.sp, cell_a(S->vm.sp) + off);
        return;
    }

    const Addr chars = strg_alloc(&S->strg, n); /* the record does not move */
    const Addr a = exec_popa(&S->vm) + off;
    memcpy(at(chars), at(a), n);
    exec_pusha(&S->vm, strg_new(&S->strg, chars, n));
}

/* Into a STRING * n field: cut, or padded with spaces; a STRING's, ours, as a variable's. */
void exec_sf_st(Session *const S)
{
    const Addr v = exec_popa(&S->vm);
    const Addr a = exec_popa(&S->vm) + exec_u16(&S->vm);
    const uint16_t n = exec_u16(&S->vm);

    if (!n) {
        strg_set(&S->strg, v, a);
        return;
    }

    const Desc s = strg_get(&S->strg, v);
    const uint16_t k = s.len < n ? s.len : n;
    memcpy(at(a), at(s.ptr), k);
    memset(at(a + k), ' ', n - k);
}

/* ---- parameters ----------------------------------------------------------------------------- */

/* An argument passed by reference: no value, the cell for PCALL. */
void exec_p_ref(Session *const S)
{
    const Addr a = exec_popa(&S->vm) + exec_u16(&S->vm);
    exec_pusha(&S->vm, 0);
    exec_pusha(&S->vm, a);
}

/* P.REFN et ( addr -- 0 ref ): a narrow element by reference, its ref tagged with its et. */
void exec_p_refn(Session *const S)
{
    const Addr a = exec_popa(&S->vm);
    exec_pusha(&S->vm, 0);
    exec_pusha(&S->vm, a | REF_NARROW | (uint32_t)(exec_u8(&S->vm) - ET_SH) << REF_KIND);
}

/* A narrow ref's target's ET_*. */
static uint8_t ref_et(const uint32_t ref) { return (uint8_t)(ET_SH + (ref >> REF_KIND & 3)); }

/* A scalar parameter's ref cell's word, at its offset from the frame: its argument's address,
   tagged (mem/loc.h). */
static uint32_t param_ref(Vm *const vm) { return rd32(vm->fp + exec_u32(vm)); }

static Addr param_cell(Vm *const vm) { return param_ref(vm) & REF_ADDR; }

void exec_v_addr(Session *const S) { exec_pusha(&S->vm, param_cell(&S->vm)); }

/* V.REF id: the parameter's ref, its tag kept: passed on by reference. */
void exec_v_ref(Session *const S) { exec_pusha(&S->vm, param_ref(&S->vm)); }

/* A parameter's value through its argument's address. */
void exec_v_ld(Session *const S)
{
    const uint32_t ref = param_ref(&S->vm);
    const Addr cell = ref & REF_ADDR;
    const CellKind kind = exec_u8(&S->vm);

    if (ref & REF_NARROW)
        exec_pushi(&S->vm, narrow_ld(cell, ref_et(ref)));
    else if (kind == CELL_DOUBLE)
        exec_push(&S->vm, cell_at(cell));
    else if (kind == CELL_STRING)
        exec_pusha(&S->vm, cell);
    else
        exec_pusha(&S->vm, rd32(cell));
}

void exec_v_st(Session *const S)
{
    const uint32_t ref = param_ref(&S->vm);
    const Addr cell = ref & REF_ADDR;
    const CellKind kind = exec_u8(&S->vm);
    const Cell x = exec_pop(&S->vm);

    if (ref & REF_NARROW)
        narrow_st(S, cell, ref_et(ref), x);
    else if (kind == CELL_DOUBLE)
        store_cell(at(cell), x);
    else if (kind == CELL_STRING)
        strg_set(&S->strg, x.a, cell);
    else
        wr32(cell, x.u);
}

/* BYVAL kind: an argument by value, its address pushed above it: the parameter is its own cell. A
   string (kind 1) is copied into the cell, the cell its owner. */
void exec_byval(Session *const S)
{
    DCell *const v = S->vm.sp;

    if (exec_u8(&S->vm)) {
        const Addr value = cell_a(v);
        cell_put(v, (Cell){});

        strg_set(&S->strg, value, addr_of(v));
    }

    exec_pusha(&S->vm, addr_of(v));
}

/* ---- strings -------------------------------------------------------------------------------- */

/* Text in the program: a temporary pointing at it. */
void exec_s_ld_txt(Session *const S)
{
    const uint8_t len = exec_u8(&S->vm);
    const Addr text = exec_u32(&S->vm);
    exec_pusha(&S->vm, strg_push(&S->strg, (Desc){.len = len, .ptr = text}));
}

void exec_s_st_v(Session *const S)
{
    const Addr cell = exec_cell(&S->vm);
    strg_set(&S->strg, exec_popa(&S->vm), cell);
}

void exec_s_st_l(Session *const S)
{
    const Addr cell = S->vm.fp + exec_cell(&S->vm);
    strg_set(&S->strg, exec_popa(&S->vm), cell);
}

/* A compare pushes -1 or 0; a CMPIF's false ends the line. */
void exec_s_cmp(Session *const S)
{
    const uint8_t op = *S->vm.opip;
    const Addr right = exec_popa(&S->vm);
    const Addr left = exec_popa(&S->vm);
    const bool yes = strg_cmp(&S->strg, left, right) & exec_u8(&S->vm);

    if (op == O_S_CMP)
        exec_pushi(&S->vm, yes ? -1 : 0);
    else if (!yes)
        flow_nextln(S);
}

/* IF on a string: empty ends the line. */
void exec_s_if(Session *const S)
{
    if (!strg_get(&S->strg, exec_popa(&S->vm)).len)
        flow_nextln(S);
}

/* String too long. */
void exec_s_cat(Session *const S)
{
    const Addr right = exec_popa(&S->vm);
    const Addr left = exec_popa(&S->vm);
    exec_pusha(&S->vm, strg_cat(&S->strg, left, right));
}

/* S.JOIN n: n strings joined, sized first. */
void exec_s_join(Session *const S)
{
    const uint32_t n = exec_u8(&S->vm);
    const Addr r = strg_join(&S->strg, S->vm.sp, n);
    S->vm.sp += n;
    exec_pusha(&S->vm, r);
}

/* CALL k: routine k. */
void exec_call(Session *const S) { calls[exec_u8(&S->vm)](S); }
