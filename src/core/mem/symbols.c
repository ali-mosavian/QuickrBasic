/* The name table and the variables.
 *
 * # How it works
 * A name, 1 .. nnames-1, as QBasic's name table: a Name in names, its text in text, its length then
 * its letters in upper case, a suffix left out. A variable, 1 .. nvars-1, as QBasic's variable
 * manager: a name, a type (ET_*) and whether an array.
 *
 * vars holds per variable its 8-byte cell, a Var and a VarX. Var.vt is its cell; an array's holds
 * its ArrSlot. A local's and a parameter's cells are in their call's frame (vm/flow.h). Linked code holds cells'
 * Addrs: the cells move only when a block before them grows, the cache while linking (before
 * link_resolve) or the program store on an edit, which drops the code. Each table chains its hashes from a head,
 * 0 ends a chain.
 *
 * # asm structure (retired/asm32/mem/sym.asm)
 * | asm | here | |
 * |---|---|---|
 * | TVAR (vt nam typ info) | Var (.vt .name .type .info) | MIRROR |
 * | TVX (next nloc scp dyn) | VarX (.next .nloc .scope .given) | DIVERGES: dyn is the array's cell's |
 * | TNAM (text flag typ prc) | Name (.text .flags .rec .proc) | MIRROR |
 * | TSYM, g_state.sym | Symb | MIRROR |
 * | sym.vars, sym.nams, sym.ntext | Symb.vars, Symb.names, Symb.text | MIRROR |
 * | sym.tfree | Symb.text_free | MIRROR |
 * | lx.nsyms, lx.nnams | Symb.nvars, Symb.nnames | MOVED: declared here, not by the lexer |
 * | g_plh, g_deft | Symb.locals, Symb.deft[] | MIRROR; locals grows |
 * | g_vhead, g_nhead | Symb.vhead, Symb.nhead | MIRROR |
 * | fs:[id*8].TVAR, vxat, nmat, cellof | symb_var, symb_varx, symb_name, symb_cell | MIRROR; D1 |
 * | nmtest id, bits | symb_name(id)->flags & bits | MIRROR |
 * | [ntext.at + TNAM.text] | symb_text(id) | MIRROR |
 * | sym_new, var_size, var_clr | symb_new, symb_size, symb_clear (session_clear the rest) | MIRROR |
 * | sym_init, var_init | symb_reset, symb_vars_init | MIRROR |
 * | nam_find (nptr, nlen -> EAX) | symb_find_name(text, len) | MIRROR; D2 |
 * | var_find (AX, CL, DL, cscope, cstat -> EAX) | symb_find_var(name, type, kind, scope, stat) | MIRROR; D2 |
 * | var_cell (EBX -> ECX) | symb_cell(id) | MIRROR |
 * | var_place, nam_place, txt_place | var_place, nam_place, txt_place | MIRROR; static |
 * | VINIT NINIT VSLACK | same | MIRROR; static |
 * | sym.vsel | | D1 |
 *
 * - D1. No selector: an id indexes a table by Addr.
 * - D2. The asm's globals are parameters: nptr and nlen are text and len; cm.cscope and cm.cstat
 *   are scope and stat.
 */
#include "mem/symbols.h"

enum {
    VINIT = 256,  /* the first variables' room; the first compile sizes it */
    NINIT = 256,  /*   names' */
    LINIT = 64,   /*   procedures' locals' heads */
    VSLACK = 256, /* variables past the program's: direct lines' */
    NAME_HASH_MUL = 31,
};

/* upcase by a load: a name's every byte goes through it twice */
#define U1(c) ((c) >= 'a' && (c) <= 'z' ? (c) - ('a' - 'A') : (c))
#define U4(c) U1(c), U1(c + 1), U1(c + 2), U1(c + 3)
#define U16(c) U4(c), U4(c + 4), U4(c + 8), U4(c + 12)
#define U64(c) U16(c), U16(c + 16), U16(c + 32), U16(c + 48)
static const uint8_t up[256] = {U64(0), U64(64), U64(128), U64(192)};

static Le32 *symb_name_next(const Symb *const sy) { return (Le32 *)at(sy->names.at[1]); }

/* The variables' block moved or grew: vt by the cells' move. */
static void symb_vars_moved(Table *const t, const Addr old)
{
    Symb *const sy = container_of(t, Symb, vars);
    const uint32_t delta = t->base - old;

    if (!delta)
        return;
    for (uint32_t id = 1; id < sy->nvars; id++) {
        Var *const v = symb_var(sy, id);

        if (le_get32(&v->vt))
            v->vt = le_mk32(le_get32(&v->vt) + delta);
    }
}

void symb_new(Symb *const sy, Allo *const al, Fault *const f)
{
    sy->fault = f;
    sy->vars = (Table){
        .narr = 6,
        .size = {sizeof(Cell), sizeof(Var), sizeof(VarX), 8, sizeof(Loc), sizeof(FrameArr)},
        .max = UINT32_MAX,
        .moved = symb_vars_moved,
    };

    tabl_new(al, &sy->vars, VINIT);
    sy->names = (Table){
        .narr = 3,
        .size = {sizeof(Name), sizeof(uint32_t), sizeof(uint32_t)},
        .max = SC_LBL,
    };

    tabl_new(al, &sy->names, NINIT);
    sy->text = (Table){.narr = 1, .size = {1}, .max = UINT32_MAX};

    tabl_new(al, &sy->text, NINIT * 8);
    sy->locals = (Table){.narr = 1, .size = {sizeof(uint32_t)}, .max = UINT32_MAX};

    tabl_new(al, &sy->locals, LINIT);
}

void symb_size(Symb *const sy, const uint32_t nnames)
{
    tabl_room(&sy->vars, sy->nvars + VSLACK + nnames); /* no room: the variable past it errs */
}

void symb_clear(Symb *const sy)
{
    memset(at(sy->vars.at[0]), 0, sy->vars.cap * sizeof(Cell));

    for (uint32_t id = 0; id < sy->nvars; id++) {
        symb_var(sy, id)->vt = le_mk32(symb_cell(sy, id));
    }
}

void symb_reset(Symb *const sy)
{
    sy->nnames = 1;
    sy->text_free = 0;
    memset(sy->nhead, 0, sizeof sy->nhead);
    symb_vars_init(sy);
}

void symb_vars_init(Symb *const sy)
{
    sy->nvars = 1;
    memset(sy->vhead, 0, sizeof sy->vhead);
    memset(at(sy->locals.at[0]), 0, sy->locals.cap * sizeof(uint32_t));
}

/* Do the len chars at text, case not told, spell name text t (its length, then upper case)? */
static bool symb_spells(const uint8_t *const t, const uint8_t *const text, const uint8_t len)
{
    if (t[0] != len)
        return false;
    for (uint8_t i = 0; i < len; i++)
        if (up[text[i]] != t[1 + i])
            return false;

    return true;
}

/* The hash chain of text[0..len) in module. */
static uint32_t symb_name_hash(const uint32_t module, const uint8_t *const text, const uint8_t len)
{
    uint32_t hash = module;

    for (uint8_t i = 0; i < len; i++)
        hash = hash * NAME_HASH_MUL + up[text[i]];

    return hash & (HSIZE - 1);
}

uint32_t symb_look_name(
    const Symb *const sy,
    const uint32_t module,
    const uint8_t *const text,
    const uint8_t len
)
{
    for (uint32_t id = sy->nhead[symb_name_hash(module, text, len)]; id;

         id = le_get32(&symb_name_next(sy)[id]))
        if (le_get16(&symb_name(sy, id)->module) == module &&
            symb_spells(symb_text(sy, id), text, len))
            return id;

    return 0;
}

uint32_t symb_find_name(
    Symb *const sy,
    const uint32_t module,
    const uint8_t *const text,
    const uint8_t len
)
{
    const uint32_t found = symb_look_name(sy, module, text, len);

    if (found)
        return found;

    const uint32_t h = symb_name_hash(module, text, len);
    const uint32_t id = sy->nnames;

    if (!tabl_room(&sy->names, id + 1u) || !tabl_room(&sy->text, 2u * len + sy->text_free + 1))
        fault_error(sy->fault, E_OM);

    Name *const n = symb_name(sy, id);
    *n = (Name){.text = le_mk32(sy->text_free), .module = le_mk16((uint16_t)module)};

    *symb_alias(sy, id) = le_mk32(0);

    uint8_t *const d = at(sy->text.at[0] + sy->text_free);
    d[0] = len;

    for (uint8_t i = 0; i < len; i++) {
        d[1 + i] = upcase(text[i]);
        d[1 + len + i] = text[i]; /* as first written: LIST's */
    }

    sy->text_free += 2u * len + 1u;
    symb_name_next(sy)[id] = le_mk32(sy->nhead[h]);
    sy->nhead[h] = id;

    if (len > 2 && d[1] == 'F' && d[2] == 'N')
        n->flags = NM_FN;

    sy->nnames++;
    return id;
}

uint32_t symb_name_in(Symb *const sy, const uint32_t module, const uint32_t id)
{
    uint8_t text[UINT8_MAX]; /* the table may move as it grows */
    const uint8_t *const t = symb_text(sy, id);
    const uint8_t len = t[0];

    memcpy(text, t + 1 + len, len);
    return symb_find_name(sy, module, text, len);
}

/* Room in locals for procedure proc, the new heads empty. Out of memory. */
static void symb_locals_room(Symb *const sy, const uint32_t proc)
{
    const uint32_t had = sy->locals.cap;

    if (proc < had)
        return;
    if (!tabl_room(&sy->locals, proc + 1u))
        fault_error(sy->fault, E_OM);

    memset((Le32 *)at(sy->locals.at[0]) + had, 0, (sy->locals.cap - had) * sizeof(Le32));
}

uint32_t symb_find_var(
    Symb *const sy,
    const uint32_t name,
    const uint32_t type,
    const uint8_t kind,
    const uint32_t scope,
    const bool stat
)
{
    const uint32_t h = (name * 5u + type * 2u + (kind >> 7) + scope * 8u) & (HSIZE - 1);

    for (uint32_t id = sy->vhead[h]; id; id = le_get32(&symb_varx(sy, id)->next)) {
        const Var *const v = symb_var(sy, id);

        if (le_get32(&v->name) == name && le_get32(&v->type) == type &&
            (v->info & (VI_ARR | SK_DBL | VK_MASK)) == kind &&
            le_get32(&symb_varx(sy, id)->scope) == scope)
            return id;
    }

    const uint32_t id = sy->nvars;

    if (id >= sy->vars.cap && !tabl_room(&sy->vars, id + 1u))
        fault_error(sy->fault, E_OM);

    Var *const v = symb_var(sy, id);
    VarX *const x = symb_varx(sy, id);
    *v = (Var){.name = le_mk32(name), .type = le_mk32(type), .info = kind};

    *x = (VarX){.next = le_mk32(sy->vhead[h]), .scope = le_mk32(scope)};

    sy->vhead[h] = id;

    symb_set_loc(sy, id, (Loc){});

    *symb_farr(sy, id) = (FrameArr){};

    if (sc_is_proc(scope) && !stat) { /* a local: on its procedure's list, a cell of its frame */
        symb_locals_room(sy, scope);

        Le32 *const first = (Le32 *)at(sy->locals.at[0]) + scope;
        x->nloc = *first;
        *first = le_mk32(id);
        symb_set_loc(sy, id, loc_local());
    }

    v->vt = le_mk32(symb_cell(sy, id));
    memset(at(le_get32(&v->vt)), 0, sizeof(Cell));

    sy->nvars++;
    return id;
}
