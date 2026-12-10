/* hid's entries, called as BASIC calls them, over the host's input (plat/pinp.h): a script's
   changes made ready at each update, as a window's come between two. */
#include <stdio.h>
#include "hid_qx.h"
#include "io/native.h"
#include "plat/host/host.h"
#include "session.h"
#include "unit.h"

enum : uint16_t { H = 0x0B, I = 0x0C, SPACE = 0x2C, LEFT = 0x50, ILLEGAL_CALL = 5 };

/* A call's error (0 none) and result. */
typedef struct {
    uint8_t error;
    QxArg result;
} Called;

static Called hid_call(Session *const S, const char *const name, const QxArg *const args)
{
    const QxEntry *const e =
        natv_entry(qx_init_hid(&S->natv.host), "", name, (uint32_t)strlen(name));
    char why[FAULT_WHY];
    NatvCall c = {
        .c = {.host = &S->natv.host, .arg = args},
        .why = why
    }; /* as vm/ncall.c makes it */

    if (!e)
        return (Called){.error = 255};

    e->fn(&c.c);
    return (Called){c.c.error, c.c.result};
}

#define I(v) ((QxArg){.i = (int32_t)(v)})
#define CALL(name, ...) hid_call(S, name, (const QxArg[]){__VA_ARGS__ __VA_OPT__(, )(QxArg){}})
#define INT(name, ...) CALL(name __VA_OPT__(, ) __VA_ARGS__).result.i

/* hid fresh, the host keeping nothing, steps made ready at its updates: static, as the host
   keeps them. */
static void script(Session *const S, const HostInputStep *const steps, const uint32_t n)
{
    qx_init_hid(&S->natv.host)->stop();
    pinp_close();
    host_input_script(steps, n);
}

/* A key's change k made ready at an update. */
#define KEY(update, k, usage)                                                                      \
    {                                                                                              \
        (update), { .kind = (k), .code = (usage) }                                                 \
    }

/* This update's changes, kind:code each, into out. */
static const char *changes(Session *const S)
{
    static char out[512];
    uint32_t n = 0;
    hid_hidevent e;

    out[0] = 0;

    while (CALL("poll", (QxArg){.ref = &e}).result.i)
        n += (uint32_t)snprintf(out + n, sizeof out - n, "%d:%d,", e.kind, e.code);

    return out;
}

/* The lag the port 60h's keys had: a key held, repeating, while another goes down and up between
   two updates. Both keys' changes come at that update, in order; the repeats change nothing. */
TEST(hid_a_held_key_and_another_between_two_updates)
{
    static const HostInputStep steps[] = {
        KEY(1, QX_INPUT_KEY_DOWN, LEFT),
        KEY(2, QX_INPUT_KEY_REPEAT, LEFT),
        KEY(2, QX_INPUT_KEY_REPEAT, LEFT),
        KEY(2, QX_INPUT_KEY_DOWN, SPACE),
        KEY(2, QX_INPUT_KEY_REPEAT, LEFT),
        KEY(2, QX_INPUT_KEY_UP, SPACE),
        KEY(2, QX_INPUT_KEY_REPEAT, LEFT),
    };

    script(S, steps, countof(steps));
    CALL("update");
    CHECK(!strcmp(changes(S), "1:80,"));
    CALL("update");
    CHECK(!strcmp(changes(S), "3:80,3:80,1:44,3:80,2:44,3:80,"));
    CHECK(INT("key_down", I(LEFT)) == -1 && INT("key_pressed", I(LEFT)) == 0);
    CHECK(INT("key_pressed", I(SPACE)) == -1 && INT("key_released", I(SPACE)) == -1);
    CHECK(INT("key_down", I(SPACE)) == 0);
}

/* A key held through many repeats comes up: seen at the next update, none of it dropped. Port
   60h's 32 bytes dropped what came after them, the key's coming up too: held for good. */
TEST(hid_a_release_after_many_repeats)
{
    enum { REPEATS = 500 };

    static HostInputStep steps[REPEATS + 2];
    steps[0] = (HostInputStep)KEY(1, QX_INPUT_KEY_DOWN, LEFT);

    for (uint32_t i = 1; i <= REPEATS; i++)
        steps[i] = (HostInputStep)KEY(2, QX_INPUT_KEY_REPEAT, LEFT);

    steps[REPEATS + 1] = (HostInputStep)KEY(2, QX_INPUT_KEY_UP, LEFT);
    script(S, steps, countof(steps));
    CALL("update");
    CALL("update");
    CHECK(INT("key_down", I(LEFT)) == 0 && INT("key_released", I(LEFT)) == -1);
}

/* Thousands of changes between two updates: every one comes, in order. */
TEST(hid_nothing_is_lost_between_updates)
{
    enum { PRESSES = 2000 };

    static HostInputStep steps[2 * PRESSES];

    for (uint32_t i = 0; i < PRESSES; i++) {
        const uint16_t usage = i % 2 ? H : I;
        steps[2 * i] = (HostInputStep)KEY(1, QX_INPUT_KEY_DOWN, usage);
        steps[2 * i + 1] = (HostInputStep)KEY(1, QX_INPUT_KEY_UP, usage);
    }

    script(S, steps, countof(steps));
    CALL("update");

    hid_hidevent e;
    uint32_t n = 0;

    while (CALL("poll", (QxArg){.ref = &e}).result.i)
        n += e.code == (n / 2 % 2 ? H : I) && e.kind == (n % 2 ? 2 : 1);

    CHECK(n == 2 * PRESSES);
}

/* Pressed and released hold for the update they came at, and no other. Before the first, every
   key read pressed and released: a loop till a key's release never ran. */
TEST(hid_pressed_and_released_last_one_update)
{
    static const HostInputStep steps[] = {
        KEY(1, QX_INPUT_KEY_DOWN, SPACE),
        KEY(3, QX_INPUT_KEY_UP, SPACE)
    };
    static const int32_t want[][4] = {
        {0, 0, 0, 0},
        {-1, -1, 0, 0},
        {-1, 0, 0, 0},
        {0, 0, -1, 0},
        {0, 0, 0, 0},
    };

    script(S, steps, countof(steps));

    for (uint32_t i = 0; i < countof(want); i++) {
        if (i)
            CALL("update");

        CHECK(INT("key_down", I(SPACE)) == want[i][0]);
        CHECK(INT("key_pressed", I(SPACE)) == want[i][1]);
        CHECK(INT("key_released", I(SPACE)) == want[i][2]);
        CHECK(INT("mouse_pressed", I(QX_BUTTON_LEFT)) == want[i][3]);
    }
}

/* The mouse's place, buttons and wheel; a pad's buttons and axes, there till it goes. */
TEST(hid_mouse_and_pad_state)
{
    enum { PAD_Y = 3, LEFT_TRIGGER = 4 };

    static const HostInputStep steps[] = {
        {1, {.kind = QX_INPUT_MOUSE_MOVE, .x = 10, .y = 20}},
        {1, {.kind = QX_INPUT_MOUSE_DOWN, .code = QX_BUTTON_RIGHT, .x = 11, .y = 21}},
        {1, {.kind = QX_INPUT_WHEEL, .value = 1}},
        {1, {.kind = QX_INPUT_WHEEL, .value = 2}},
        {1, {.kind = QX_INPUT_PAD_ADDED, .pad = 1}},
        {1, {.kind = QX_INPUT_PAD_DOWN, .pad = 1, .code = PAD_Y}},
        {1, {.kind = QX_INPUT_AXIS, .pad = 1, .code = LEFT_TRIGGER, .value = 0.5F}},
        {2, {.kind = QX_INPUT_MOUSE_UP, .code = QX_BUTTON_RIGHT, .x = 12, .y = 22}},
        {2, {.kind = QX_INPUT_PAD_REMOVED, .pad = 1}},
    };

    script(S, steps, countof(steps));
    CALL("update");
    CHECK(INT("mouse_x") == 11 && INT("mouse_y") == 21);
    CHECK(
        INT("mouse_down", I(QX_BUTTON_RIGHT)) == -1 &&
        INT("mouse_pressed", I(QX_BUTTON_RIGHT)) == -1
    );
    CHECK(CALL("wheel").result.f == 3 && INT("pads") == 2);
    CHECK(INT("pad_down", I(1), I(PAD_Y)) == -1 && INT("pad_pressed", I(1), I(PAD_Y)) == -1);
    CHECK(
        CALL("axis", I(1), I(LEFT_TRIGGER)).result.f == 0.5F && INT("pad_down", I(0), I(PAD_Y)) == 0
    );
    CHECK(!strcmp(changes(S), "6:1,8:0,8:0,9:0,11:3,13:4,"));

    CALL("update");
    CHECK(INT("mouse_x") == 12 && INT("mouse_down", I(QX_BUTTON_RIGHT)) == 0);
    CHECK(INT("mouse_released", I(QX_BUTTON_RIGHT)) == -1 && CALL("wheel").result.f == 0);
    CHECK(INT("pads") == 0 && INT("pad_down", I(1), I(PAD_Y)) == 0);
    CHECK(CALL("axis", I(1), I(LEFT_TRIGGER)).result.f == 0);
    CHECK(!strcmp(changes(S), "7:1,10:0,"));
}

/* The text typed, as the layout spells it: till the next update. */
TEST(hid_typed_text)
{
    static const HostInputStep steps[] = {
        {1, {.kind = QX_INPUT_TEXT, .code = 'h'}},
        {1, {.kind = QX_INPUT_TEXT, .code = 'I'}},
    };

    script(S, steps, countof(steps));
    CALL("update");
    const QxStr t = CALL("typed").result.s;
    CHECK_TEXT(t.ptr, t.len, "hI");
    CALL("update");
    CHECK(CALL("typed").result.s.len == 0);
}

/* A key, button, pad button or axis hid has not is an Illegal function call, not another's
   state read past its own. */
TEST(hid_a_code_it_has_not_is_illegal)
{
    script(S, nullptr, 0);
    CALL("update");
    CHECK(CALL("key_down", I(256)).error == ILLEGAL_CALL);
    CHECK(CALL("key_pressed", I(-1)).error == ILLEGAL_CALL);
    CHECK(CALL("mouse_down", I(QX_BUTTON_X2 + 1)).error == ILLEGAL_CALL);
    CHECK(CALL("pad_down", I(0), I(15)).error == ILLEGAL_CALL);
    CHECK(CALL("axis", I(0), I(6)).error == ILLEGAL_CALL);
    CHECK(!CALL("pad_down", I(9), I(0)).error && !CALL("key_down", I(255)).error);
}
