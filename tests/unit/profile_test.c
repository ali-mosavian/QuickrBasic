/* The profiler: its samples counted by procedure, a run sampled at the host's rate, and the
   Profile box's rows. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

#include "plat/host/host.h"
#include "plat/pkey.h"
#include "session.h"
#include "ui/draw.h"
#include "ui/linemap.h"
#include "ui/profile.h"
#include "ui/screen.h"
#include "ui/text.h"
#include "ui/uimain.h"
#include "ui/window.h"
#include "edfix.h"
#include "unit.h"

void headless_set_stdout_is_screen(int yes);

static const char *const files[] = { "main.bas", "gfx.bas", nullptr };

static Frame
call_of(const uint32_t proc)
{
    return (Frame) { .kind = FRAME_CALL, .call = { .proc = proc } };
}

/* A sample's time, the timer's periods since the last: the innermost call's self, each procedure's total once however deep it
   recurs, the module's all of them; a stop's time none. */
TEST(prof_counts_self_and_total)
{
    Frame  frames[] = { call_of(3), call_of(5), { .kind = FRAME_GOSUB }, call_of(3) };
    Vm     vm       = { .frames = frames, .ftop = frames + 4 };
    prof_t p        = {};

    p.period = 1000;
    prof_resume(&p, UINT32_MAX); /* the timer's count wraps */
    prof_sample(&p, &vm, 0);
    vm.ftop = frames + 1;
    prof_sample(&p, &vm, 2);
    vm.ftop = frames;
    prof_resume(&p, 90); /* a stop's time not counted */
    prof_sample(&p, &vm, 94);

    CHECK(p.samples == 3 && p.ns == 7000);
    CHECK(prof_proc(&p, 3).self == 3000 && prof_proc(&p, 3).total == 3000);
    CHECK(prof_proc(&p, 5).self == 0 && prof_proc(&p, 5).total == 1000);
    CHECK(prof_proc(&p, 0).self == 4000 && prof_proc(&p, 0).total == 7000);
    CHECK(prof_proc(&p, 9).total == 0);
    prof_clear(&p);
    CHECK(!p.samples && !prof_proc(&p, 3).total);
}

/* The node of the path from the module through procs, n of them; PROF_NONE none. */
static uint32_t
path_of(const prof_t *const p, const uint32_t *const procs, const uint32_t n)
{
    uint32_t node = p->nnodes ? 0 : PROF_NONE;

    for (uint32_t k = 0; k < n && node != PROF_NONE; k++) {
        uint32_t c = PROF_NONE;

        for (uint32_t i = 0; i < p->nnodes && c == PROF_NONE; i++)
            if (p->nodes[i].parent == node && p->nodes[i].proc == procs[k])
                c = i;

        node = c;
    }

    return node;
}

/* Each sample's time to its line, and to its call path: 3 calls 5 calls 3 again folds into 3's
   node, marked recursive, the time its self; 5's node under 3 has the deeper sample's total. */
TEST(prof_counts_lines_and_paths)
{
    Frame  frames[] = { call_of(3), call_of(5), call_of(3) };
    Vm     vm       = { .frames = frames, .ftop = frames + 3, .line = 40 };
    prof_t p        = { .period = 10 };

    prof_resume(&p, 0);
    prof_sample(&p, &vm, 1);
    vm.line = 80;
    vm.ftop = frames + 1;
    prof_sample(&p, &vm, 3);
    vm.line = DLINE;
    prof_sample(&p, &vm, 4);

    CHECK(prof_line(&p, 40) == 10 && prof_line(&p, 80) == 20 && prof_line(&p, 9) == 0);
    const uint32_t three = path_of(&p, (uint32_t[]) { 3 }, 1);
    const uint32_t five  = path_of(&p, (uint32_t[]) { 3, 5 }, 2);
    CHECK(p.nnodes == 3 && p.nodes[0].total == 40 && p.nodes[0].self == 0);
    CHECK(three != PROF_NONE && p.nodes[three].total == 40 && p.nodes[three].self == 40);
    CHECK(p.nodes[three].recursive);
    CHECK(five != PROF_NONE && p.nodes[five].total == 10 && p.nodes[five].self == 0);

    for (uint32_t proc = 100; proc < 1100; proc++) { /* grown, nothing lost */
        frames[0] = call_of(proc);
        vm.line   = proc;
        vm.ftop   = frames + 1;
        prof_sample(&p, &vm, 5 + proc);
    }

    CHECK(prof_line(&p, 40) == 10 && prof_line(&p, 1099) == 10 && p.lines.used == 1002);
    CHECK(p.nnodes == 1003 && path_of(&p, (uint32_t[]) { 1099 }, 1) != PROF_NONE);
    CHECK(p.nodes[path_of(&p, (uint32_t[]) { 3, 5 }, 2)].total == 10);
    prof_clear(&p);
    CHECK(!prof_line(&p, 40) && !p.nnodes);
}

/* A native call's time: before it its caller's self, during it a leaf's under the caller's path;
   an outer call around one already taken adds none; SF_PROF taken. */
TEST(prof_times_a_native_call)
{
    Frame          frames[] = { call_of(3) };
    Vm             vm       = { .frames = frames, .ftop = frames + 1, .line = 40, .stop = SF_PROF };
    prof_t         p        = { .period = 10 };
    const uint32_t line     = PROF_SERVICE | 7;

    prof_resume(&p, 0);
    prof_call(&p, &vm, line, 2, 5);
    prof_call(&p, &vm, PROF_KEYWORD | 1, 1, 5); /* around it */

    const uint32_t three = path_of(&p, (uint32_t[]) { 3 }, 1);
    const uint32_t leaf  = path_of(&p, (uint32_t[]) { 3, line }, 2);
    CHECK(p.samples == 2 && p.ns == 50 && !(vm.stop & SF_PROF));
    CHECK(three != PROF_NONE && p.nodes[three].self == 20 && p.nodes[three].total == 50);
    CHECK(leaf != PROF_NONE && p.nodes[leaf].self == 30 && p.nodes[leaf].total == 30);
    CHECK(prof_proc(&p, 3).self == 20 && prof_proc(&p, 3).total == 50);
    CHECK(prof_proc(&p, 0).self == 0 && prof_proc(&p, 0).total == 50);
    prof_clear(&p);
}

/* Each call counted on its path's node: a procedure's as its frame is pushed, a native one's under
   its caller's. */
TEST(prof_counts_calls)
{
    Frame          frames[] = { call_of(3), call_of(5) };
    Vm             vm       = { .frames = frames, .ftop = frames + 1 };
    prof_t         p        = { .period = 10 };
    const uint32_t line     = PROF_SERVICE | 7;

    prof_enter(&p, &vm);
    prof_enter(&p, &vm);
    vm.ftop = frames + 2;
    prof_enter(&p, &vm);
    prof_call(&p, &vm, line, 0, 0);

    CHECK(p.nodes[path_of(&p, (uint32_t[]) { 3 }, 1)].calls == 2);
    CHECK(p.nodes[path_of(&p, (uint32_t[]) { 3, 5 }, 2)].calls == 1);
    CHECK(p.nodes[path_of(&p, (uint32_t[]) { 3, 5, line }, 3)].calls == 1);
    CHECK(!p.samples && !p.ns); /* counted, no time */
    prof_clear(&p);
}

enum { CALLS_AT = 27,
       NAME_AT  = 36 }; /* a row's calls, its first time */

/* Row k of list l, trailing spaces kept. */
static const char *
row(const DlogList *const l, const uint32_t k)
{
    return k < l->n ? l->items + k * l->size : "";
}

/* Text line line's share as the gutter shows it, spaces cut; the heat and edge not. */
static const char *
gutter_text(Session *const S, const uint32_t line)
{
    static char s[UPROF_GUTTER + 1];
    uint8_t     n = 0;
    uprof_gutter(S, 0, 0, UPROF_GUTTER, line);
    scrn_flip();

    for (uint8_t c = 0; c < UPROF_GUTTER - 2; c++)
        s[n++] = (char) host_cell(0, 0, c);

    while (n && s[n - 1] == ' ')
        n--;

    s[n] = 0;
    return s;
}

static uint64_t
now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t) t.tv_sec * 1000000000 + (uint64_t) t.tv_nsec;
}

/* main.bas run profiled in the editor: the module calls Outer, Outer calls Busy, Busy loops for
   seconds; the run's time. */
static uint64_t
profiled_run(Session *const S, const char *const seconds)
{
    char t[200];
    snprintf(t, sizeof t,
             "DECLARE SUB Busy ()\r\nDECLARE SUB Outer ()\r\nOuter\r\n"
             "SUB Busy\r\nt! = TIMER\r\nDO: LOOP UNTIL TIMER - t! > %s\r\nEND SUB\r\n"
             "SUB Outer\r\nBusy\r\nEND SUB\r\n",
             seconds);
    fx_open_program(S, "");
    fx_write_file("main.bas", t);
    uimn_open(S, fx_path_of("main.bas"));
    session_profile(S, true);
    S->cons.capture = CAP_SBUF;
    host_key_push(FX_ENTER); /* the end's key */
    headless_set_stdout_is_screen(1);
    const uint64_t t0 = now_ns();
    uimn_run(S);
    const uint64_t wall = now_ns() - t0;
    headless_set_stdout_is_screen(0);
    pkey_flush();
    S->cons.capture = 0;
    session_profile(S, false);
    return wall;
}

/* The text line with the gutter's most, that share to *most, the lines with any to *shown. */
static uint32_t
busiest(Session *const S, double *const most, uint32_t *const shown)
{
    uint32_t best = 0;
    *most         = 0;
    *shown        = 0;

    for (uint32_t i = 0; i < uimn.text.all; i++) {
        const char *const t = gutter_text(S, i);
        const double      v = atof(t);
        *shown += *t != 0;

        if (v > *most)
            *most = v, best = i;
    }

    return best;
}

/* Text line line is Busy's loop. */
static bool
looping(Session *const S, const uint32_t line)
{
    static LineBuf b    = { .grows = true };
    const uint32_t n    = text_record(S, lmap_off(S, line), &b);
    uint32_t       lead = 0;

    while (lead < n && b.text[lead] == ' ')
        lead++;

    return n > lead + 8 && !memcmp(b.text + lead, "do: loop", 8);
}

/* A run of a third of a second at least, nearly all in Busy, sampled at 10 kHz, where the 18.2 Hz
   tick gave a sample each 55 ms. Its time is the timer's periods, late ones too: samples times the
   nominal period, which macOS's late wakes missed by a third, once read 198 ms. Checked against a
   monotonic clock: TIMER's, the wall clock, can step, and once ended the loop at 227 ms.
   The tree: the module, Outer under it, Busy under Outer once opened, TIMER's calls under Busy;
   callers first, TIMER, Busy under it. Once a native call's time was its caller's own: Busy's
   self was TIMER's 270 ms. Outer and Busy called once, TIMER each time round. The gutter's most is the busy line, lines with no samples blank. */
TEST(prof_samples_a_run_finely)
{
    const uint64_t wall = profiled_run(S, ".3");
    CHECK(S->prof.period == 100000);

    CHECK(S->prof.samples > 300); /* 3000 at the rate, a loaded machine's tenth */
    /* the run less its start, plus fires before it delivered late: 0.25 ms seen */
    CHECK(S->prof.ns <= wall + 1000000 && S->prof.ns >= wall - wall / 10);
    CHECK(strstr(uprof_summary(S), " samples in ") && strstr(uprof_summary(S), " us"));
    DlogList *l = uprof_list(S, false);
    CHECK(l && !strncmp(row(l, 0), "- (module) ", 11) && !strncmp(row(l, 1), "  + Outer ", 10));
    CHECK(strstr(row(l, 0), " ms") && strstr(row(l, 0), "100.0%"));
    CHECK(l->key(l, '*') && !strncmp(row(l, 2), "    - Busy ", 11));
    CHECK(!strncmp(row(l, 3), "        timer ", 14)); /* TIMER's own time, not Busy's */
    CHECK(atoi(row(l, 1) + CALLS_AT) == 1 && atoi(row(l, 2) + CALLS_AT) == 1);
    CHECK(atoi(row(l, 3) + CALLS_AT) > 1000); /* TIMER each time round the loop */
    CHECK(atof(row(l, 3) + NAME_AT) > 0.8 * atof(row(l, 2) + NAME_AT));
    l->sel = 1;
    CHECK(l->key(l, '-') && !strncmp(row(l, 1), "  + Outer ", 10) && l->sel == 1);
    CHECK(l->key(l, SCAN_LEFT << 8) && l->sel == 0); /* closed: to its parent */

    l = uprof_list(S, true);
    CHECK(l && !strncmp(row(l, 0), "+ timer ", 8));
    CHECK(l->key(l, SCAN_RIGHT << 8) && !strncmp(row(l, 1), "  + Busy ", 9));
    CHECK(l->key(l, SCAN_RIGHT << 8) && l->sel == 1); /* open: to its first child */
    uprof_list(S, false);

    double         most;
    uint32_t       shown;
    const uint32_t best = busiest(S, &most, &shown);
    CHECK(most >= 90);
    CHECK(looping(S, best));
    CHECK(shown <= 3); /* the busy line, a share of the run's start on the first, few others */
    fx_done(S, files);
}

/* Expand All with *, Down to Outer, Enter: Go To shows Outer. */
TEST(prof_box_goes_to_a_node)
{
    profiled_run(S, ".05");
    host_key_push('*');
    host_key_push(FX_DOWN);
    host_key_push(FX_ENTER);
    uprof_view(S);
    static LineBuf b = { .grows = true };
    const uint32_t n = text_get(S, uimn.ed.line, &b); /* the view's line */
    CHECK(n >= 9 && !memcmp(b.text, "sub Outer", 9));
    pkey_flush();
    fx_done(S, files);
}

/* Once the gutter showed the whole text's lines past a view's end: a SUB's shares under the
   module's code. */
TEST(prof_gutter_is_blank_past_the_views_lines)
{
    profiled_run(S, ".05");
    uimn.gutter = UPROF_GUTTER;
    wind_layout();
    draw_all(S);
    scrn_flip();
    const UiEdit *const e    = &uimn.ed;
    bool                pct  = false;
    const uint32_t      past = uimn.text.n > e->top ? uimn.text.n - e->top : 0;

    for (uint32_t r = past; r < e->rows; r++)
        for (uint8_t c = 0; c < UPROF_GUTTER; c++)
            pct |= (char) host_cell(0, (uint8_t) (e->row0 + r), (uint8_t) (e->x + 1 + c)) == '%';

    CHECK(past < e->rows && !pct);
    uimn.gutter = 0;
    wind_layout();
    fx_done(S, files);
}

/* Once an edit after a run moved the shares off their lines: the samples' program lines had
   moved with the edit. A line inserted at the top: the busy line's share one line down. */
TEST(prof_gutter_follows_an_edit)
{
    profiled_run(S, ".05");
    double         most;
    uint32_t       shown;
    const uint32_t best = busiest(S, &most, &shown);
    CHECK(uimn.text.first == 0);
    text_insert(S, 0, (const uint8_t *) "' x", 3);
    const uint32_t moved = busiest(S, &most, &shown);
    CHECK(moved == best + 1 && looping(S, moved) && most >= 90);
    fx_done(S, files);
}
