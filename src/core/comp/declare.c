/* A line's declarations, entered into the scopes as the line is entered.
 *
 * # How it works
 * The declarations go in as QBasic's editor does, so lines compiled before one know it: DEFtype,
 * DIM [SHARED] .. AS, CONST, SUB, FUNCTION, DECLARE, DEF FN and their parameters, SHARED, STATIC,
 * COMMON, TYPE's fields, OPTION BASE and EXPLICIT. n( an array is known in scope from there on.
 *
 * Each goes into the binding of decl.scope: the module's or the procedure being entered's. DEFtype
 * holds from its line to the file's end: each loading line's is an event (DefEvent), and
 * decl_deftype sets the DEFtypes for the line compiled.
 *
 * # Example
 *    DIM a(10) AS INTEGER     a is an INTEGER array from here on
 *
 * # asm structure (retired/asm32/comp/decl.asm)
 * | asm | here | |
 * |---|---|---|
 * | dc_reset | decl_reset | MIRROR |
 * | dc_line | decl_line | MIRROR; D1, D3 |
 * | dc_deft | decl_deftype | MIRROR |
 * | dc_item, dc_tail, dc_step | decl_item, decl_tail, decl_step | MIRROR |
 * | dc_proc | decl_proc(body, &name) | MIRROR; PK_*, 0 |
 * | dc_dfev, dc_redim, dc_shdim, dc_bind, dc_nam, dc_use, dc_arr, dc_ause, dc_bnd, dc_next | decl_defevent, decl_redimscope, decl_shareddim, decl_dim1, decl_name, decl_use, decl_array, decl_arrayuse, decl_bound, decl_next | MIRROR |
 * | dc_warn | decl_warning; repl_declare formats it | D4 |
 * | g_typ, g_fld | Decl.types, TypeDef.fields (TypeDef: T_NAM T_NF T_SIZE, Field: F_NAM F_ET F_SUB F_FIX F_OFF) | D2 |
 * | g_obase, g_oexp, g_obset, g_odim, g_ndev, g_dscope, g_dredim | decl.opts, baseset, dimmed, ndefev, scope, redim | D2 |
 * | g_dfev, TDEFEV, DEVSZ | Decl.defevs of DefEvent {line, deft[26]} | D2 |
 * | NDEV | none: the events grow | D5 |
 * | g_dast, g_etsz | decl_astype[5], decl_etsize[10] | MIRROR |
 * | g_dft0, g_dett | deft0, deftype | MIRROR |
 * | g_wpre .. g_wtail, g_wbuf | repl_warn (io/repl.c) | MOVED |
 * | lx.dproc, lx.ntyps, lx.dtype | decl.proc, decl.ntypes, decl.type | MOVED: lex's state before |
 *
 * - D1. The asm's reads g_cbuf; the C takes the body.
 * - D2. The tables live in Decl's arena: a TYPE holds its own fields; limits as the asm's.
 * - D3. It takes the tables, scopes and symbols it changes, and the line's place and loading
 *   flag; errors raise through Fault.
 * - D4. It names the statement; the REPL writes the warning.
 * - D5. No limit on the DEFtype events: as many as memory holds. Each imported module's first
 *   line is one.
 */
#include "comp/declare.h"
#include <string.h>
#include "comp/bind.h"
#include "comp/comp.h"
#include "comp/dfa.h"
#include "comp/export.h"
#include "comp/lexer.h"
#include "io/msg.h"
#include "mem/program.h"
#include "mem/scope.h"
#include "mem/symbols.h"
#include "num/double.h"

enum { DECL_CHUNK = 0x1000 };

/* decl_line's scan: where declarations go, and the body's cursor. */
typedef struct {
    Decl *d;
    Scop *sc;
    Symb *sy;
    uint32_t line;       /* the line entered */
    bool loading;        /* from a file: a DEFtype is an event */
    bool deft_only;      /* decl_defevents': the names' uses not noted */
    const uint8_t *body; /* the line entered's, its errors' places in it; null none */
    const uint8_t *at;
    bool priv;      /* the statement's PRIVATE */
    bool common;    /* the statement's a COMMON */
    uint32_t block; /* COMMON's block's name, the main's; 0 the blank block */
} DeclScan;

/* The scope of the procedure being entered, else its module's. */
static uint32_t decl_own(const Decl *const d) { return d->proc ? d->proc : d->module; }

const uint8_t decl_astype[5] = {ET_I2, ET_I4, ET_R4, ET_R8, ET_SD};
const uint8_t decl_etsize[10] = {0, 4, 4, 4, 8, 0, 2, 1, 1, 2};

static const uint8_t deft0[NLETTERS] = {
    ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4,
    ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4, ET_R4,
};
static const uint8_t deftype[5] = {ET_I2, ET_I4, ET_R4, ET_R8, ET_SD}; /* DEFINT .. DEFSTR */

uint8_t decl_xastype(const uint8_t tk1)
{
    return tk1 == TK1_SHORT ? ET_SH : tk1 == TK1_BYTE ? ET_BY : 0;
}

uint8_t decl_xdeftype(const uint8_t tk1)
{
    return tk1 == TK1_DEFSHORT ? ET_SH : tk1 == TK1_DEFBYTE ? ET_BY : 0;
}

const uint8_t *decl_item(const uint8_t *p)
{
    switch (*p) {
    case '"':
        for (p++; *p; p++)
            if (*p == '"')
                return p + 1;

        return p;

    case M_INT:
        return p + INT_TOKEN_SIZE;

    case M_VAR:
        return comp_skipname(p);

    case TK_X:
        return p + 2;

    default:
        return p + 1;
    }
}

const uint8_t *decl_paren(const uint8_t *p)
{
    if (*p != '(')
        return p;

    for (uint32_t n = 0;;) {
        const uint8_t c = *p;

        if (!c)
            return p;
        if (c == '(')
            n++;

        p = decl_item(p);

        if (c == ')' && !--n)
            return p;
    }
}

/* decl_int's scan: the CONSTs as procedure proc (0 none) of module sees them, the cursor. */
typedef struct {
    const Scop *sc;
    uint32_t module, proc;
    const uint8_t *p;
} IntScan;

/* The operators by precedence, the lowest first: + -, MOD, \, *. */
enum { INT_LEVELS = 4 };

static bool int_op(const uint8_t c, const uint32_t level)
{
    static const uint8_t ops[INT_LEVELS][2] = {{TK_PLUS, TK_MINUS}, {TK_MOD}, {'\\'}, {TK_MUL}};
    return c && (c == ops[level][0] || c == ops[level][1]);
}

static bool int_level(IntScan *s, uint32_t level, int64_t *v);

/* n, a CONST's known value, ( e ), or a signed one. */
static bool int_atom(IntScan *const s, int64_t *const v)
{
    const uint8_t c = *s->p;
    int32_t k;

    if (c == TK_MINUS || c == TK_PLUS) {
        s->p++;

        if (!int_atom(s, v))
            return false;

        *v = c == TK_MINUS ? -*v : *v;
        return true;
    }

    if (c == M_INT) {
        *v = (int32_t)load32(s->p + 1);
        s->p += INT_TOKEN_SIZE;
        return true;
    }

    if (c == '(') {
        s->p++;

        if (!int_level(s, 0, v) || *s->p != ')')
            return false;

        s->p++;
        return true;
    }

    if (c != M_VAR || !scop_conval(s->sc, s->module, s->proc, comp_nameof(s->p), &k))
        return false;

    *v = k;
    s->p = comp_skipname(s->p);
    return true;
}

/* The operands of level's operators and their results, left to right. */
static bool int_level(IntScan *const s, const uint32_t level, int64_t *const v)
{
    if (level == INT_LEVELS)
        return int_atom(s, v);
    if (!int_level(s, level + 1, v))
        return false;

    while (int_op(*s->p, level)) {
        const uint8_t op = *s->p++;
        int64_t r;

        if (!int_level(s, level + 1, &r) || (!r && (op == '\\' || op == TK_MOD)))
            return false;

        *v = op == TK_PLUS    ? *v + r
             : op == TK_MINUS ? *v - r
             : op == TK_MUL   ? *v * r
             : op == '\\'     ? *v / r
                              : *v % r;

        if (*v < INT32_MIN || *v > INT32_MAX)
            return false;
    }

    return true;
}

/* An integer constant at *p, as the declarations know one before any is compiled (comp/fold.c
   folds the rest): n and the CONSTs procedure proc (0 none) of module knows the values of, ( ),
   signs, + - * \ MOD. Its value, *p past it; false: not one, or past a LONG. */
static bool decl_int(
    const Scop *const sc,
    const uint32_t module,
    const uint32_t proc,
    const uint8_t **const p,
    int64_t *const v
)
{
    IntScan s = {sc, module, proc, *p};

    if (!int_level(&s, 0, v))
        return false;

    *p = s.p;
    return true;
}

const uint8_t *decl_dims(
    const Scop *const sc,
    const uint32_t module,
    const uint32_t proc,
    const uint8_t *p,
    const uint8_t base,
    FieldDim *const dims,
    uint8_t *const n
)
{
    if (*p != '(')
        return nullptr;

    p++;
    *n = 0;

    if (*p == ')') /* a dynamic array's */
        return p + 1;

    do {
        int64_t lo = base, hi;

        if (!decl_int(sc, module, proc, &p, &hi))
            return nullptr;
        if (*p == TK_TO) {
            p++;
            lo = hi;

            if (!decl_int(sc, module, proc, &p, &hi))
                return nullptr;
        }

        if (*n == MAXDIMS) {
            *n = MAXDIMS + 1;
            return nullptr;
        }

        const int64_t count = hi < lo ? 0 : hi - lo + 1; /* 0: Subscript out of range */
        dims[(*n)++] =
            (FieldDim){(int32_t)lo, count > TYPE_MAX ? TYPE_MAX + 1u : (uint32_t)count};
    } while (*p == ',' && p++);

    return *p == ')' ? p + 1 : nullptr;
}

/* The name at s (M_VAR), stepped past; *sfx its suffix, 0 none. */
static uint32_t decl_name(DeclScan *const ds, uint8_t *const sfx)
{
    const uint32_t n = comp_nameof(ds->at);

    if (sfx)
        *sfx = comp_suffixof(ds->at);

    ds->at = comp_skipname(ds->at);
    return n;
}

uint8_t decl_proc(const uint8_t *const body, const uint8_t **const name)
{
    const uint8_t *p = body;

    if (*p == M_INT)
        p += INT_TOKEN_SIZE;
    if (p[0] == TK_X && p[1] == TK1_PRIVATE)
        p += 2;

    const uint8_t c = *p++;

    if (c == TK_SUB || c == TK_FUNCTION) {
        if (*p != M_VAR)
            return 0;

        *name = p;
        return c == TK_SUB ? PK_SUB : PK_FUNC;
    }

    if (c == TK_END && (*p == TK_SUB || *p == TK_FUNCTION))
        return PK_END;

    return 0;
}

bool decl_tail(const uint8_t **const at)
{
    const uint8_t *p = *at;

    if (*p == M_INT)
        p += INT_TOKEN_SIZE;

    const uint8_t *start = p;
    bool open = false;

    for (;;) {
        uint8_t c = *p;

        if (c == 0)
            break;
        if (c == ':') {
            start = ++p;
            continue;
        }

        if (c == TK_REM) {
            open = true;
            break;
        }

        if (c == '"') { /* a string: open at the end? */
            for (p++; *p && *p != '"'; p++)
                ;
            if (!*p) {
                open = true;
                break;
            }

            p++;
            continue;
        }

        if (c == TK_DATA) {
            p = comp_skipdata(p + 1);

            if (!*p) {
                open = true;
                break;
            }

            start = ++p;
            continue;
        }

        p = decl_item(p);
    }

    *at = start;
    return open;
}

const uint8_t *decl_step(const uint8_t *p)
{
    if (*p != '.' && (uint8_t)(*p - '0') >= 10)
        return decl_item(p);
    for (;;) {
        uint8_t c = *++p;

        if (c == '.')
            continue;
        if (c == 'E' || c == 'D') {
            if (p[1] == '+' || p[1] == '-')
                p++;

            continue;
        }

        if (c == '#' || c == '!')
            return p + 1;
        if ((uint8_t)(c - '0') >= 10)
            return p;
    }
}

/* Error code at p in the line entered. */
[[noreturn]]
static void decl_fail_at(const DeclScan *const ds, const uint8_t *const p, const uint8_t code)
{
    const uint32_t at = ds->body ? (uint32_t)(p - ds->body) : FAULT_KEEP;
    fault_raise(ds->d->fault, (Failure){.code = code, .at = at, .line = FAULT_KEEP});
}

/* OPTION DISABLE's words QB's for devices, the reader's to apply (io/repl.c). */
static void decl_disable(const DeclScan *const ds)
{
    uint64_t off[8] = {};
    const uint8_t *bad;

    if (lexr_disable(ds->at, off, &bad) != DISABLE_BAD)
        return;

    const uint32_t at = ds->body ? (uint32_t)(bad - ds->body) : FAULT_KEEP;
    const Failure e = {.code = E_SN, .dg = DG_SYNTAX_ERROR_DISABLE, .at = at, .line = FAULT_KEEP};
    fault_raise(ds->d->fault, e);
}

/* Error code at the scan's cursor. */
[[noreturn]]
static void decl_fail(const DeclScan *const ds, const uint8_t code)
{
    decl_fail_at(ds, ds->at, code);
}

/* The TYPE named at the cursor, past it. TYPE not defined: no TYPE's name; Type mismatch: a
   Quickr record QBasic can't use. */
static uint32_t decl_record(DeclScan *const ds)
{
    const uint8_t *const at = ds->at;
    const uint32_t t = symb_name(ds->sy, decl_name(ds, nullptr))->rec;

    if (!t)
        decl_fail_at(ds, at, E_TND);

    if (decl_type(ds->d, t)->alien) {
        const uint32_t off = ds->body ? (uint32_t)(at - ds->body) : FAULT_KEEP;
        fault_raise(
            ds->d->fault,
            (Failure){
                .code = E_TM,
                .dg = DG_TYPE_MISMATCH_QUICKR,
                .at = off,
                .line = FAULT_KEEP,
            }

        );
    }

    return t;
}

/* The name n at p declared by the module, NM_PRIV by PRIVATE: an imported one's * binding dropped.
   Duplicate definition: another the module binds. */
static void decl_mine(const DeclScan *const ds, const uint8_t *const p, const uint32_t n)
{
    if (!bind_own(ds->sc, ds->sy, n))
        decl_fail_at(ds, p, E_RD);
    if (ds->priv)
        symb_name(ds->sy, n)->flags |= NM_PRIV;
}

/* Room in the array *t of n used, *cap, each size bytes, for one more. */
static void decl_room(
    DeclScan *const ds,
    void **const t,
    const uint32_t n,
    uint32_t *const cap,
    const size_t size
)
{
    if (n < *cap)
        return;

    const uint32_t cap2 = *cap ? *cap * 2 : 8;
    void *const g = arena_grow(&ds->d->arena, *t, *cap * size, cap2 * size);

    if (!g)
        decl_fail(ds, E_OM);

    *t = g;
    *cap = cap2;
}

void decl_init(Decl *const d, Fault *const f)
{
    arena_init(&d->arena, DECL_CHUNK);
    btab_init(&d->types, sizeof(TypeDef));
    d->fault = f;
}

void decl_reset(Decl *const d, Scop *const sc, Symb *const sy)
{
    arena_reset(&d->arena);
    *d = (Decl){.arena = d->arena, .fault = d->fault, .top = UINT32_MAX};
    btab_init(&d->types, sizeof(TypeDef));

    memcpy(sy->deft, deft0, NLETTERS);
    scop_reset(sc);

    for (uint32_t i = sy->nnames; i-- > 1;) {
        Name *const n = symb_name(sy, i);
        n->flags &= NM_FN;
        n->rec = 0;
        n->proc = 0;
        *symb_alias(sy, i) = 0;
    }
}

/* A loading line's DEFtype: the DEFtypes from it on, an event at its place. */
static void decl_defevent(DeclScan *const ds)
{
    Decl *const d = ds->d;

    if (!ds->loading)
        return;

    uint32_t n = d->ndefev;

    if (!n || d->defevs[n - 1].line != ds->line) {
        decl_room(ds, (void **)&d->defevs, n, &d->defcap, sizeof *d->defevs);
        n = ++d->ndefev;
    }

    d->defevs[n - 1].line = ds->line;
    memcpy(d->defevs[n - 1].deft, ds->sy->deft, NLETTERS);
}

void decl_deftype(const Decl *const d, Symb *const sy, const uint32_t line)
{
    const uint8_t *from = deft0;

    for (uint32_t i = 0; i < d->ndefev && line >= d->defevs[i].line; i++)
        from = d->defevs[i].deft;

    memcpy(sy->deft, from, NLETTERS);
}

/* Name n an array known in scope from here on. */
static void decl_array(DeclScan *const ds, const uint32_t n, const uint32_t scope)
{
    scop_bind(ds->sc, scope | SC_ARR, n);
}

/* A procedure's REDIM of a name the module shares with it: the module's array. */
static void decl_redimscope(DeclScan *const ds, const uint32_t n)
{
    if (!ds->d->redim || !sc_is_proc(ds->d->scope))
        return;

    const Binding *const own = scop_get(ds->sc, ds->d->scope, n);
    const Binding *const module = scop_get(ds->sc, ds->d->module, n);
    const bool shared = (own && own->flags & BF_REF) || (module && module->flags & BF_SHR);

    if (shared)
        ds->d->scope = ds->d->module;
}

/* A procedure's DIM of a name the module shares: Duplicate definition (QB45's, PDS's). */
static void decl_shareddim(DeclScan *const ds, const uint32_t n)
{
    if (sc_is_proc(ds->d->scope) && scop_mshr(ds->sc, ds->d->module, n))
        decl_fail(ds, E_RD);
}

static void decl_as(DeclScan *ds, Binding *b, uint32_t n, bool arr);

/* One of DIM's names, a parameter: its binding, ( ) an array's, AS type [* n]. */
static void decl_dim1(DeclScan *const ds, const uint32_t n)
{
    Binding *const b = scop_bind(ds->sc, ds->d->scope, n);
    const bool arr = *ds->at == '(';

    if (arr) {
        decl_array(ds, n, ds->d->scope);
        int32_t depth = 0; /* to the ')' that closes it */
        do {
            const uint8_t c = *ds->at;

            if (!c)
                return;
            if (c == '(')
                depth++;
            if (c == ')')
                depth--;

            ds->at = decl_item(ds->at);
        } while (depth);
    }

    decl_as(ds, b, n, arr);
    b->shapes |= arr ? BS_ARRAY : BS_SCALAR;
}

/* AS type [* n] at ds.at, name n's: its binding b's, the array's when arr. */
static void decl_as(DeclScan *const ds, Binding *const b, const uint32_t n, const bool arr)
{
    if (*ds->at != TK_AS)
        return;
    if (b->flags == BF_USE) /* used with a suffix before */
        decl_fail(ds, E_ASF);

    const uint8_t c = ds->at[1];

    if (c == M_VAR) { /* AS a TYPE: a record, its array */
        ds->at++;
        b->rec[arr] = decl_record(ds);
        symb_name(ds->sy, n)->flags |= NM_REC;
        return;
    }

    if (c == TK_X) {
        const uint8_t et = decl_xastype(ds->at[2]);

        if (!et)
            return;

        ds->at += 3;
        b->et[arr] = et;
        return;
    }

    const uint8_t i = c - TK_INTEGER;

    if (i > TK_STRING - TK_INTEGER)
        return;

    ds->at += 2;
    b->et[arr] = decl_astype[i];

    if (*ds->at != TK_MUL) /* STRING * n */
        return;

    ds->at++;

    if (*ds->at != M_INT)
        return;

    b->fix[arr] = (uint16_t)load32(ds->at + 1);
    ds->at = decl_item(ds->at);
}

/* ( [BYVAL] n[()] [AS type] {, ..} ): as DIM's. The first one's why Quickr can't pass it
   (comp/export.h), EW_NONE none. */
static ExpWhy decl_params(DeclScan *const ds)
{
    ExpWhy why = EW_NONE;

    if (*ds->at != '(')
        return why;

    ds->at++;

    for (;;) {
        if (*ds->at == TK_BYVAL)
            ds->at++;
        if (*ds->at != M_VAR)
            return why;

        const uint32_t n = decl_name(ds, nullptr);
        const bool arr = *ds->at == '(';
        decl_dim1(ds, n); /* an array by its elements: a Quickr list is a dynamic array */
        why = why ? why : expo_value_why(ds->d, scop_get(ds->sc, ds->d->scope, n), arr);

        if (*ds->at != ',')
            return why;

        ds->at++;
    }
}

/* Types a and b (ET_*, ET_REC + t) the same: two TYPEs laid out the same, field by field. */
static bool decl_sametype(const Decl *const d, const uint32_t a, const uint32_t b)
{
    if (a == b)
        return true;
    if (a < ET_REC || b < ET_REC)
        return false;

    const TypeDef *const s = decl_type(d, a - ET_REC), *const t = decl_type(d, b - ET_REC);

    if (s->nfld != t->nfld || s->size != t->size)
        return false;

    for (uint32_t i = 0; i < s->nfld; i++) {
        const Field *const f = &s->fields[i], *const g = &t->fields[i];

        if (f->name != g->name || f->off != g->off || f->fix != g->fix || f->ndim != g->ndim ||
            f->dyn != g->dyn || !decl_sametype(d, decl_fieldtype(f), decl_fieldtype(g)))
            return false;

        for (uint32_t k = 0; k < f->ndim; k++)
            if (memcmp(decl_fielddim(d, f, k), decl_fielddim(d, g, k), sizeof(FieldDim)))
                return false;
    }

    return true;
}

/* COMMON's name n at p, its suffix sfx, an array's: the variable at its place in its block, the
   module's next. Another module's: n stands for it. Type mismatch: not of its type. */
static void decl_join(
    DeclScan *const ds,
    const uint8_t *const p,
    const uint32_t n,
    const uint8_t sfx,
    const bool arr
)
{
    Decl *const d = ds->d;

    if (!ds->loading) /* typed: the main's alone */
        return;

    Binding *const b = scop_get(ds->sc, d->module, n);
    const uint32_t type = b->rec[arr]  ? ET_REC + b->rec[arr]
                          : b->et[arr] ? b->et[arr]
                          : sfx        ? comp_suffix(sfx)
                                       : ds->sy->deft[symb_text(ds->sy, n)[1] - 'A'];
    CmnVar *v = d->cmn;
    const CmnVar *const end = d->cmn + d->ncmn;

    while (v < end && (v->block != ds->block || v->scope == d->module))
        v++;

    if (v == end) {
        decl_room(ds, (void **)&d->cmn, d->ncmn, &d->cmncap, sizeof *d->cmn);
        d->cmn[d->ncmn++] = (CmnVar){
            .block = ds->block,
            .name = n,
            .type = type,
            .scope = d->module,
            .fix = b->fix[arr],
            .array = arr,
        };

        return;
    }

    v->scope = d->module;

    if (v->array != arr || v->fix != b->fix[arr] || !decl_sametype(d, v->type, type))
        decl_fail_at(ds, p, E_TM);
    if (type >= ET_REC) /* its TYPE the first's */
        b->rec[arr] = v->type - ET_REC;

    bind_common(ds->sc, ds->sy, n, v->name);
}

/* DIM's names, flags their bindings'. */
static void decl_dimlist(DeclScan *const ds, const uint16_t flags)
{
    for (;;) {
        if (*ds->at != M_VAR)
            return;

        const uint8_t *const at = ds->at;
        uint8_t sfx;
        const uint32_t n = decl_name(ds, &sfx);
        const bool arr = *ds->at == '(';

        if (arr)
            ds->d->dimmed = true;
        if (!ds->d->redim && !sc_is_proc(ds->d->scope))
            decl_mine(ds, at, n);

        const uint32_t scope = ds->d->scope;
        decl_redimscope(ds, n);
        decl_shareddim(ds, n);
        Binding *const b = scop_bind(ds->sc, ds->d->scope, n);
        b->flags |= flags;
        decl_dim1(ds, n);
        ds->d->scope = scope;

        if (flags & BF_PUB && !b->et[arr] && !b->rec[arr]) /* its type, whoever imports it */
            b->et[arr] = sfx ? comp_suffix(sfx) : ds->sy->deft[symb_text(ds->sy, n)[1] - 'A'];
        if (ds->common)
            decl_join(ds, at, n, sfx, arr);

        if (*ds->at != ',')
            return;

        ds->at++;
    }
}

/* TYPE t: its fields from here. */
static void decl_typedef(DeclScan *const ds)
{
    if (ds->at[1] != M_VAR)
        return;

    ds->at++;
    decl_mine(ds, ds->at, comp_nameof(ds->at));
    const uint32_t n = decl_name(ds, nullptr);

    Decl *const d = ds->d;

    if (!d->types.n && !btab_add(&d->types, &d->arena)) /* 0: none */
        decl_fail(ds, E_OM);

    TypeDef *const td = btab_add(&d->types, &d->arena);

    if (!td)
        decl_fail(ds, E_OM);

    const uint32_t t = ++d->ntypes;
    d->type = t;
    symb_name(ds->sy, n)->rec = t;
    *td = (TypeDef){.name = n};
}

/* Field f's fixed array, ours: its dimensions, nd of them, on Decl.dims; its elements. Subscript out
   of range: a bound past the other; errors at name, the field's. */
static uint32_t decl_fielddims(
    DeclScan *const ds,
    Field *const f,
    const FieldDim *const dims,
    const uint8_t nd,
    const uint8_t *const name
)
{
    Decl *const d = ds->d;
    uint64_t elems = 1;
    f->ndim = nd;
    f->dim = (uint16_t)d->ndims;

    for (uint32_t k = 0; k < nd; k++) {
        if (!dims[k].count)
            decl_fail_at(ds, name, E_BS);
        if (d->ndims > UINT16_MAX)
            decl_fail(ds, E_OM);

        decl_room(ds, (void **)&d->dims, d->ndims, &d->dimcap, sizeof *d->dims);
        d->dims[d->ndims++] = dims[k];
        elems *= dims[k].count;

        if (elems > TYPE_MAX)
            decl_fail_at(ds, name, E_OM);
    }

    d->dimmed = true;
    return (uint32_t)elems;
}

/* Offset off on the list *t of *n, room *cap. */
static void decl_offset(
    DeclScan *const ds,
    uint32_t **const t,
    uint32_t *const n,
    uint32_t *const cap,
    const uint32_t off
)
{
    decl_room(ds, (void **)t, *n, cap, sizeof **t);
    (*t)[(*n)++] = off;
}

/* Field f's STRINGs and dynamic arrays, of elems elements of size bytes, on td's lists: a STRING's
   Desc, a dynamic array's cell, a record's own. */
static void decl_fielddeep(
    DeclScan *const ds,
    TypeDef *const td,
    const Field *const f,
    const uint32_t elems,
    const uint32_t size
)
{
    if (f->dyn) { /* its elements' are in its data */
        decl_offset(ds, &td->slots, &td->nslot, &td->slotcap, f->off);
        return;
    }

    const TypeDef *const sub = f->sub ? decl_type(ds->d, f->sub) : nullptr;

    for (uint32_t k = 0; k < elems; k++) {
        const uint32_t at = f->off + k * size;

        if (!sub && f->et == ET_SD && !f->fix)
            decl_offset(ds, &td->strs, &td->nstr, &td->strcap, at);
        for (uint32_t i = 0; sub && i < sub->nstr; i++)
            decl_offset(ds, &td->strs, &td->nstr, &td->strcap, at + sub->strs[i]);
        for (uint32_t i = 0; sub && i < sub->nslot; i++)
            decl_offset(ds, &td->slots, &td->nslot, &td->slotcap, at + sub->slots[i]);
    }
}

/* In a TYPE: f[(bounds)] AS type [* n]; the bounds ours, STRING alone ours. */
static void decl_field(DeclScan *const ds)
{
    const uint32_t t = ds->d->type;

    if (!t)
        return;

    const uint8_t *const name = ds->at;
    const uint32_t n =
        symb_name_in(ds->sy, 0, decl_name(ds, nullptr)); /* the main's: any module's */
    FieldDim dims[MAXDIMS];
    uint8_t nd = 0;
    const bool paren = *ds->at == '(';

    if (paren) {
        const uint8_t *const past = decl_dims(
            ds->sc,
            ds->d->module,
            ds->d->proc,
            ds->at,
            decl_base(ds->d, ds->d->module),
            dims,
            &nd
        );

        if (nd > MAXDIMS)
            decl_fail_at(ds, name, E_TMD);
        if (!past)
            return;

        ds->at = past;
    }

    if (*ds->at != TK_AS)
        return;
    TypeDef *const td = btab_at(&ds->d->types, t);
    decl_room(ds, (void **)&td->fields, td->nfld, &td->cap, sizeof *td->fields);
    Field *const f = &td->fields[td->nfld++];
    *f = (Field){.name = n, .off = td->size, .dyn = paren && !nd}; /* at its end */
    const uint32_t elems = decl_fielddims(ds, f, dims, nd, name);
    uint32_t size;
    const uint8_t c = ds->at[1];

    if (c == M_VAR) { /* another TYPE's */
        ds->at++;
        f->sub = decl_record(ds);
        size = decl_type(ds->d, f->sub)->size;
    } else if (c == TK_X) {
        f->et = decl_xastype(ds->at[2]);

        if (!f->et)
            return;

        size = decl_etsize[f->et];
    } else {
        const uint8_t i = c - TK_INTEGER;

        if (i > TK_STRING - TK_INTEGER)
            return;

        f->et = decl_astype[i];
        size = decl_etsize[f->et];
        ds->at += 2;

        if (f->et == ET_SD) {
            size = DSZ; /* STRING alone: its Desc */

            if (*ds->at == TK_MUL && ds->at[1] == M_INT) { /* STRING * n */
                f->fix = (uint16_t)load32(ds->at + 2);
                size = f->fix;

                if (!size)
                    decl_fail(ds, E_IQ);
            }
        }
    }

    if (f->dyn && f->fix) /* STRING * n elements: not a dynamic field's */
        decl_fail_at(ds, name, E_TM);
    if (f->dyn)
        size = sizeof(ArrSlot);
    if (td->size + (uint64_t)size * elems > TYPE_MAX)
        decl_fail_at(ds, name, E_OM);

    decl_fielddeep(ds, td, f, elems, size);
    td->size += size * elems;
}

uint32_t decl_newtype(Decl *const d, Symb *const sy, const uint32_t name)
{
    const DeclScan ds = {.d = d, .sy = sy};

    if (!d->types.n && !btab_add(&d->types, &d->arena))
        decl_fail(&ds, E_OM);

    TypeDef *const td = btab_add(&d->types, &d->arena);

    if (!td)
        decl_fail(&ds, E_OM);

    *td = (TypeDef){.name = name};

    return ++d->ntypes;
}

void decl_newfield(
    Decl *const d,
    const uint32_t t,
    const uint32_t name,
    const uint32_t et,
    const uint8_t ndim,
    const uint32_t *const counts,
    const bool dyn
)
{
    DeclScan ds = {.d = d};

    TypeDef *const td = btab_at(&d->types, t);
    decl_room(&ds, (void **)&td->fields, td->nfld, &td->cap, sizeof *td->fields);
    Field *const f = &td->fields[td->nfld++];
    *f = (Field){
        .name = name,
        .et = et >= ET_REC ? 0 : et,
        .sub = et >= ET_REC ? et - ET_REC : 0,
        .off = td->size,
        .dyn = dyn,
    };

    FieldDim dims[MAXDIMS];

    for (uint8_t k = 0; k < ndim; k++)
        dims[k] = (FieldDim){.count = counts[k]};

    const uint32_t elems = ndim ? decl_fielddims(&ds, f, dims, ndim, nullptr) : 1;
    const uint32_t size = dyn              ? sizeof(ArrSlot)
                          : f->sub         ? decl_type(d, f->sub)->size
                          : f->et == ET_SD ? DSZ
                                           : decl_etsize[f->et];

    if (td->size + (uint64_t)size * elems > TYPE_MAX)
        decl_fail(&ds, E_OM);

    decl_fielddeep(&ds, td, f, elems, size);
    td->size += size * elems;
}

/* The module being entered's DO_* (its file's), room made for it. */
static uint8_t *decl_opt(DeclScan *const ds)
{
    Decl *const d = ds->d;
    const uint32_t m = d->module & ~SC_MOD;

    while (m >= d->optcap)
        decl_room(ds, (void **)&d->opts, d->optcap, &d->optcap, sizeof *d->opts);
    for (; d->nopts <= m; d->nopts++)
        d->opts[d->nopts] = 0;

    return &d->opts[m];
}

/* OPTION BASE n, OPTION EXPLICIT: the file's. OPTION DISABLE: the reader's, checked. */
static void decl_option(DeclScan *const ds)
{
    decl_disable(ds);

    if (ds->at[1] == TK_X && ds->at[2] == TK1_EXPLICIT) {
        *decl_opt(ds) |= DO_EXPLICIT;
        return;
    }

    if (ds->at[1] != TK_BASE || ds->at[2] != M_INT)
        return;
    if (load32(ds->at + 3) > 1 || ds->d->baseset) /* 0 or 1, once, before any DIM */
        decl_fail(ds, E_SN);
    if (ds->d->dimmed)
        decl_fail(ds, E_AAD);

    *decl_opt(ds) |= ds->at[3] ? DO_BASE1 : 0;
    ds->d->baseset = true;
    ds->at += 2 + INT_TOKEN_SIZE;
}

/* A FUNCTION's AS type [()], ours, past its parameters: its name n's in its own scope, () an array's.
   The definition's (define) is the type, BF_RES; a DECLARE's holds only until it. */
static void decl_result(DeclScan *const ds, const uint32_t n, const bool define)
{
    Binding *const b = scop_bind(ds->sc, n, n);

    if (*ds->at == ')')
        ds->at++;
    if (define) {
        memset(b->et, 0, sizeof b->et);
        memset(b->rec, 0, sizeof b->rec);
        memset(b->fix, 0, sizeof b->fix);
        b->flags |= BF_RES;
    }

    if (*ds->at == TK_AS && (define || !(b->flags & BF_RES)))
        decl_as(ds, b, n, *decl_item(ds->at + 1) == '(');
}

/* DECLARE SUB|FUNCTION n [CDECL] [ALIAS "x"]: its flag; its parameters in its own scope. In a
   native module, one with CDECL is the module's own procedure, its code the extension's: exported
   as a SUB or FUNCTION it defines would be. */
static void decl_declare(DeclScan *const ds)
{
    ds->at++;
    const uint8_t flag = *ds->at == TK_SUB ? NM_SUB : *ds->at == TK_FUNCTION ? NM_FUNC : 0;

    if (!flag)
        return;

    ds->at++;

    if (*ds->at != M_VAR)
        return;

    const uint8_t *const at = ds->at;
    const uint32_t n = decl_name(ds, nullptr);
    const bool cdecl = ds->at[0] == TK_X && ds->at[1] == TK1_CDECL;

    if (cdecl)
        ds->at += 2;
    if (ds->at[0] == TK_X && ds->at[1] == TK1_ALIAS && ds->at[2] == '"')
        ds->at = decl_item(ds->at + 2);
    if (cdecl && ds->d->native) {
        decl_mine(ds, at, n);
        scop_bind(ds->sc, ds->d->module, n)->flags |= BF_PROC;
    }

    symb_name(ds->sy, n)->flags |= flag;
    ds->d->scope = n;
    decl_params(ds);

    if (flag == NM_FUNC)
        decl_result(ds, n, false);
}

/* DEF FNn (params): their types; its name its own. */
static void decl_deffn(DeclScan *const ds)
{
    ds->at++;

    if (*ds->at != M_VAR)
        return;

    const uint32_t n = decl_name(ds, nullptr);
    ds->d->scope = n;
    scop_bind(ds->sc, ds->d->scope, n);
    decl_params(ds);
}

void decl_enter(Decl *const d, const uint32_t proc)
{
    d->proc = proc;
    d->scope = decl_own(d);
    d->type = 0;
}

void decl_main(Decl *const d, Symb *const sy)
{
    d->module = 0;
    decl_enter(d, 0);
    decl_deftype(d, sy, d->top - 1);
}

/* SUB n, FUNCTION n: in it from here. */
static void decl_subfn(DeclScan *const ds, const uint8_t flag)
{
    ds->at++;

    if (*ds->at != M_VAR)
        return;

    decl_mine(ds, ds->at, comp_nameof(ds->at));
    const uint32_t n = decl_name(ds, nullptr);
    symb_name(ds->sy, n)->flags |= flag;
    scop_bind(ds->sc, ds->d->module, n)->flags |= BF_PROC;
    ds->d->proc = n;
    ds->d->scope = n;
    uint32_t verdict = decl_params(ds); /* as Quickr sees it (comp/export.h) */

    if (flag == NM_FUNC) {
        const uint8_t *const as = ds->at + (*ds->at == ')');
        const bool arr = *as == TK_AS && *decl_item(as + 1) == '(';
        decl_result(ds, n, true);
        const ExpWhy res = arr ? EW_ARRAY : expo_value_why(ds->d, scop_get(ds->sc, n, n), false);
        verdict = verdict ? verdict : res * EXP_RESULT;
    }

    scop_get(ds->sc, ds->d->module, n)->val = (int32_t)verdict;
}

/* SHARED (BF_REF), STATIC (BF_STAT) n[()] [AS t] {, ..} */
static void decl_shared(DeclScan *const ds, const uint8_t flag)
{
    ds->at++;

    for (;;) {
        if (*ds->at != M_VAR)
            return;

        const uint32_t n = decl_name(ds, nullptr);

        if (flag == BF_STAT) /* its ( ), AS type as DIM's */
            decl_dim1(ds, n);
        else if (*ds->at == '(')
            decl_array(ds, n, decl_own(ds->d));

        scop_bind(ds->sc, decl_own(ds->d), n)->flags |= flag;

        for (;;) { /* past ( ) and AS type, a TYPE's name one defined */
            const uint8_t c = *ds->at;

            if (!c || c == ':')
                return;
            if (c == ',')
                break;

            if (c == TK_AS && ds->at[1] == M_VAR) {
                ds->at++;
                decl_record(ds);
            } else
                ds->at = decl_item(ds->at);
        }

        ds->at++;
    }
}

/* DEFtype l[-l] {, l[-l]}; DEFSHORT and DEFBYTE ours. */
static void decl_deflist(DeclScan *const ds, const uint8_t et)
{
    ds->d->deft = true;

    for (;;) {
        if (*ds->at != M_VAR)
            return;

        const uint32_t first = upcase(ds->at[2]) - 'A';
        uint32_t last = first;
        ds->at = decl_item(ds->at);

        if (*ds->at == TK_MINUS) {
            ds->at++;

            if (*ds->at != M_VAR)
                return;

            last = upcase(ds->at[2]) - 'A';
            ds->at = decl_item(ds->at);
        }

        if (last >= NLETTERS)
            return;
        for (uint32_t i = first; i <= last; i++)
            ds->sy->deft[i] = et;

        decl_defevent(ds);

        if (*ds->at != ',')
            return;

        ds->at++;
    }
}

/* COMMON [SHARED] [/b/]: as DIM's, each name joined to its block's variable at its place. */
static void decl_common(DeclScan *const ds)
{
    ds->at += 2;
    ds->d->scope = ds->d->module;
    const bool shared = *ds->at == TK_SHARED;
    ds->block = 0;

    if (shared)
        ds->at++;
    if (*ds->at == TK_DIV) {
        const uint8_t *const name = ds->at + 1;

        if (*name != M_VAR)
            return;

        ds->block = symb_find_name(ds->sy, 0, name + 2, name[1]);
        ds->at = comp_skipname(name);

        if (*ds->at != TK_DIV)
            return;

        ds->at++;
    }

    ds->common = true;
    decl_dimlist(ds, shared ? BF_SHR : 0);
    ds->common = false;
}

/* DIM [SHARED] n[( )] [AS type] {, ..} */
static void decl_dim(DeclScan *const ds, const bool redim)
{
    ds->d->redim = redim;
    ds->at++;
    const bool shared = *ds->at == TK_SHARED;
    const bool public =
        ds->at[0] == TK_X && ds->at[1] == TK1_PUBLIC; /* ours: DIM SHARED, exported */

    ds->at += shared ? 1 : public ? 2 : 0;
    ds->d->scope = shared || public ? ds->d->module : decl_own(ds->d);
    decl_dimlist(ds, shared ? BF_SHR : public ? BF_SHR | BF_PUB : 0);
}

/* CONST n = e {, n = e} */
static void decl_const(DeclScan *const ds)
{
    ds->at++;

    for (;;) {
        if (*ds->at != M_VAR)
            return;

        uint8_t sfx;
        const uint8_t *const at = ds->at;
        const uint32_t n = decl_name(ds, &sfx);

        if (*ds->at != TK_EQ)
            return;
        if (!ds->d->proc)
            decl_mine(ds, at, n);

        ds->at++;
        const uint8_t *const value = ds->at;
        uint8_t et = ET_I4; /* the value's type: its items' */
        int32_t depth = 0;

        for (;;) {
            const uint8_t c = *ds->at;

            if (!c || c == ':' || (!depth && c == ','))
                break;
            if (c == '(')
                depth++;
            if (c == ')')
                depth--;
            if (c == '"')
                et = ET_SD;
            if ((c == '.' || is_digit(c)) &&
                et != ET_SD) { /* a number's spelling: a DOUBLE's by D, # or digits */
                uint8_t kind;
                const uint8_t *p = ds->at;

                dubl_in(ds->d->fault, &p, &kind);
                et = kind == DK_DBL || et == ET_R8 ? ET_R8 : ET_R4;
                ds->at = p;
                continue;
            }

            if (c == TK_DIV && et != ET_SD && et != ET_R8)
                et = ET_R4;

            ds->at = decl_item(ds->at);
        }

        if (ds->d->proc &&
            scop_mshr(ds->sc, ds->d->module, n)) /* a procedure's of a DIM SHARED name */
            decl_fail(ds, E_SN);

        Binding *const b = scop_bind(ds->sc, decl_own(ds->d), n);
        b->flags |= BF_CON;

        if (!ds->d->proc)
            b->flags |= BF_SHR; /* the module's: every procedure's */
        if (sfx)
            et = comp_suffix(sfx);

        b->et[0] = et;
        const uint8_t *q = value;
        int64_t v;
        const bool known =
            et != ET_SD && decl_int(ds->sc, ds->d->module, ds->d->proc, &q, &v) && q == ds->at;
        b->flags = (uint16_t)((b->flags & ~BF_VAL) | (known ? BF_VAL : 0));
        b->val = known ? (int32_t)v : 0;

        if (*ds->at != ',')
            return;

        ds->at++;
    }
}

/* The name at p used: with a suffix and no binding in decl.proc's scope, one of BF_USE. */
static void decl_use(DeclScan *const ds, const uint8_t *const p)
{
    const uint32_t n = comp_nameof(p);

    if (!comp_suffixof(p) || scop_get(ds->sc, decl_own(ds->d), n))
        return;

    scop_bind(ds->sc, decl_own(ds->d), n)->flags = BF_USE;
}

/* The name at p: followed by (, an array known in decl.proc's scope. */
static void decl_arrayuse(DeclScan *const ds, const uint8_t *const p)
{
    if (*comp_skipname(p) == '(')
        decl_array(ds, comp_nameof(p), decl_own(ds->d));
}

/* The name at p r.f..: its text to a dot a record's, ours. */
static bool decl_recpath(DeclScan *const ds, const uint8_t *const p)
{
    for (uint8_t i = 1; i < p[1]; i++)
        if (p[2 + i] == '.' &&
            symb_name(ds->sy, symb_find_name(ds->sy, sc_number(ds->d->module), p + 2, i))->flags &
                NM_REC)
            return true;

    return false;
}

/* LBOUND or UBOUND at p: of an array known in decl.proc's scope, or one the module shares; a
   record's array field the compiler's to check. */
static void decl_bound(DeclScan *const ds, const uint8_t *const p)
{
    if (p[1] != '(' || p[2] != M_VAR || decl_recpath(ds, p + 2))
        return;

    const uint32_t n = comp_nameof(p + 2);
    const uint32_t module = ds->d->module;

    if (scop_get(ds->sc, decl_own(ds->d) | SC_ARR, n))
        return;
    if (ds->d->proc && scop_get(ds->sc, module | SC_ARR, n)) {
        const Binding *b = scop_get(ds->sc, module, n);

        if (b && (b->flags & BF_SHR))
            return;
    }

    decl_fail_at(ds, p + 2, E_AND); /* at the array */
}

/* To the next statement: past a ':' out of strings; REM's and DATA's text skipped. False: the
   end. */
static bool decl_next(DeclScan *const ds)
{
    for (;;) {
        uint8_t c = *ds->at;

        if (!c || c == TK_REM)
            return false;
        if (c == ':') {
            ds->at++;
            return true;
        }

        if (c == TK_DATA) {
            ds->at = comp_skipdata(ds->at + 1);

            if (!*ds->at)
                return false;

            ds->at++;
            return true;
        }

        if (ds->deft_only)
            ;
        else if (c == M_VAR) {
            decl_use(ds, ds->at);
            decl_arrayuse(ds, ds->at);
        } else if (c == TK_LBOUND || c == TK_UBOUND)
            decl_bound(ds, ds->at);

        ds->at = decl_item(ds->at);
    }
}

void decl_line(
    Decl *const d,
    Scop *const sc,
    Symb *const sy,
    const uint8_t *const body,
    const uint32_t line,
    const bool loading
)
{
    DeclScan scan = {
        .d = d,
        .sc = sc,
        .sy = sy,
        .line = line,
        .loading = loading,
        .body = body,
        .at = body,
    };

    DeclScan *const ds = &scan;
    d->deft = false;

    if (*ds->at == M_INT) /* a line number */
        ds->at += INT_TOKEN_SIZE;
    do {
        ds->priv = ds->at[0] == TK_X && ds->at[1] == TK1_PRIVATE;
        ds->at += ds->priv ? 2 : 0;
        const uint8_t c = *ds->at;

        switch (c) {
        case TK_DIM:
            decl_dim(ds, false);
            break;

        case TK_REDIM:
            decl_dim(ds, true);
            break;

        case TK_CONST:
            decl_const(ds);
            break;

        case TK_SUB:
            decl_subfn(ds, NM_SUB);
            break;

        case TK_FUNCTION:
            decl_subfn(ds, NM_FUNC);
            break;

        case TK_DECLARE:
            decl_declare(ds);
            break;

        case TK_DEF:
            decl_deffn(ds);
            break;

        case TK_SHARED:
            decl_shared(ds, BF_REF);
            break;

        case TK_STATIC:
            decl_shared(ds, BF_STAT);
            break;

        case TK_END: /* END SUB, END FUNCTION: the module; END TYPE */
            if (ds->at[1] == TK_TYPE)
                ds->d->type = 0;
            else if (ds->at[1] == TK_SUB || ds->at[1] == TK_FUNCTION)
                ds->d->proc = 0;

            break;

        case TK_OPTION:
            decl_option(ds);
            break;

        case TK_TYPE:
            decl_typedef(ds);
            break;

        case M_VAR:
            decl_field(ds);
            break;

        case TK_X:
            if (ds->at[1] == TK1_COMMON)
                decl_common(ds);
            else if (decl_xdeftype(ds->at[1])) {
                ds->at += 2;
                decl_deflist(ds, decl_xdeftype(ds->at[-1]));
            }

            break;

        default:
            if (c >= TK_DEFINT && c <= TK_DEFSTR) {
                ds->at++;
                decl_deflist(ds, deftype[c - TK_DEFINT]);
            }
        }
    } while (decl_next(ds));
}

/* A module's file's DEFtypes from its first line on, at line, LF_TOP: QBasic's. */
static void decl_deftop(DeclScan *const ds)
{
    if (ds->d->top == UINT32_MAX)
        ds->d->top = ds->line;

    memcpy(ds->sy->deft, deft0, NLETTERS);
    decl_defevent(ds);
}

void decl_module(
    Decl *const d,
    Scop *const sc,
    Symb *const sy,
    const uint32_t module,
    const uint32_t line
)
{
    DeclScan ds = {
        .d = d,
        .sc = sc,
        .sy = sy,
        .line = line,
        .loading = true,
    };

    d->module = module;
    d->proc = d->type = 0;
    d->scope = module;
    d->baseset = d->dimmed = false;
    *decl_opt(&ds) = 0;

    if (module)
        decl_deftop(&ds);
    else
        memcpy(sy->deft, deft0, NLETTERS);
}

void decl_defevents(Decl *const d, Scop *const sc, Symb *const sy, const Prog *const pg)
{
    d->ndefev = 0;
    d->top = UINT32_MAX;
    memcpy(sy->deft, deft0, NLETTERS);

    for (uint32_t rec = PROGBASE, len; (len = prog_line(pg, rec)->len); rec += len) {
        if (prog_line(pg, rec)->flags & (LF_ASIS | LF_NODEF | LF_TEXT))
            continue;

        DeclScan scan = {
            .d = d,
            .sc = sc,
            .sy = sy,
            .line = rec,
            .loading = true,
            .deft_only = true,
        };

        DeclScan *const ds = &scan;

        if (prog_line(pg, rec)->flags & LF_TOP)
            decl_deftop(ds);

        ds->at = at(prog_addr(pg, rec + HDR));

        if (*ds->at == M_INT)
            ds->at += INT_TOKEN_SIZE;
        do {
            const uint8_t c = *ds->at;

            if (c >= TK_DEFINT && c <= TK_DEFSTR) {
                ds->at++;
                decl_deflist(ds, deftype[c - TK_DEFINT]);
            } else if (c == TK_X && decl_xdeftype(ds->at[1])) {
                ds->at += 2;
                decl_deflist(ds, decl_xdeftype(ds->at[-1]));
            }
        } while (decl_next(ds));
    }
}

const char *decl_warning(const uint8_t **const at)
{
    for (const uint8_t *p = *at; *p && *p != TK_REM && *p != TK_DATA; p = decl_item(p)) {
        const char *what = nullptr;

        if (p[0] == TK_DEF && p[1] == TK_X && p[2] == TK1_SEG)
            what = "DEF SEG";
        else if (p[0] == TK_X && p[1] == TK1_VARSEG)
            what = "VARSEG";
        else if (p[0] == TK_X && p[1] == TK1_SSEG)
            what = "SSEG";

        if (what) {
            *at = decl_item(p);
            return what;
        }
    }

    return nullptr;
}
