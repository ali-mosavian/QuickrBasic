/* View, Profile...: the profiled run's time as a tree of call paths (vm/profile.h); and the edit
 * windows' gutter, each line's share.
 *
 * # How it works
 * The tree is made from the samples' call paths when the box opens: under the module, each
 * procedure it called, and under that each it called, with the path's time in all (total) and in
 * its own lines (self); siblings the most first. Callers First turns it over: each procedure that
 * ran its own lines, the most first, and under it the procedures its time was called from, out to
 * the module. Right or + opens a node, Left or - closes it, or goes to its parent; * or Expand All
 * opens all. Go To shows the chosen procedure's first line.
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
#include "vm/syscall.h"
#include "util/grow.h"

enum {
    NAME_COLS  = 27, /* a row: the name, the calls, then each time's ms and % */
    CALLS_COLS = 9,
    MS_COLS    = 10,
    PCT_COLS   = 7,
    ROW_SIZE   = NAME_COLS + CALLS_COLS + 2 * (MS_COLS + PCT_COLS) + 1,
};
enum : uint32_t { NOLINE = UINT32_MAX,
                  NONE   = UINT32_MAX };

/* A node of the box's tree: its procedure, its first text line (NOLINE the module's), its parent,
   first child and next sibling (NONE none), its times. Node 0 is the root, not shown. */
typedef struct tnode_t {
    uint32_t proc, line, parent, child, next;
    uint64_t total, self;
    uint32_t calls;
    bool     open, recursive;
} tnode_t;

static struct {
    tnode_t  *nodes;
    uint32_t  n, cap;
    uint32_t *shown; /* the list's rows' nodes */
    uint32_t  shown_cap;
    uint32_t *of; /* the profile's nodes' */
    uint32_t  of_cap;
    char     *text;
    uint32_t  text_cap;
    DlogList  list;
    bool      callers; /* Callers First */
    Session  *S;       /* the list's, for its hooks */
    char      summary[80];
    char      order[24];
    uint64_t *gutter; /* gutter_n, by text line */
    uint32_t  gutter_cap, gutter_n;
    void (*was)(Session *S, uint32_t line, uint8_t e); /* uimn.text.edits before ours */
} pf;

static const char u_prof[] = "Profile", u_goto[] = "&Go To", u_all[] = "&Expand All",
                  u_head[]  = "Procedure                      Calls  Total ms      %   Self ms      %",
                  u_chead[] = "Procedure, then its callers    Calls   Self ms      %";

static bool all_press(uint8_t why);
static bool order_press(uint8_t why);

static DlogCtl prof_ctl[] = {
    { .kind = CT_TXT, .row = 1, .col = 2, .cols = 70, .flags = CF_NOF, .text = pf.summary },
    { .kind  = CT_LST,
     .row   = 3,
     .col   = 2,
     .cols  = 70,
     .rows  = 11,
     .list  = &pf.list,
     .label = u_head,
     .lrow  = 2,
     .lcol  = 2 },
    { .kind = CT_BTN, .row = 16, .col = 3, .cols = 10, .text = u_goto },
    { .kind = CT_BTN, .row = 16, .col = 16, .cols = 15, .text = u_all, .hook = all_press },
    { .kind = CT_BTN, .row = 16, .col = 34, .cols = 20, .text = pf.order, .hook = order_press },
    { .kind = CT_BTN, .row = 16, .col = 58, .cols = 10, .text = uimn_cancel },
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

/* calls right-aligned in CALLS_COLS at d, blank none; past them. */
static char *
count(char *const d, const uint32_t calls)
{
    char           t[16];
    const uint32_t len = calls ? (uint32_t) (dtxt_cpy(dtxt_dec(t, (int32_t) calls), "") - t) : 0;
    memset(d, ' ', CALLS_COLS - len);
    memcpy(d + CALLS_COLS - len, t, len);
    return d + CALLS_COLS;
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
/* s in lower case at d, as the editor lists keywords; past it. */
static char *
lower(char *d, const char *s)
{
    while (*s)
        *d++ = (char) (*s >= 'A' && *s <= 'Z' ? *s++ + 'a' - 'A' : *s++);

    *d = 0;
    return d;
}

static char *
name(Session *const S, char *const d, const uint32_t proc, uint32_t *const line)
{
    *line = NOLINE;

    if (!proc)
        return dtxt_cpy(d, "(module)");
    if (proc & (PROF_SERVICE | PROF_KEYWORD)) /* a native call's: its keyword */
        return lower(d, proc & PROF_SERVICE ? sysc_name((uint8_t) proc) : exec_call_name((uint8_t) proc));

    const Proc *const p = blok_proc(&S->blok, proc);
    uint32_t          tl;

    if (p->native) /* an extension's: no lines */
        return spel_name(S, d, p->name, SPEL_MODULE);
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

/* Node parent's child for proc, made if new; NONE out of memory. */
static uint32_t
child(const uint32_t parent, const uint32_t proc)
{
    for (uint32_t c = pf.nodes[parent].child; c != NONE; c = pf.nodes[c].next)
        if (pf.nodes[c].proc == proc)
            return c;

    if (!GROW(pf.nodes, pf.cap, pf.n + 1))
        return NONE;

    pf.nodes[pf.n]         = (tnode_t) { .proc = proc, .line = NOLINE, .parent = parent, .child = NONE, .next = pf.nodes[parent].child };
    pf.nodes[parent].child = pf.n;
    return pf.n++;
}

/* Each node's children, the most first: each put in its parent's list after those with more. */
static void
order(void)
{
    for (uint32_t i = 0; i < pf.n; i++)
        pf.nodes[i].child = NONE;

    for (uint32_t i = 1; i < pf.n; i++) {
        tnode_t *const c  = &pf.nodes[i];
        uint32_t      *at = &pf.nodes[c->parent].child;

        while (*at != NONE && pf.nodes[*at].total >= c->total)
            at = &pf.nodes[*at].next;

        c->next = *at;
        *at     = i;
    }
}

/* The tree from S's call paths: from the module down, or from each procedure's own time out to
   the module. false: no memory. */
static bool
build(Session *const S)
{
    const prof_t *const p = &S->prof;
    pf.n                  = 0;

    if (!GROW(pf.nodes, pf.cap, 1) || !GROW(pf.of, pf.of_cap, p->nnodes))
        return false;

    pf.nodes[pf.n++] = (tnode_t) { .proc = NONE, .line = NOLINE, .parent = NONE, .child = NONE, .open = true };

    for (uint32_t i = 0; i < p->nnodes; i++) {
        const prof_node_t *const q = &p->nodes[i];

        if (!pf.callers) { /* a parent's before its children */
            if ((pf.of[i] = child(q->parent == PROF_NONE ? 0 : pf.of[q->parent], q->proc)) == NONE)
                return false;

            pf.nodes[pf.of[i]].total += q->total;
            pf.nodes[pf.of[i]].calls += q->calls;
            pf.nodes[pf.of[i]].self += q->self;
            pf.nodes[pf.of[i]].recursive |= q->recursive;
            continue;
        }

        for (uint32_t up = i, at = 0; (q->self || q->calls) && up != PROF_NONE;
             up = p->nodes[up].parent) {
            if ((at = child(at, p->nodes[up].proc)) == NONE)
                return false;

            pf.nodes[at].total += q->self;
            pf.nodes[at].calls += q->calls;
        }
    }

    if (!pf.callers && pf.n > 1)
        pf.nodes[1].open = true; /* the module's children shown */

    order();
    return true;
}

/* The rows: the open nodes' children, in order, each after its parent. false: no memory. */
static bool
show(void)
{
    if (!GROW(pf.shown, pf.shown_cap, pf.n))
        return false;

    pf.list.n = 0;

    for (uint32_t x = pf.nodes[0].child; x != NONE;) {
        pf.shown[pf.list.n++] = x;

        if (pf.nodes[x].open && pf.nodes[x].child != NONE) {
            x = pf.nodes[x].child;
            continue;
        }

        while (x && pf.nodes[x].next == NONE)
            x = pf.nodes[x].parent;

        x = x ? pf.nodes[x].next : NONE;
    }

    return true;
}

/* The rows' text: each indented by its depth, + closed or - open, its name, its times. false: no
   memory. */
static bool
text(Session *const S)
{
    const uint64_t all = S->prof.ns;

    if (!grow_room(&pf.text, &pf.text_cap, pf.list.n * ROW_SIZE, 1))
        return false;

    for (uint32_t k = 0; k < pf.list.n; k++) {
        tnode_t *const n = &pf.nodes[pf.shown[k]];
        char           row[DTXT_ROW];
        char          *d = row;

        for (uint32_t up = n->parent; up; up = pf.nodes[up].parent)
            d = dtxt_cpy(d, "  ");

        d = dtxt_cpy(d, n->child == NONE ? "  " : n->open ? "- "
                                                          : "+ ");
        d = name(S, d, n->proc, &n->line);
        d = n->recursive ? dtxt_cpy(d, " (recursive)") : d;

        const uint32_t len = (uint32_t) (d - row);
        char *const    t   = pf.text + k * ROW_SIZE;
        memcpy(t, row, len < NAME_COLS ? len : NAME_COLS);
        memset(t + len, ' ', len < NAME_COLS ? NAME_COLS - len : 0);
        char *e                                    = count(t + NAME_COLS, n->calls);
        e                                          = times(e, n->total, all);
        *(pf.callers ? e : times(e, n->self, all)) = 0;
    }

    pf.list.items = pf.text;
    pf.list.size  = ROW_SIZE;
    return true;
}

/* The rows made again, node x selected, else its nearest shown parent. false: no memory. */
static bool
again(Session *const S, uint32_t x)
{
    if (!show() || !text(S))
        return false;

    for (; x; x = pf.nodes[x].parent)
        for (uint32_t k = 0; k < pf.list.n; k++)
            if (pf.shown[k] == x) {
                pf.list.sel = k;
                return true;
            }

    pf.list.sel = 0;
    return true;
}

/* The selected row's node, 0 none. */
static uint32_t
selected(void)
{
    return pf.list.n ? pf.shown[pf.list.sel] : 0;
}

/* Right or +: the node opened, or its first child chosen; Left or -: closed, or its parent
   chosen; *: all opened. */
static bool
node_key(DlogList *const l, const uint16_t key)
{
    const uint8_t  ch = (uint8_t) key, scan = (uint8_t) (key >> 8);
    uint32_t       x = selected();
    tnode_t *const n = &pf.nodes[x];
    (void) l;

    if (!x)
        return false;
    if (ch == '*')
        return all_press(DLOG_PRESS);

    if (ch == '+' || (!ch && scan == SCAN_RIGHT)) {
        if (n->open && n->child != NONE && ch != '+')
            x = n->child;

        n->open = n->child != NONE;
    } else if (ch == '-' || (!ch && scan == SCAN_LEFT)) {
        if (!n->open || n->child == NONE)
            x = n->parent ? n->parent : x;
        else
            n->open = false;
    } else
        return false;

    again(pf.S, x);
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

DlogList *
uprof_list(Session *const S, const bool callers)
{
    pf.S                                                               = S;
    pf.callers                                                         = callers;
    pf.list                                                            = (DlogList) { .key = node_key };
    prof_ctl[1].label                                                  = callers ? u_chead : u_head;
    *dtxt_cpy(pf.order, callers ? "&Callees First" : "&Callers First") = 0;
    return build(S) && again(S, 0) ? &pf.list : nullptr;
}

/* Expand All: each node open; the box stays. */
static bool
all_press(const uint8_t why)
{
    (void) why;
    const uint32_t x = selected();

    for (uint32_t i = 1; i < pf.n; i++)
        pf.nodes[i].open = pf.nodes[i].child != NONE;

    again(pf.S, x);
    return true;
}

/* Callers First, or Callees First: the tree turned over; the box stays. */
static bool
order_press(const uint8_t why)
{
    (void) why;
    uprof_list(pf.S, !pf.callers);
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
    uprof_summary(S);

    if (!uprof_list(S, pf.callers))
        return;

    dg_prof.focus    = 1;
    const uint8_t  b = dlog_run(S, &dg_prof);
    const uint32_t x = selected();

    if (b == PROF_GOTO && x && pf.nodes[x].line != NOLINE)
        go(S, pf.nodes[x].line);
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
    scrn_fill(row, col, SL_STAT, ' ', cols - 1);
    scrn_fill(row, (uint8_t) (col + cols - 1), SL_STAT, 0xB3, 1); /* │ */

    if (!S->prof.ns || line >= pf.gutter_n || !pf.gutter[line])
        return;

    char           t[16];
    const uint64_t share = pf.gutter[line] * 1000 / S->prof.ns; /* tenths of a % */
    const char    *e     = dtxt_cpy(tenths(t, share), "%");
    const uint32_t n     = (uint32_t) (e - t);
    const uint8_t  heat  = share >= 250 ? 0xDB : share >= 50 ? 0xB2
          : share >= 10                                      ? 0xB1
                                                             : 0xB0;

    if (n + 2 <= cols)
        scrn_strn(row, (uint8_t) (col + cols - 2 - n), (const uint8_t *) t, (uint16_t) n, SL_STAT);

    scrn_fill(row, (uint8_t) (col + cols - 2), SL_STAT, heat, 1);
}
