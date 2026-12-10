/* The host's input (plat/pinp.h): the 8042's bytes as the keyboard's, a window's events past its
   ring. */
#include "plat/host/host.h"
#include "plat/input/set1.h"
#include "plat/pkey.h"
#include "plat/psys.h"
#include "unit.h"

enum : uint16_t { SPACE = 0x2C, LEFT = 0x50, KP_4 = 0x5C };

/* The 8042's bytes as the keyboard's: a grey key after E0, a code again while held a repeat,
   Pause's six bytes its down and up, E0 2A's fake shift nothing. */
TEST(pinp_set1_bytes)
{
    static const uint8_t bytes[] =
        {0x4B, 0x4B, 0xE0, 0x4B, 0xCB, 0xE0, 0xCB, 0xE0, 0x2A, 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5};

    static const struct {
        QxInputKind kind;
        uint16_t usage;
    } want[] = {
        {QX_INPUT_KEY_DOWN, KP_4},
        {QX_INPUT_KEY_REPEAT, KP_4},
        {QX_INPUT_KEY_DOWN, LEFT},
        {QX_INPUT_KEY_UP, KP_4},
        {QX_INPUT_KEY_UP, LEFT},
        {QX_INPUT_KEY_DOWN, 0x48},
        {QX_INPUT_KEY_UP, 0x48},
    };

    Set1 s = {};

    uint32_t got = 0;

    for (uint32_t i = 0; i < countof(bytes); i++) {
        QxInputKind kind;
        uint16_t usage;

        if (!set1_feed(&s, bytes[i], &kind, &usage))
            continue;

        CHECK(got < countof(want) && kind == want[got].kind && usage == want[got].usage);
        got++;
    }

    CHECK(got == countof(want));
}

/* A byte given the 8042 with D2 is the keyboard's: input sees it, as DOS's INT 9 would. */
TEST(pinp_8042_keys)
{
    pinp_poll();
    psys_outp(0x64, 0xD2);
    psys_outp(0x60, 0x39);
    psys_outp(0x64, 0xD2);
    psys_outp(0x60, 0xB9);
    pinp_poll();

    QxInput e;
    CHECK(pinp_next(&e) && e.kind == QX_INPUT_KEY_DOWN && e.code == SPACE);
    CHECK(pinp_next(&e) && e.kind == QX_INPUT_KEY_UP && e.code == SPACE);
    CHECK(!pinp_next(&e));
    pinp_close();
    pkey_flush();
    CHECK(psys_inp(0x60) == 0x39 && psys_inp(0x60) == 0xB9); /* port 60h's too */
}

/* A window's events, more than the ring holds, before the run polls: every one comes, in order,
   the rest as the window's frames make room. Port 60h's 32 bytes dropped the rest. */
TEST(pinp_a_window_loses_nothing)
{
    enum { EVENTS = 3 * HOST_INPUT + 7 };

    pinp_poll();

    for (uint32_t i = 0; i < EVENTS; i++)
        host_input_push(&(QxInput){.kind = QX_INPUT_MOUSE_MOVE, .x = (int32_t)i});

    for (uint32_t frame = 0; frame < 4; frame++) {
        pinp_poll();
        host_input_flush();
    }

    QxInput e;
    uint32_t n = 0;

    while (pinp_next(&e))
        n += e.x == (int32_t)n;

    CHECK(n == EVENTS);
    pinp_close();
}
