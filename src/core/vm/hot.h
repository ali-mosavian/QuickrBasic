/* The ops exec_run keeps in registers: each written once, on the op's ip and sp alone.
 *
 * # How it works
 * A hot op reads its operands at r->ip and the data stack at r->sp, touches only the arena, and
 * returns its error as a Status instead of raising: exec_run inlines it with ip and sp in
 * registers, and stores them only around the rest. Its out-of-line handler (hot_op) runs it on
 * vm.ip and vm.sp, for exec_until and the ops table.
 */
#ifndef CORE_VM_HOT_H
#define CORE_VM_HOT_H
#include "session.h"
#include "num/fpmath.h"
#include "vm/operands.h"

typedef struct {
    uint8_t *ip;
    DCell *sp;
    Addr fp; /* the running procedure's frame (vm.fp) */
} Regs;

static inline uint8_t hot_u8(Regs *const r) { return *r->ip++; }

static inline uint32_t hot_u32(Regs *const r)
{
    const uint32_t v = load32(r->ip);
    r->ip += 4;
    return v;
}

/* A variable op's cell: its operand the cell, or a local's offset from the frame. */
static inline Addr hot_cell(Regs *const r, const bool local)
{
    const uint32_t c = hot_u32(r);
    return local ? r->fp + c : c;
}

/* a / b truncated, *q, *rem its remainder (b -1: kept). Division by zero; Overflow -2^31 / -1. */
static inline Status hot_idiv(
    const int32_t a,
    const int32_t b,
    int32_t *const q,
    int32_t *const rem
)
{
    if (!b)
        return E_DZ;

    if (b == -1) {
        if (a == INT32_MIN)
            return E_OV;

        *q = -a; /* *rem kept: MOD does -1 itself */
        return ST_OK;
    }

    *rem = a % b;
    *q = a / b;
    return ST_OK;
}

static inline Status hot_ld(Regs *const r, const bool local)
{
    const Addr cell = hot_cell(r, local);
    cell_set_a((--r->sp), rd32(cell));
    return ST_OK;
}

static inline Status hot_st(Regs *const r, const bool local)
{
    const Addr cell = hot_cell(r, local);
    wr32(cell, cell_u(r->sp++));
    return ST_OK;
}

static inline Status hot_i_ld_v(Regs *const r) { return hot_ld(r, false); }
static inline Status hot_i_st_v(Regs *const r) { return hot_st(r, false); }
static inline Status hot_i_ld_l(Regs *const r) { return hot_ld(r, true); }
static inline Status hot_i_st_l(Regs *const r) { return hot_st(r, true); }

static inline Status hot_i_ld_u8(Regs *const r)
{
    const uint8_t v = hot_u8(r);
    cell_set_a((--r->sp), v);
    return ST_OK;
}

static inline Status hot_i_ld_i16(Regs *const r) /* unsigned */
{
    const uint16_t v = load16(r->ip);
    r->ip += 2;
    cell_set_a((--r->sp), v);
    return ST_OK;
}

static inline Status hot_i_ld_i32(Regs *const r)
{
    const uint32_t v = hot_u32(r);
    cell_set_a((--r->sp), v);
    return ST_OK;
}

/* Where an INT op's right operand comes from, what the op does. */
typedef enum { HOT_POPPED, HOT_VAR, HOT_LOC, HOT_U8, HOT_I16 } HotSrc;
typedef enum {
    HOT_ADD,
    HOT_SUB,
    HOT_MUL,
    HOT_DIV,
    HOT_AND,
    HOT_OR,
    HOT_STEP,
    HOT_MOD,
    HOT_XOR,
    HOT_EQV,
    HOT_IMP,
} HotOp;

/* An INT op's bytes, by its right operand. */
static inline uint32_t hot_size(const HotSrc src)
{
    return src == HOT_VAR || src == HOT_LOC ? 1 + VCELL
           : src == HOT_U8                  ? 2
           : src == HOT_I16                 ? 3
                                            : 1;
}

static inline int32_t hot_operand(Regs *const r, const HotSrc src)
{
    switch (src) {
    case HOT_POPPED:
        return cell_i(r->sp++);

    case HOT_VAR:
    case HOT_LOC:
        return (int32_t)rd32(hot_cell(r, src == HOT_LOC));

    case HOT_U8:
        return hot_u8(r);

    case HOT_I16: { /* unsigned, as I.LD.I16's */
        const uint16_t v = load16(r->ip);
        r->ip += 2;
        return v;
    }
    }

    unreachable();
}

/* The top cell op the right operand. Overflow (a NEXT's step: Illegal function call); Division by
   zero. */
static inline Status hot_int(Regs *const r, const HotSrc src, const HotOp op)
{
    const int32_t b = hot_operand(r, src);
    DCell *const top = r->sp;
    int32_t v, rem;
    bool overflow = false;

    switch (op) {
    case HOT_ADD:
    case HOT_STEP:
        overflow = __builtin_add_overflow(cell_i(top), b, &v);
        break;

    case HOT_SUB:
        overflow = __builtin_sub_overflow(cell_i(top), b, &v);
        break;

    case HOT_MUL:
        overflow = __builtin_mul_overflow(cell_i(top), b, &v);
        break;

    case HOT_DIV: {
        const Status st = hot_idiv(cell_i(top), b, &v, &rem);

        if (st != ST_OK)
            return st;

        break;
    }

    case HOT_AND:
        v = cell_i(top) & b;
        break;

    case HOT_OR:
        v = cell_i(top) | b;
        break;

    case HOT_MOD: { /* the remainder takes the left operand's sign; by -1, 0 */
        rem = 0;

        if (b != -1) {
            const Status st = hot_idiv(cell_i(top), b, &v, &rem);

            if (st != ST_OK)
                return st;
        }

        v = rem;
        break;
    }

    case HOT_XOR:
        v = cell_i(top) ^ b;
        break;

    case HOT_EQV:
        v = ~(cell_i(top) ^ b);
        break;

    case HOT_IMP:
        v = ~cell_i(top) | b;
        break;
    }

    if (overflow)
        return op == HOT_STEP ? E_IQ : E_OV;

    cell_set_i(top, v);
    return ST_OK;
}

/* The INT ops: name, right operand, what it does. */
/* The INT operations in one mode, the right operand's: popped, a variable's, a local's, a byte or a
   word after the op. Mode by mode, as exec_run's labels have always been laid out: by operation,
   int_index ran 1% more instructions. */
#define HOT_INT_OPS(X, mode, src)                                                                  \
    X(i_add##mode, src, HOT_ADD)                                                                   \
    X(i_sub##mode, src, HOT_SUB)                                                                   \
    X(i_mul##mode, src, HOT_MUL)                                                                   \
    X(i_div##mode, src, HOT_DIV)                                                                   \
    X(i_and##mode, src, HOT_AND)                                                                   \
    X(i_or##mode, src, HOT_OR)
#define HOT_INTS(X)                                                                                \
    HOT_INT_OPS(X, , HOT_POPPED)                                                                   \
    HOT_INT_OPS(X, _v, HOT_VAR)                                                                    \
    HOT_INT_OPS(X, _u8, HOT_U8)                                                                    \
    X(i_step_v, HOT_VAR, HOT_STEP)                                                                 \
    X(i_mod, HOT_POPPED, HOT_MOD)                                                                  \
    X(i_xor, HOT_POPPED, HOT_XOR)                                                                  \
    X(i_eqv, HOT_POPPED, HOT_EQV)                                                                  \
    X(i_imp, HOT_POPPED, HOT_IMP)                                                                  \
    X(i_mod_u8, HOT_U8, HOT_MOD)                                                                   \
    HOT_INT_OPS(X, _i16, HOT_I16)                                                                  \
    X(i_mod_i16, HOT_I16, HOT_MOD)                                                                 \
    HOT_INT_OPS(X, _l, HOT_LOC)                                                                    \
    X(i_step_l, HOT_LOC, HOT_STEP)

#define X(name, src, op)                                                                           \
    static inline Status hot_##name(Regs *const r) { return hot_int(r, src, op); }
HOT_INTS(X)
#undef X

/* The popped INT against the right operand: OPER_GT, OPER_EQ or OPER_LT. */
static inline uint8_t hot_rel(Regs *const r, const HotSrc src)
{
    const int32_t b = hot_operand(r, src);
    const int32_t a = cell_i(r->sp++);
    return a > b ? OPER_GT : a == b ? OPER_EQ : OPER_LT;
}

/* A compare: the relation against the op's mask, -1 or 0 pushed. */
static inline Status hot_cmp(Regs *const r, const HotSrc src)
{
    const uint8_t got = hot_rel(r, src); /* its operand, then its mask */
    const bool yes = got & hot_u8(r);
    cell_set_i((--r->sp), yes ? -1 : 0);
    return ST_OK;
}

static inline Status hot_i_cmp(Regs *const r) { return hot_cmp(r, HOT_POPPED); }
static inline Status hot_i_cmp_v(Regs *const r) { return hot_cmp(r, HOT_VAR); }
static inline Status hot_i_cmp_l(Regs *const r) { return hot_cmp(r, HOT_LOC); }
static inline Status hot_i_cmp_u8(Regs *const r) { return hot_cmp(r, HOT_U8); }
static inline Status hot_i_cmp_i16(Regs *const r) { return hot_cmp(r, HOT_I16); }

/* ---- SINGLE: an x87 operation each, its result rounded once as stored (num/single.c) ---- */

/* Where a SINGLE op's right operand comes from, what the op does. */
typedef enum { HF_POPPED, HF_VAR, HF_VARI, HF_LOC, HF_LOCI, HF_U8, HF_F32 } HotFsrc;
typedef enum { HF_ADD, HF_SUB, HF_MUL, HF_DIV } HotFop;

/* A SINGLE op's bytes, by its right operand. */
static inline uint32_t hot_fsize(const HotFsrc src)
{
    return src == HF_POPPED ? 1 : src == HF_U8 ? 2 : 5;
}

static inline Sngl hot_foperand(Regs *const r, const HotFsrc src)
{
    switch (src) {
    case HF_POPPED:
        return cell_u(r->sp++);

    case HF_VAR:
    case HF_LOC:
        return rd32(hot_cell(r, src == HF_LOC));

    case HF_VARI: /* an INT variable */
    case HF_LOCI:
        return fmth_from_i32((int32_t)rd32(hot_cell(r, src == HF_LOCI)));

    case HF_U8:
        return fmth_from_i32(hot_u8(r));

    case HF_F32:
        return hot_u32(r);
    }

    unreachable();
}

/* The top cell op the right operand. Division by zero. */
static inline Status hot_flt(Regs *const r, const HotFsrc src, const HotFop op)
{
    const Sngl b = hot_foperand(r, src);
    DCell *const top = r->sp;

    switch (op) {
    case HF_ADD:
        cell_set_u(top, fmth_add(cell_u(top), b));
        break;

    case HF_SUB:
        cell_set_u(top, fmth_sub(cell_u(top), b));
        break;

    case HF_MUL:
        cell_set_u(top, fmth_mul(cell_u(top), b));
        break;

    case HF_DIV:
        if (!(b & ~SNGL_SIGN))
            return E_DZ;

        cell_set_u(top, sngl_bits(sngl_val(cell_u(top)) / sngl_val(b)));
        break;
    }

    return ST_OK;
}

/* The SINGLE operations in one mode: popped, a variable's, an INT variable's, a byte, a SINGLE after
   the op, a local's, an INT local's. */
#define HOT_FLT_OPS(X, mode, src)                                                                  \
    X(f_add##mode, src, HF_ADD)                                                                    \
    X(f_sub##mode, src, HF_SUB)                                                                    \
    X(f_mul##mode, src, HF_MUL)                                                                    \
    X(f_div##mode, src, HF_DIV)
/* Each SINGLE mode's row: ROW(X, mode, src). */
#define HOT_FLT_MODES(X, ROW)                                                                      \
    ROW(X, , HF_POPPED)                                                                            \
    ROW(X, _v, HF_VAR)                                                                             \
    ROW(X, _vi, HF_VARI)                                                                           \
    ROW(X, _u8, HF_U8)                                                                             \
    ROW(X, _f32, HF_F32)                                                                           \
    ROW(X, _l, HF_LOC)                                                                             \
    ROW(X, _li, HF_LOCI)
#define HOT_FCMP_OP(X, mode, src) X(f_cmp##mode, src)
#define HOT_FLTS(X) HOT_FLT_MODES(X, HOT_FLT_OPS)
#define HOT_FCMPS(X) HOT_FLT_MODES(X, HOT_FCMP_OP)

#define X(name, src, op)                                                                           \
    static inline Status hot_##name(Regs *const r) { return hot_flt(r, src, op); }
HOT_FLTS(X)
#undef X

/* The popped SINGLE against the right operand: OPER_GT, OPER_EQ or OPER_LT. */
static inline uint8_t hot_frel(Regs *const r, const HotFsrc src)
{
    const Sngl b = hot_foperand(r, src);
    const int c = sngl_cmp(cell_u(r->sp++), b);
    return c > 0 ? OPER_GT : c == 0 ? OPER_EQ : OPER_LT;
}

#define X(name, src)                                                                               \
    static inline Status hot_##name(Regs *const r)                                                 \
    {                                                                                              \
        const uint8_t got = hot_frel(r, src);                                                      \
        const bool yes = got & hot_u8(r);                                                          \
        cell_set_i((--r->sp), yes ? -1 : 0);                                                       \
        return ST_OK;                                                                              \
    }
HOT_FCMPS(X)
#undef X

/* The CMPIFs: name, handler, right operand, its relation. */
#define HOT_CMPIFS(X)                                                                              \
    X(i, oper_i_cmpif, HOT_POPPED, hot_rel)                                                        \
    X(i_v, oper_i_cmpif_v, HOT_VAR, hot_rel)                                                       \
    X(i_u8, oper_i_cmpif_u8, HOT_U8, hot_rel)                                                      \
    X(f, oper_f_cmpif, HF_POPPED, hot_frel)                                                        \
    X(f_v, oper_f_cmpif_v, HF_VAR, hot_frel)                                                       \
    X(f_vi, oper_f_cmpif_vi, HF_VARI, hot_frel)                                                    \
    X(f_u8, oper_f_cmpif_u8, HF_U8, hot_frel)                                                      \
    X(f_f32, oper_f_cmpif_f32, HF_F32, hot_frel)                                                   \
    X(i_l, oper_i_cmpif_l, HOT_LOC, hot_rel)                                                       \
    X(f_l, oper_f_cmpif_l, HF_LOC, hot_frel)                                                       \
    X(f_li, oper_f_cmpif_li, HF_LOCI, hot_frel)

/* ---- one cell's ops: loads, unary ops, conversions -------------------------------------------- */

static inline Status hot_f_ld_u8(Regs *const r)
{
    const Sngl v = hot_foperand(r, HF_U8);
    cell_set_a((--r->sp), v);
    return ST_OK;
}

static inline Status hot_f_ld_vi(Regs *const r)
{
    const Sngl v = hot_foperand(r, HF_VARI);
    cell_set_a((--r->sp), v);
    return ST_OK;
}

static inline Status hot_f_ld_li(Regs *const r)
{
    const Sngl v = hot_foperand(r, HF_LOCI);
    cell_set_a((--r->sp), v);
    return ST_OK;
}

static inline Status hot_f_ld_pi(Regs *const r)
{
    cell_set_a((--r->sp), SNGL_PI);
    return ST_OK;
}

/* -0 stays 0. */
static inline Status hot_f_neg(Regs *const r)
{
    if (cell_u(r->sp) & ~SNGL_SIGN)
        cell_set_u(r->sp, cell_u(r->sp) ^ SNGL_SIGN);

    return ST_OK;
}

static inline Status hot_i_not(Regs *const r)
{
    cell_set_i(r->sp, ~cell_i(r->sp));
    return ST_OK;
}

static inline Status hot_drop(Regs *const r)
{
    r->sp++;
    return ST_OK;
}

static inline Status hot_i_tof(Regs *const r)
{
    cell_set_u(r->sp, fmth_from_i32(cell_i(r->sp)));
    return ST_OK;
}

/* Overflow at -2^31. */
static inline Status hot_i_neg(Regs *const r)
{
    if (cell_i(r->sp) == INT32_MIN)
        return E_OV;

    cell_set_i(r->sp, -cell_i(r->sp));
    return ST_OK;
}

/* Illegal function call past a LONG. */
static inline Status hot_f_toi(Regs *const r)
{
    const int32_t v = fmth_rint32(cell_u(r->sp));

    if (v == INT32_MIN && cell_u(r->sp) != SNGL_MIN_I32) /* -2^31 itself is one */
        return E_IQ;

    cell_set_a(r->sp, (uint32_t)v);
    return ST_OK;
}

/* A byte, 0..255: Illegal function call. */
static inline Status hot_f_tob(Regs *const r)
{
    const int32_t v = fmth_rint32(cell_u(r->sp));

    if (v != (int16_t)v || (uint32_t)v > 255)
        return E_IQ;

    cell_set_a(r->sp, (uint32_t)v);
    return ST_OK;
}

/* An address, 0..65535. */
static inline Status hot_f_toa(Regs *const r)
{
    const int32_t v = fmth_rint32(cell_u(r->sp));

    if ((uint32_t)v > UINT16_MAX)
        return E_IQ;

    cell_set_a(r->sp, (uint32_t)v);
    return ST_OK;
}

static inline Status hot_i_tob(Regs *const r) { return cell_u(r->sp) > 255 ? E_IQ : ST_OK; }
static inline Status hot_i_toa(Regs *const r) { return cell_u(r->sp) > 65535 ? E_IQ : ST_OK; }
static inline Status hot_i_chk16(Regs *const r)
{
    return cell_i(r->sp) != (int16_t)cell_i(r->sp) ? E_OV : ST_OK;
}
static inline Status hot_i_chk8(Regs *const r) { return cell_u(r->sp) > 255 ? E_OV : ST_OK; }

/* The one-byte ops that may fail: name; the rest (HOT_OPS) cannot. */
#define HOT_FAILS(X)                                                                               \
    X(i_neg, oper_i_neg)                                                                           \
    X(f_toi, oper_f_toi)                                                                           \
    X(f_tob, oper_f_tob)                                                                           \
    X(f_toa, oper_f_toa)                                                                           \
    X(i_tob, oper_i_tob)                                                                           \
    X(i_toa, oper_i_toa)                                                                           \
    X(i_chk16, exec_i_chk16)                                                                       \
    X(i_chk8, exec_i_chk8)                                                                         \
    X(d_add, dubl_add)                                                                             \
    X(d_sub, dubl_sub)                                                                             \
    X(d_mul, dubl_mul)                                                                             \
    X(d_div, dubl_div)

/* I.NEXT.UP or .DN at op, its cells from base (0, or the frame its twin's are in): its counter plus
   its step stored; *back, not past its limit (above it up, below it down). Illegal function call
   past an INT's range, nothing stored. */
static inline Status hot_next(const uint8_t *const op, const Addr base, const bool up, bool *const back)
{
    const Addr cell = base + load32(op + 1);
    int32_t n;

    if (__builtin_add_overflow((int32_t)rd32(cell), (int32_t)rd32(base + load32(op + 1 + VCELL)), &n))
        return E_IQ;

    wr32(cell, (uint32_t)n);
    const int32_t lim = (int32_t)rd32(base + load32(op + 1 + 2 * VCELL));
    *back = up ? n <= lim : n >= lim;
    return ST_OK;
}

/* The INT compare-and-branches (comp/fuse.c): name, the compare's right operand. */
#define HOT_JFCS(X)                                                                                \
    X(i_jfc, HOT_POPPED)                                                                           \
    X(i_jfc_v, HOT_VAR)                                                                            \
    X(i_jfc_u8, HOT_U8)                                                                            \
    X(i_jfc_i16, HOT_I16)                                                                          \
    X(i_jfc_l, HOT_LOC)

/* A compare-and-branch at r->ip (past its op): r->ip at its Jump; its compare true, so not taken. */
static inline bool hot_jfc(Regs *const r, const HotSrc src)
{
    const uint8_t got = hot_rel(r, src);
    return got & hot_u8(r);
}

/* ---- DOUBLE (num/double.c): a cell's eight bytes ---- */

enum : uint64_t { HOT_DSIGN = 1ull << 63 };

/* A DOUBLE's high dword: its sign, exponent and top of its significand. */
static inline uint32_t hot_dhi(const DCell *const c) { return (uint32_t)(cell_raw(c) >> 32); }

/* +0 or -0, by the cell's bits. A result's tests are the x87's own: its bits would go through an
   8-aligned stack temporary, and the frame realigned for it takes the loop's seventh register. */
static inline bool hot_dzero(const DCell *const c) { return !(cell_u(c) | hot_dhi(c) << 1); }

static inline Status hot_dld(Regs *const r, const bool local)
{
    const Addr cell = hot_cell(r, local);
    cell_put(--r->sp, load_cell(at(cell)));
    return ST_OK;
}

static inline Status hot_dst(Regs *const r, const bool local)
{
    const Addr cell = hot_cell(r, local);
    store_cell(at(cell), cell_get(r->sp++));
    return ST_OK;
}

static inline Status hot_d_ld_v(Regs *const r) { return hot_dld(r, false); }
static inline Status hot_d_st_v(Regs *const r) { return hot_dst(r, false); }
static inline Status hot_d_ld_l(Regs *const r) { return hot_dld(r, true); }
static inline Status hot_d_st_l(Regs *const r) { return hot_dst(r, true); }

static inline Status hot_d_ld_k(Regs *const r)
{
    cell_put(--r->sp, load_cell(r->ip));
    r->ip += sizeof(Cell);
    return ST_OK;
}

typedef enum { HD_ADD, HD_SUB, HD_MUL, HD_DIV } HotDop;

/* The top two DOUBLEs: the left op the right. Overflow; Division by zero, the divisor 0. */
static inline Status hot_dbl(Regs *const r, const HotDop op)
{
    if (op == HD_DIV && cell_d(r->sp) == 0) /* +0 and -0 */
        return E_DZ;

    const double b = cell_d(r->sp++);
    DCell *const top = r->sp;

    switch (op) {
    case HD_ADD:
        cell_set_d(top, cell_d(top) + b);
        break;

    case HD_SUB:
        cell_set_d(top, cell_d(top) - b);
        break;

    case HD_MUL:
        cell_set_d(top, cell_d(top) * b);
        break;

    case HD_DIV:
        cell_set_d(top, cell_d(top) / b);
        break;
    }

    return __builtin_fabs(cell_d(top)) <= __DBL_MAX__ ? ST_OK : E_OV; /* not NaN, not infinite */
}

static inline Status hot_d_add(Regs *const r) { return hot_dbl(r, HD_ADD); }
static inline Status hot_d_sub(Regs *const r) { return hot_dbl(r, HD_SUB); }
static inline Status hot_d_mul(Regs *const r) { return hot_dbl(r, HD_MUL); }
static inline Status hot_d_div(Regs *const r) { return hot_dbl(r, HD_DIV); }

/* -0 stays 0. */
static inline Status hot_d_neg(Regs *const r)
{
    if (!hot_dzero(r->sp))
        cell_set_raw(r->sp, cell_raw(r->sp) ^ HOT_DSIGN);

    return ST_OK;
}

/* The relation of the top two against the op's mask: -1 or 0, the low dword's. */
static inline Status hot_d_cmp(Regs *const r)
{
    const double b = cell_d(r->sp++);
    const double a = cell_d(r->sp);
    const uint8_t rel = a > b ? OPER_GT : a < b ? OPER_LT : OPER_EQ;
    cell_set_u(r->sp, rel & hot_u8(r) ? UINT32_MAX : 0);
    return ST_OK;
}

static inline Status hot_d_nz(Regs *const r)
{
    cell_set_u(r->sp, hot_dzero(r->sp) ? 0 : UINT32_MAX);
    return ST_OK;
}

static inline Status hot_i_tod(Regs *const r)
{
    cell_set_d(r->sp, cell_i(r->sp));
    return ST_OK;
}

static inline Status hot_f_tod(Regs *const r)
{
    cell_set_d(r->sp, cell_f(r->sp));
    return ST_OK;
}

static inline Status hot_d_tof(Regs *const r)
{
    cell_set_u(r->sp, sngl_bits((float)cell_d(r->sp)));
    return ST_OK;
}

/* ---- fused stores (comp/fuse.c): x = a op b, x = k, x = a in one op ---- */

/* An INT op and its store: x's cell, a's, then op's own operand; on an error r->ip past it all. */
static inline Status hot_int_st(Regs *const r, const HotSrc src, const HotOp op)
{
    const Addr x = hot_u32(r);
    DCell top;
    cell_set_a(&top, rd32(hot_u32(r)));

    Regs t = {r->ip, &top, r->fp};

    const Status st = hot_int(&t, src, op);
    r->ip = t.ip;

    if (st != ST_OK)
        return st;

    wr32(x, cell_u(&top));
    return ST_OK;
}

/* The INT ops a store fuses with: the op's name in both cases, its right operand, what it does. */
#define HOT_INT_STS(X)                                                                             \
    X(I_ADD_V, i_add_v, HOT_VAR, HOT_ADD)                                                          \
    X(I_SUB_V, i_sub_v, HOT_VAR, HOT_SUB)                                                          \
    X(I_MUL_V, i_mul_v, HOT_VAR, HOT_MUL)                                                          \
    X(I_DIV_V, i_div_v, HOT_VAR, HOT_DIV)                                                          \
    X(I_AND_V, i_and_v, HOT_VAR, HOT_AND)                                                          \
    X(I_OR_V, i_or_v, HOT_VAR, HOT_OR)                                                             \
    X(I_ADD_U8, i_add_u8, HOT_U8, HOT_ADD)                                                         \
    X(I_SUB_U8, i_sub_u8, HOT_U8, HOT_SUB)                                                         \
    X(I_MUL_U8, i_mul_u8, HOT_U8, HOT_MUL)                                                         \
    X(I_DIV_U8, i_div_u8, HOT_U8, HOT_DIV)                                                         \
    X(I_AND_U8, i_and_u8, HOT_U8, HOT_AND)                                                         \
    X(I_OR_U8, i_or_u8, HOT_U8, HOT_OR)                                                            \
    X(I_MOD_U8, i_mod_u8, HOT_U8, HOT_MOD)                                                         \
    X(I_ADD_I16, i_add_i16, HOT_I16, HOT_ADD)                                                      \
    X(I_SUB_I16, i_sub_i16, HOT_I16, HOT_SUB)                                                      \
    X(I_MUL_I16, i_mul_i16, HOT_I16, HOT_MUL)                                                      \
    X(I_DIV_I16, i_div_i16, HOT_I16, HOT_DIV)                                                      \
    X(I_AND_I16, i_and_i16, HOT_I16, HOT_AND)                                                      \
    X(I_OR_I16, i_or_i16, HOT_I16, HOT_OR)                                                         \
    X(I_MOD_I16, i_mod_i16, HOT_I16, HOT_MOD)

#define X(NAME, name, src, op)                                                                     \
    static inline Status hot_##name##_st(Regs *const r) { return hot_int_st(r, src, op); }
HOT_INT_STS(X)
#undef X

static inline Status hot_i_set_u8(Regs *const r)
{
    const Addr x = hot_u32(r);
    wr32(x, hot_u8(r));
    return ST_OK;
}

static inline Status hot_i_set_i16(Regs *const r)
{
    const Addr x = hot_u32(r);
    wr32(x, load16(r->ip));
    r->ip += 2;
    return ST_OK;
}

static inline Status hot_i_set_i32(Regs *const r)
{
    const Addr x = hot_u32(r);
    wr32(x, hot_u32(r));
    return ST_OK;
}

static inline Status hot_i_mov(Regs *const r)
{
    const Addr x = hot_u32(r);
    wr32(x, rd32(hot_u32(r)));
    return ST_OK;
}

/* fn on vm.ip and vm.sp: its error raised. */
[[gnu::always_inline]]
static inline void hot_op(Session *const S, Status (*const fn)(Regs *r))
{
    Regs r = {S->vm.ip, S->vm.sp, S->vm.fp};

    const Status st = fn(&r);
    S->vm.ip = r.ip;
    S->vm.sp = r.sp;
    fault_check(&S->fault, st);
}
#endif
