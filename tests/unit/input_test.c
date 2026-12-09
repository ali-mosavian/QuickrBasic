/* stdlib/input.bas over the host's input (plat/pinp.h): a script's events made ready at each
   update, as a window's come between two; the 8042's keys (port 64h's D2). */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "session.h"
#include "plat/host/host.h"
#include "plat/input/set1.h"
#include "plat/pkey.h"
#include "plat/psys.h"
#include "qr/qr.h"
#include "unit.h"

enum : uint16_t { A = 0x04, H = 0x0B, I = 0x0C, SPACE = 0x2C, LEFT = 0x50, KP_4 = 0x5C };

static HostInputStep key(const uint32_t poll, const PinpKind kind, const uint16_t usage)
{
    return (HostInputStep){poll, {.kind = kind, .code = usage}};
}

/* src, Quickr importing input's names, run with steps made ready at its updates: its output. */
static const char *run(
    Session *const S,
    const HostInputStep *const steps,
    const uint32_t n,
    const char *const src
)
{
    static char out[4096];
    char path[] = "/tmp/qb_unit_XXXXXX.bas";
    FILE *const f = fdopen(mkstemps(path, 4), "wb");
    CHECK(
        f && fprintf(
                 f,
                 "option dialect quickr\nimport input\n"
                 "from input import Key, Button, Pad, Axis, InputEvent, InputKind\n%s",
                 src
             ) > 0
    );
    fclose(f);
    session_new(S);
    snprintf(S->repl.file, sizeof S->repl.file, "%s", path);
    CHECK(!qr_build(S));
    remove(path);
    host_input_script(steps, n);
    CHECK(unit_typed(S, "RUN") == ST_OK);
    host_input_script(nullptr, 0);
    snprintf(out, sizeof out, "%.*s", (int)S->cons.sblen, (const char *)S->cons.sbuf);
    return out;
}

/* s with its line ends dropped, into out. */
static void unended(const char *const s, char *const out, const size_t size)
{
    size_t n = 0;

    for (size_t i = 0; s[i] && n + 1 < size; i++)
        if (s[i] != '\r' && s[i] != '\n')
            out[n++] = s[i];

    out[n] = 0;
}

/* got as want, line ends aside: the capture ends a line with CR alone. Both printed when not. */
static void check_out(const char *const got, const char *const want, const int line)
{
    char g[4096], w[4096];
    unended(got, g, sizeof g);
    unended(want, w, sizeof w);

    if (strcmp(g, w)) {
        fprintf(stderr, "line %d got:\n%s\nwant:\n%s\n", line, g, w);
        unit_fail(__FILE__, line, "output");
    }
}
#define CHECK_OUT(got, want) check_out((got), (want), __LINE__)

/* Prints each of this update's changes: its kind and what of. */
static const char changes[] = "function changes()\n"
                              "    var e as InputEvent\n"
                              "    while input.next(e)\n"
                              "        print e.kind; \" \"; e.key; \",\";\n"
                              "    wend\n"
                              "    print\n"
                              "end function\n";

/* The lag the port 60h's keys had: a key held, repeating, while another goes down and up between
   two updates. Both keys' changes come at that update, in order; the repeats change nothing. */
TEST(input_a_held_key_and_another_between_two_updates)
{
    const HostInputStep steps[] = {
        key(1, PINP_KEY_DOWN, LEFT),
        key(2, PINP_KEY_REPEAT, LEFT),
        key(2, PINP_KEY_REPEAT, LEFT),
        key(2, PINP_KEY_DOWN, SPACE),
        key(2, PINP_KEY_REPEAT, LEFT),
        key(2, PINP_KEY_UP, SPACE),
        key(2, PINP_KEY_REPEAT, LEFT),
    };

    char src[1024];
    snprintf(
        src,
        sizeof src,
        "%sinput.update()\nchanges()\ninput.update()\nchanges()\n"
        "print input.key_down(Key.left); input.key_pressed(Key.left); "
        "input.key_pressed(Key.space); input.key_released(Key.space); "
        "input.key_down(Key.space)\n",
        changes
    );

    CHECK_OUT(
        run(S, steps, countof(steps), src),
        "key_down left,\n"
        "key_repeat left,key_repeat left,key_down space,key_repeat left,key_up space,"
        "key_repeat left,\n"
        "truefalsetruetruefalse\n"
    );
}

/* A key held through many repeats comes up: seen at the next update, none of it dropped. Port
   60h's 32 bytes dropped what came after them, the key's coming up too: held for good. */
TEST(input_a_release_after_many_repeats)
{
    enum { REPEATS = 500 };

    static HostInputStep steps[REPEATS + 2];
    steps[0] = key(1, PINP_KEY_DOWN, LEFT);

    for (uint32_t i = 1; i <= REPEATS; i++)
        steps[i] = key(2, PINP_KEY_REPEAT, LEFT);

    steps[REPEATS + 1] = key(2, PINP_KEY_UP, LEFT);

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "input.update()\ninput.update()\n"
            "print input.key_down(Key.left); input.key_released(Key.left)\n"),
        "falsetrue\n"
    );
}

/* Thousands of changes between two updates: every one comes, in order. */
TEST(input_nothing_is_lost_between_updates)
{
    enum { PRESSES = 2000 };

    static HostInputStep steps[2 * PRESSES];

    for (uint32_t i = 0; i < PRESSES; i++) {
        const uint16_t usage = i % 2 ? H : I;
        steps[2 * i] = key(1, PINP_KEY_DOWN, usage);
        steps[2 * i + 1] = key(1, PINP_KEY_UP, usage);
    }

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "input.update()\nvar e as InputEvent\nvar n = 0\nvar right = 0\n"
            "while input.next(e)\n"
            "    let want = Key.h if n div 2 mod 2 = 1 else Key.i\n"
            "    if e.key = want then right += 1\n"
            "    n += 1\n"
            "wend\nprint n; \" \"; right\n"),
        "4000 4000\n"
    );
}

/* Pressed and released hold for the update they came at, and no other. Before the first, every
   key read pressed and released: a loop till a key's release never ran. */
TEST(input_pressed_and_released_last_one_update)
{
    const HostInputStep steps[] = {key(1, PINP_KEY_DOWN, SPACE), key(3, PINP_KEY_UP, SPACE)};

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "function show()\n"
            "    print input.key_down(Key.space); \" \"; input.key_pressed(Key.space); \" \"; "
            "input.key_released(Key.space); \" \"; input.mouse_pressed(Button.left)\n"
            "end function\n"
            "show()\nfor i in 0..4\n    input.update()\n    show()\nnext\n"),
        "false false false false\n"
        "true true false false\ntrue false false false\nfalse false true false\n"
        "false false false false\n"
    );
}

/* The mouse's place, buttons and wheel; a pad's buttons and axes, there till it goes. */
TEST(input_mouse_and_pad_state)
{
    const HostInputStep steps[] = {
        {1, {.kind = PINP_MOUSE_MOVE, .x = 10, .y = 20}},
        {1, {.kind = PINP_MOUSE_DOWN, .code = PINP_RIGHT, .x = 11, .y = 21}},
        {1, {.kind = PINP_WHEEL, .value = 1}},
        {1, {.kind = PINP_WHEEL, .value = 2}},
        {1, {.kind = PINP_PAD_ADDED, .pad = 1}},
        {1, {.kind = PINP_PAD_DOWN, .pad = 1, .code = 3}},
        {1, {.kind = PINP_AXIS, .pad = 1, .code = 4, .value = 0.5F}},
        {2, {.kind = PINP_MOUSE_UP, .code = PINP_RIGHT, .x = 12, .y = 22}},
        {2, {.kind = PINP_PAD_REMOVED, .pad = 1}},
    };

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "for i in 0..2\n    input.update()\n"
            "    print input.mouse_x(); \" \"; input.mouse_y(); \" \"; "
            "input.mouse_down(Button.right); \" \"; input.mouse_pressed(Button.right); \" \"; "
            "input.mouse_released(Button.right); \" \"; input.wheel(); \" \"; input.pads(); \" \"; "
            "input.pad_down(1, Pad.y); \" \"; input.pad_pressed(1, Pad.y); \" \"; "
            "input.axis(1, Axis.left_trigger); \" \"; input.pad_down(0, Pad.y)\n"
            "    var e as InputEvent\n"
            "    while input.next(e)\n"
            "        print e.kind; \" \";\n"
            "    wend\n"
            "    print\nnext\n"),
        "11 21 true true false 3.0 2 true true 0.5 false\n"
        "mouse_down wheel wheel pad_added pad_down axis \n"
        "12 22 false false true 0.0 0 false false 0.0 false\n"
        "mouse_up pad_removed \n"
    );
}

/* The text typed, as the layout spells it: till the next update. */
TEST(input_typed_text)
{
    const HostInputStep steps[] = {
        {1, {.kind = PINP_TEXT, .code = 'h'}},
        {1, {.kind = PINP_TEXT, .code = 'I'}},
    };

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "input.update()\nprint input.typed(); \"|\";\ninput.update()\n"
            "print input.typed(); \"|\"\n"),
        "hI||\n"
    );
}

/* keys.down is the key held, not a guess from INKEY$'s keys: held without repeats past 0.55 s
   it read up, and up again it read down for as long. */
TEST(input_keys_down_is_held)
{
    const HostInputStep steps[] = {key(1, PINP_KEY_DOWN, A), key(3, PINP_KEY_UP, A)};

    CHECK_OUT(
        run(S,
            steps,
            countof(steps),
            "import keys\nimport time\n"
            "print keys.down(Key.a);\ntime.sleep(0.6)\nprint keys.down(Key.a);\n"
            "print keys.down(Key.a)\n"),
        "truetruefalse\n"
    );
}

/* The 8042's bytes as the keyboard's: a grey key after E0, a code again while held a repeat,
   Pause's six bytes its down and up, E0 2A's fake shift nothing. */
TEST(input_set1_bytes)
{
    static const uint8_t bytes[] =
        {0x4B, 0x4B, 0xE0, 0x4B, 0xCB, 0xE0, 0xCB, 0xE0, 0x2A, 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5};

    static const struct {
        PinpKind kind;
        uint16_t usage;
    } want[] = {
        {PINP_KEY_DOWN, KP_4},
        {PINP_KEY_REPEAT, KP_4},
        {PINP_KEY_DOWN, LEFT},
        {PINP_KEY_UP, KP_4},
        {PINP_KEY_UP, LEFT},
        {PINP_KEY_DOWN, 0x48},
        {PINP_KEY_UP, 0x48},
    };

    Set1 s = {};

    uint32_t got = 0;

    for (uint32_t i = 0; i < countof(bytes); i++) {
        PinpKind kind;
        uint16_t usage;

        if (!set1_feed(&s, bytes[i], &kind, &usage))
            continue;

        CHECK(got < countof(want) && kind == want[got].kind && usage == want[got].usage);
        got++;
    }

    CHECK(got == countof(want));
}

/* A byte given the 8042 with D2 is the keyboard's: input sees it, as DOS's INT 9 would. */
TEST(input_8042_keys)
{
    pinp_open();
    psys_outp(0x64, 0xD2);
    psys_outp(0x60, 0x39);
    psys_outp(0x64, 0xD2);
    psys_outp(0x60, 0xB9);
    pinp_poll();

    PinpEvent e;
    CHECK(pinp_next(&e) && e.kind == PINP_KEY_DOWN && e.code == SPACE);
    CHECK(pinp_next(&e) && e.kind == PINP_KEY_UP && e.code == SPACE);
    CHECK(!pinp_next(&e));
    pinp_close();
    pkey_flush();
    CHECK(psys_inp(0x60) == 0x39 && psys_inp(0x60) == 0xB9); /* port 60h's too */
}

/* A window's events, more than the ring holds, before the run polls: every one comes, in order,
   the rest as the window's frames make room. Port 60h's 32 bytes dropped the rest. */
TEST(input_a_window_loses_nothing)
{
    enum { EVENTS = 3 * HOST_INPUT + 7 };

    pinp_open();

    for (uint32_t i = 0; i < EVENTS; i++)
        host_input_push(&(PinpEvent){.kind = PINP_MOUSE_MOVE, .x = (int32_t)i});

    for (uint32_t frame = 0; frame < 4; frame++) {
        pinp_poll();
        host_input_flush();
    }

    PinpEvent e;
    uint32_t n = 0;

    while (pinp_next(&e))
        n += e.x == (int32_t)n;

    CHECK(n == EVENTS);
    pinp_close();
}
