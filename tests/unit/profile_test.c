/* The profiler: its samples counted by procedure, a run sampled at the host's rate, and the
   Profile box's rows. */
#include <string.h>

#include "plat/host/host.h"
#include "plat/pkey.h"
#include "session.h"
#include "ui/profile.h"
#include "ui/uimain.h"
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

/* A run of a third of a second at least, nearly all in Busy, sampled at 10 kHz, where the 18.2 Hz
   tick gave a sample each 55 ms. Its time is the timer's periods, late ones too: samples times the
   nominal period, which macOS's late wakes missed by a third, once read 198 ms. */
TEST(prof_samples_a_run_finely)
{
    fx_open_program(S, "");
    fx_write_file("main.bas",
                  "DECLARE SUB Busy ()\r\nBusy\r\nSUB Busy\r\nt! = TIMER\r\n"
                  "DO: LOOP UNTIL TIMER - t! > .3\r\nEND SUB\r\n");
    uimn_open(S, fx_path_of("main.bas"));
    session_profile(S, true);
    CHECK(S->prof.period == 100000);
    S->cons.capture = CAP_SBUF;
    host_key_push(FX_ENTER); /* the end's key */
    headless_set_stdout_is_screen(1);
    uimn_run(S);
    headless_set_stdout_is_screen(0);
    pkey_flush();
    S->cons.capture = 0;
    session_profile(S, false);

    CHECK(S->prof.samples > 300);   /* 3000 at the rate, a loaded machine's tenth */
    CHECK(S->prof.ns >= 280000000); /* TIMER's 0.3 s, less the run's start */
    const DlogList *const l = uprof_list(S, false);
    CHECK(l && l->n == 2);
    CHECK(!strncmp(l->items, "Busy ", 5));
    CHECK(strstr(l->items, " ms") && strstr(l->items, "%"));
    CHECK(!strncmp(l->items + l->size, "(module)", 8));
    CHECK(strstr(uprof_summary(S), " samples in ") && strstr(uprof_summary(S), " us"));
    fx_done(S, files);
}
