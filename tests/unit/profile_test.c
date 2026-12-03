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

/* The call from caller to callee's time, 0 none. */
static uint64_t
call_ns(const prof_t *const p, const uint32_t caller, const uint32_t callee)
{
    uint32_t at = 0, a, b;
    uint64_t ns;

    while (prof_call_next(p, &at, &a, &b, &ns))
        if (a == caller && b == callee)
            return ns;

    return 0;
}

/* Each sample's time to its line, and to each call on the stack, caller to callee, once: 3 calls
   5 calls 3 again counts 3 to 5 and 5 to 3, and the module to 3, as many times as there are
   samples. */
TEST(prof_counts_lines_and_calls)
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
    CHECK(call_ns(&p, 0, 3) == 40 && call_ns(&p, 3, 5) == 10 && call_ns(&p, 5, 3) == 10);
    CHECK(call_ns(&p, 3, 3) == 0 && call_ns(&p, 0, 5) == 0);

    for (uint32_t line = 100; line < 1100; line++) { /* grown, nothing lost */
        vm.line = line;
        prof_sample(&p, &vm, 5);
    }

    CHECK(prof_line(&p, 40) == 10 && prof_line(&p, 1099) == 0 && p.lines.used == 1002);
    prof_clear(&p);
    CHECK(!prof_line(&p, 40) && !call_ns(&p, 0, 3));
}

/* The first procedure's Calls rows: caller, then callee; with no callee, caller alone. */
static const DlogList *
calls_with(Session *const S, const char *const caller, const char *const callee)
{
    for (uint32_t i = 0; i < S->prof.nprocs; i++) {
        const DlogList *const l = uprof_calls(S, i);

        if (!l || !l->n)
            continue;

        const bool a = strstr(l->items, caller);
        const bool b = callee && l->n == 2 && strstr(l->items + l->size, callee);

        if (a && (callee ? b : l->n == 1))
            return l;
    }

    return nullptr;
}

/* Text line line's gutter as the screen shows it, trailing spaces cut. */
static const char *
gutter_text(Session *const S, const uint32_t line)
{
    static char s[UPROF_GUTTER + 1];
    uint8_t     n = 0;
    uprof_gutter(S, 0, 0, UPROF_GUTTER, line);
    scrn_flip();

    for (uint8_t c = 0; c < UPROF_GUTTER; c++)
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
    static LineBuf b = { .grows = true };
    const uint32_t n = text_record(S, lmap_off(S, line), &b);
    return n > 8 && !memcmp(b.text, "do: loop", 8);
}

/* A run of a third of a second at least, nearly all in Busy, sampled at 10 kHz, where the 18.2 Hz
   tick gave a sample each 55 ms. Its time is the timer's periods, late ones too: samples times the
   nominal period, which macOS's late wakes missed by a third, once read 198 ms. Checked against a
   monotonic clock: TIMER's, the wall clock, can step, and once ended the loop at 227 ms.
   Outer's calls are (module)'s and Busy; the gutter's most is the busy line, lines with no samples
   blank. */
TEST(prof_samples_a_run_finely)
{
    const uint64_t wall = profiled_run(S, ".3");
    CHECK(S->prof.period == 100000);

    CHECK(S->prof.samples > 300); /* 3000 at the rate, a loaded machine's tenth */
    /* the run less its start, plus fires before it delivered late: 0.25 ms seen */
    CHECK(S->prof.ns <= wall + 1000000 && S->prof.ns >= wall - wall / 10);
    const DlogList *const l = uprof_list(S, false);
    CHECK(l && l->n == 3);
    CHECK(!strncmp(l->items, "Busy ", 5));
    CHECK(strstr(l->items, " ms") && strstr(l->items, "%"));
    CHECK(strstr(uprof_summary(S), " samples in ") && strstr(uprof_summary(S), " us"));

    CHECK(calls_with(S, "  called by (module)", "  calls Busy"));
    CHECK(calls_with(S, "  called by Outer", nullptr));

    double         most;
    uint32_t       shown;
    const uint32_t best = busiest(S, &most, &shown);
    CHECK(most >= 90);
    CHECK(looping(S, best));
    CHECK(shown <= 3); /* the busy line, a share of the run's start on the first, few others */
    fx_done(S, files);
}

/* Alt+C on Busy, the most first, then Alt+G on its caller: Outer shown. */
TEST(prof_calls_box_goes_to_a_caller)
{
    profiled_run(S, ".05");
    host_key_push(FX_ALT_C);
    host_key_push(FX_ALT_G);
    host_term_set_shift(PKEY_ALT); /* a hotkey's Alt held */
    uprof_view(S);
    host_term_set_shift(0);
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
