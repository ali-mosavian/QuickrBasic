/* View, Profile...: the procedures the profiled runs spent their time in (vm/profile.h); its
 * Calls box; and the edit windows' gutter, each line's share.
 *
 * # How it works
 * The rows are made from the session's samples when a box opens: each procedure that has any,
 * named as the call stack names it, then its time and share in its own lines (self) and with its
 * calls (total). Sort by Total, or by Self, orders them again and keeps the box; Go To shows the
 * chosen procedure's first line. Calls... ends the box for the Calls box, which comes back to it:
 * the procedure's callers and callees, each with the time of its calls; Enter on one shows its own.
 *
 * The gutter's shares are by text line: the samples' program lines mapped to their text lines
 * (lmap_of: a Quickr run's copies to their origin) when a run returns, while those are the
 * text's; an edit moves program lines, so after it the shares move with their text lines.
 */
#include "ui/profile.h"
#include "session.h"
#include "ui/debugtext.h"
#include "ui/edit.h"
#include "ui/jumps.h"
#include "ui/linemap.h"
#include "ui/screen.h"
#include "ui/spelling.h"
#include "ui/text.h"
#include "ui/uimain.h"
#include "ui/view.h"
#include "util/grow.h"

enum {
    NAME_COLS = 36, /* a row: the name, then each time's ms and % */
    MS_COLS   = 10,
    PCT_COLS  = 7,
    ROW_SIZE  = NAME_COLS + 2 * (MS_COLS + PCT_COLS) + 1,
};
enum : uint32_t { NOLINE = UINT32_MAX }; /* the module's row's line */

/* A row's procedure: one of the profile's, or a caller or callee of the Calls box's. */
typedef enum : uint8_t { ROW_PROC,
                         ROW_CALLER,
                         ROW_CALLEE } row_kind_t;

/* A row: its procedure, that one's first text line (NOLINE the module's), its times. */
typedef struct row_t {
    uint32_t   proc, line;
    uint64_t   ns[2]; /* a procedure's self and total; a call's time, then none */
    row_kind_t kind;
} row_t;

/* A box's rows and their text. */
typedef struct table_t {
    row_t   *rows;
    uint32_t cap;
    char    *text;
    uint32_t text_cap;
    DlogList list;
} table_t;

static struct {
    table_t   procs, calls;
    bool      by_total;
    Session  *S; /* the boxes', for their hooks */
    char      summary[80];
    char      root[80]; /* the Calls box's procedure */
    char      sort[16];
    uint64_t *gutter; /* gutter_n, by text line */
    uint32_t  gutter_cap, gutter_n;
    void (*was)(Session *S, uint32_t line, uint8_t e); /* uimn.text.edits before ours */
} pf;

static const char u_prof[] = "Profile", u_calls[] = "Calls", u_goto[] = "&Go To",
                  u_callsb[] = "&Calls...",
                  u_head[]   = "Procedure                              Self ms      %  Total ms      %",
                  u_chead[]  = "Enter shows a caller's or callee's own   Time ms      %";

static bool sort_press(uint8_t why);
static bool calls_enter(uint8_t why);

static DlogCtl prof_ctl[] = {
    { .kind = CT_TXT, .row = 1, .col = 2, .cols = 70, .flags = CF_NOF, .text = pf.summary },
    { .kind  = CT_LST,
     .row   = 3,
     .col   = 2,
     .cols  = 70,
     .rows  = 11,
     .list  = &pf.procs.list,
     .label = u_head,
     .lrow  = 2,
     .lcol  = 2 },
    { .kind = CT_BTN, .row = 16, .col = 4, .cols = 10, .text = u_goto },
    { .kind = CT_BTN, .row = 16, .col = 19, .cols = 13, .text = u_callsb },
    { .kind = CT_BTN, .row = 16, .col = 37, .cols = 17, .text = pf.sort, .hook = sort_press },
    { .kind = CT_BTN, .row = 16, .col = 59, .cols = 10, .text = uimn_cancel },
};
static Dlog dg_prof = {
    .row   = 2,
    .col   = 2,
    .rows  = 19,
    .cols  = 76,
    .title = u_prof,
    .n     = 6,
    .sep   = 15,
    .def   = 2,
    .ctl   = prof_ctl,
};
static DlogCtl calls_ctl[] = {
    { .kind = CT_TXT, .row = 1, .col = 2, .cols = 70, .flags = CF_NOF, .text = pf.root },
    { .kind  = CT_LST,
     .row   = 3,
     .col   = 2,
     .cols  = 70,
     .rows  = 11,
     .list  = &pf.calls.list,
     .hook  = calls_enter,
     .label = u_chead,
     .lrow  = 2,
     .lcol  = 2 },
    { .kind = CT_BTN, .row = 16, .col = 16, .cols = 10, .text = u_goto },
    { .kind = CT_BTN, .row = 16, .col = 46, .cols = 10, .text = uimn_cancel },
};
static Dlog dg_calls = {
    .row   = 2,
    .col   = 2,
    .rows  = 19,
    .cols  = 76,
    .title = u_calls,
    .n     = 4,
    .sep   = 15,
    .def   = 2,
    .ctl   = calls_ctl,
};
enum : uint8_t { PROF_GOTO  = 2,
                 PROF_CALLS = 3,
                 CALLS_GOTO = 2 };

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

/* r into t's first n rows, after those of its kind with more time by time `by`; n one more. false:
   no memory. */
static bool
table_add(table_t *const t, const row_t r, const uint32_t by)
{
    if (!GROW(t->rows, t->cap, t->list.n + 1))
        return false;

    uint32_t at = t->list.n++;

    for (; at && (t->rows[at - 1].kind > r.kind || (t->rows[at - 1].kind == r.kind && t->rows[at - 1].ns[by] < r.ns[by])); at--)
        t->rows[at] = t->rows[at - 1];

    t->rows[at] = r;
    return true;
}

/* t's rows' text, each its kind's words, its name and its first n times as shares of all. false:
   no memory. */
static bool
table_text(Session *const S, table_t *const t, const uint32_t n, const uint64_t all)
{
    static const char *const words[] = { "", "  called by ", "  calls " };

    if (!grow_room(&t->text, &t->text_cap, t->list.n * ROW_SIZE, 1))
        return false;

    for (uint32_t k = 0; k < t->list.n; k++) {
        row_t *const   r = &t->rows[k];
        char           row[DTXT_ROW];
        const uint32_t len = (uint32_t) (name(S, dtxt_cpy(row, words[r->kind]), r->proc, &r->line) - row);
        char *const    d   = t->text + k * ROW_SIZE;
        char          *e   = d + NAME_COLS;
        memcpy(d, row, len < NAME_COLS ? len : NAME_COLS);
        memset(d + len, ' ', len < NAME_COLS ? NAME_COLS - len : 0);

        for (uint32_t i = 0; i < n; i++)
            e = times(e, r->ns[i], all);

        *e = 0;
    }

    t->list.items = t->text;
    t->list.size  = ROW_SIZE;
    return true;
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
    pf.procs.list         = (DlogList) {};

    for (uint32_t i = 0; i < p->nprocs; i++) {
        const prof_proc_t q = prof_proc(p, i);

        if (q.total && !table_add(&pf.procs, (row_t) {
                                                 i, NOLINE, { q.self, q.total },
                                                   ROW_PROC
        },
                                  by_total))
            return nullptr;
    }

    *dtxt_cpy(pf.sort, by_total ? "Sort by &Self" : "Sort by &Total") = 0;
    return table_text(S, &pf.procs, 2, p->ns) ? &pf.procs.list : nullptr;
}

const DlogList *
uprof_calls(Session *const S, const uint32_t root)
{
    const prof_t *const p  = &S->prof;
    uint32_t            at = 0, caller, callee, line;
    uint64_t            ns;
    pf.calls.list = (DlogList) {};

    while (prof_call_next(p, &at, &caller, &callee, &ns)) {
        if (callee == root && !table_add(&pf.calls, (row_t) { caller, NOLINE, { ns }, ROW_CALLER }, 0))
            return nullptr;
        if (caller == root && !table_add(&pf.calls, (row_t) { callee, NOLINE, { ns }, ROW_CALLEE }, 0))
            return nullptr;
    }

    const prof_proc_t q                                           = prof_proc(p, root);
    char             *d                                           = dtxt_cpy(name(S, pf.root, root, &line), ": ");
    d                                                             = dtxt_cpy(tenths(d, q.total / 100000), " ms with its calls, ");
    *dtxt_cpy(tenths(d, q.self / 100000), " ms in its own lines") = 0;
    return table_text(S, &pf.calls, 1, p->ns) ? &pf.calls.list : nullptr;
}

/* Sort by Total, or by Self: the other order; the box stays. */
static bool
sort_press(const uint8_t why)
{
    (void) why;
    uprof_list(pf.S, !pf.by_total);
    return true;
}

/* Enter on a caller or a callee: its own calls; the box stays. */
static bool
calls_enter(const uint8_t why)
{
    if (why == DLOG_ENTER && pf.calls.list.n)
        uprof_calls(pf.S, pf.calls.rows[pf.calls.list.sel].proc);

    return true;
}

/* Text line line shown in the active window, the cursor at its start. */
static void
go(Session *const S, const uint32_t line)
{
    jumps_push();
    edit_load(S, view_goline(S, line));
    uimn.edline.col = 0;
    uimn.ed.sel_on  = false;
    edit_ensure();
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

    for (;;) {
        const uint8_t   b = dlog_run(S, &dg_prof);
        const DlogList *l = &pf.procs.list;

        if ((b != PROF_GOTO && b != PROF_CALLS) || !l->n)
            return;

        const row_t *r = &pf.procs.rows[l->sel];

        if (b == PROF_CALLS) {
            if (!uprof_calls(S, r->proc))
                return;

            dg_calls.focus = 1;

            if (dlog_run(S, &dg_calls) != CALLS_GOTO) /* back to the profile */
                continue;

            l = &pf.calls.list;

            if (!l->n)
                return;

            r = &pf.calls.rows[l->sel];
        }

        if (r->line != NOLINE)
            go(S, r->line);

        return;
    }
}

void
uprof_ran(Session *const S)
{
    pf.gutter_n = 0;

    if (!GROW(pf.gutter, pf.gutter_cap, uimn.text.all + 1))
        return;

    memset(pf.gutter, 0, pf.gutter_cap * sizeof *pf.gutter);
    uint32_t at = 0, line, tl;
    uint64_t ns;

    while (prof_line_next(&S->prof, &at, &line, &ns))
        if (lmap_of(S, line, &tl) && tl < pf.gutter_cap)
            pf.gutter[tl] += ns;

    pf.gutter_n = uimn.text.all;
}

/* Text line line's change e: the shares moved with the lines; none when out of memory. */
static void
edited(Session *const S, const uint32_t line, const uint8_t e)
{
    if (pf.was)
        pf.was(S, line, e);

    const bool in = e == TE_INSERTED, out = e == TE_DELETING;

    if ((!in && !out) || line >= pf.gutter_n + in)
        return;
    if (in && !GROW(pf.gutter, pf.gutter_cap, pf.gutter_n + 1)) {
        pf.gutter_n = 0;
        return;
    }

    const uint32_t from = in ? line : line + 1, to = in ? line + 1 : line;
    memmove(pf.gutter + to, pf.gutter + from, (pf.gutter_n - from) * sizeof *pf.gutter);
    pf.gutter_n = in ? pf.gutter_n + 1 : pf.gutter_n - 1;

    if (in)
        pf.gutter[line] = 0;
}

void
uprof_init(void)
{
    pf.was          = uimn.text.edits;
    uimn.text.edits = edited;
}

void
uprof_gutter(Session *const S, const uint8_t row, const uint8_t col, const uint8_t cols,
             const uint32_t line)
{
    scrn_fill(row, col, SL_ED, ' ', cols);

    if (!S->prof.ns || line >= pf.gutter_n || !pf.gutter[line])
        return;

    char           t[16];
    const char    *e = dtxt_cpy(tenths(t, pf.gutter[line] * 1000 / S->prof.ns), "%");
    const uint32_t n = (uint32_t) (e - t);

    if (n < cols)
        scrn_strn(row, (uint8_t) (col + cols - 1 - n), (const uint8_t *) t, (uint16_t) n, SL_HINT);
}
