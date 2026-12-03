/* View, Profile...: the procedures the profiled runs spent their time in (vm/profile.h).
 *
 * # How it works
 * The rows are made from the session's samples when the box opens: each procedure that has any,
 * named as the call stack names it, then its time and share in its own lines (self) and with its
 * calls (total). Sort by Total, or by Self, orders them again and
 * keeps the box; Go To shows the chosen procedure's first line.
 */
#include "ui/profile.h"
#include "session.h"
#include "ui/debugtext.h"
#include "ui/edit.h"
#include "ui/jumps.h"
#include "ui/linemap.h"
#include "ui/spelling.h"
#include "ui/text.h"
#include "ui/uimain.h"
#include "ui/view.h"
#include "util/grow.h"

enum {
    NAME_COLS = 36, /* a row: the name, then self and total, each ms and % */
    MS_COLS   = 10,
    PCT_COLS  = 7,
    ROW_SIZE  = NAME_COLS + 2 * (MS_COLS + PCT_COLS) + 1,
};
enum : uint32_t { NOLINE = UINT32_MAX }; /* the module's row's line */

/* A row: its procedure, that one's first text line (NOLINE the module's) and samples. */
typedef struct row_t {
    uint32_t    proc, line;
    prof_proc_t s;
} row_t;

static struct {
    row_t   *rows;
    uint32_t nrows, cap;
    char    *text;
    uint32_t text_cap;
    bool     by_total;
    Session *S; /* the box's, for its Sort button */
    char     summary[80];
    char     sort[16];
} pf;

static DlogList list;

static const char u_prof[] = "Profile", u_goto[] = "&Go To",
                  u_head[] = "Procedure                              Self ms      %  Total ms      %";

static bool sort_press(uint8_t why);

static DlogCtl prof_ctl[] = {
    { .kind = CT_TXT, .row = 1, .col = 2, .cols = 70, .flags = CF_NOF, .text = pf.summary },
    { .kind  = CT_LST,
     .row   = 3,
     .col   = 2,
     .cols  = 70,
     .rows  = 11,
     .list  = &list,
     .label = u_head,
     .lrow  = 2,
     .lcol  = 2 },
    { .kind = CT_BTN, .row = 16, .col = 8, .cols = 10, .text = u_goto },
    { .kind = CT_BTN, .row = 16, .col = 26, .cols = 17, .text = pf.sort, .hook = sort_press },
    { .kind = CT_BTN, .row = 16, .col = 52, .cols = 10, .text = uimn_cancel },
};
static Dlog dg_prof = {
    .row   = 2,
    .col   = 2,
    .rows  = 19,
    .cols  = 76,
    .title = u_prof,
    .n     = 5,
    .sep   = 15,
    .def   = 2,
    .ctl   = prof_ctl,
};
enum : uint8_t { PROF_GOTO = 2 };

/* v tenths as "n.t" at d; past it. */
static char *
tenths(char *const d, const uint64_t v)
{
    char *const e = dtxt_dec(d, (int32_t) (v / 10));
    e[0]          = '.';
    e[1]          = (char) ('0' + v % 10);
    return e + 2;
}

/* v tenths and unit, right-aligned in cols, at d; past it. */
static char *
column(char *d, const uint64_t v, const char *const unit, const uint32_t cols)
{
    char           t[32];
    const uint32_t len = (uint32_t) (dtxt_cpy(tenths(t, v), unit) - t);

    for (uint32_t i = len; i < cols; i++)
        *d++ = ' ';

    memcpy(d, t, len);
    return d + len;
}

/* ns nanoseconds in milliseconds and as a share of all; past them. */
static char *
times(char *d, const uint64_t ns, const uint64_t all)
{
    d = column(d, ns / 100000, " ms", MS_COLS);
    return column(d, all ? ns * 1000 / all : 0, "%", PCT_COLS);
}

/* Procedure proc's name at d, as the call stack names it, and its first text line to *line; past
   it. */
static char *
name(Session *const S, char *const d, const uint32_t proc, uint32_t *const line)
{
    *line = NOLINE;

    if (!proc)
        return dtxt_cpy(d, "(module)");

    const Proc *const p = blok_proc(&S->blok, proc);
    uint32_t          tl;

    if (!lmap_of(S, p->first, &tl))
        return dtxt_cpy(d, "?");

    *line            = tl;
    const uint32_t v = view_of(tl);
    spel_read(S, v);
    return text_dialect_at(S, tl)->text ? spel_name(S, d, p->name, SPEL_MODULE)
                                        : dtxt_cpy(d, view_name(v));
}

/* row_t a goes after b: fewer samples by the order's count. */
static bool
after(const row_t *const a, const row_t *const b)
{
    return pf.by_total ? a->s.total < b->s.total : a->s.self < b->s.self;
}

const char *
uprof_summary(const Session *const S)
{
    const prof_t *const p = &S->prof;
    char               *d = dtxt_cpy(dtxt_dec(pf.summary, (int32_t) p->samples), " samples in ");
    d                     = dtxt_cpy(tenths(d, p->ns / 100000), " ms");

    if (!p->period)
        d = dtxt_cpy(d, ": no sampling timer here");
    else if (p->samples)
        d = dtxt_cpy(dtxt_dec(dtxt_cpy(d, ", one each "), (int32_t) (p->ns / p->samples / 1000)), " us");

    *d = 0;
    return pf.summary;
}

const DlogList *
uprof_list(Session *const S, const bool by_total)
{
    const prof_t *const p = &S->prof;
    pf.by_total           = by_total;
    pf.nrows              = 0;

    for (uint32_t i = 0; i < p->nprocs; i++) {
        const row_t r = { .proc = i, .s = prof_proc(p, i) };

        if (!r.s.total)
            continue;
        if (!GROW(pf.rows, pf.cap, pf.nrows + 1))
            return nullptr;

        uint32_t at = pf.nrows++;

        for (; at && after(&pf.rows[at - 1], &r); at--) /* insertion: the most first */
            pf.rows[at] = pf.rows[at - 1];

        pf.rows[at] = r;
    }

    if (!grow_room(&pf.text, &pf.text_cap, pf.nrows * ROW_SIZE, 1))
        return nullptr;

    for (uint32_t k = 0; k < pf.nrows; k++) {
        row_t *const   r = &pf.rows[k];
        char           row[DTXT_ROW];
        const uint32_t n   = (uint32_t) (name(S, row, r->proc, &r->line) - row);
        const uint32_t len = n < NAME_COLS ? n : NAME_COLS;
        char *const    t   = pf.text + k * ROW_SIZE;
        memcpy(t, row, len);
        memset(t + len, ' ', NAME_COLS - len);
        *times(times(t + NAME_COLS, r->s.self, p->ns), r->s.total, p->ns) = 0;
    }

    list                                                              = (DlogList) { .n = pf.nrows, .items = pf.text, .size = ROW_SIZE };
    *dtxt_cpy(pf.sort, by_total ? "Sort by &Self" : "Sort by &Total") = 0;
    return &list;
}

/* Sort by Total, or by Self: the other order; the box stays. */
static bool
sort_press(const uint8_t why)
{
    (void) why;
    uprof_list(pf.S, !pf.by_total);
    return true;
}

void
uprof_view(Session *const S)
{
    edit_commit(S);
    pf.S = S;
    uprof_summary(S);

    if (!uprof_list(S, pf.by_total))
        return;

    dg_prof.focus = 1;

    if (dlog_run(S, &dg_prof) != PROF_GOTO || !list.n || pf.rows[list.sel].line == NOLINE)
        return;

    jumps_push();
    edit_load(S, view_goline(S, pf.rows[list.sel].line));
    uimn.edline.col = 0;
    uimn.ed.sel_on  = false;
    edit_ensure();
}
