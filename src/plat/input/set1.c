/* A keyboard's set-1 bytes as key events. How it works: set1.h. */
#include "plat/input/set1.h"

enum : uint8_t {
    E0 = 0xE0,
    E1 = 0xE1,
    BREAK = 0x80,
    PAUSE_BYTES = 5,
    FAKE_SHIFT = 0x2A,
    FAKE_RSHIFT = 0x36
};
enum : uint16_t { PAUSE = 0x48 };

/* A key's usage by its code alone; 0 none. */
static const uint8_t bare[0x59] = {
    0,    0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A,
    0x2B, 0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0,
    0x04, 0x16, 0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34, 0x35, 0xE1, 0x31, 0x1D,
    0x1B, 0x06, 0x19, 0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, 0xE2, 0x2C, 0x39, 0x3A,
    0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, 0x60, 0x61, 0x56,
    0x5C, 0x5D, 0x5E, 0x57, 0x59, 0x5A, 0x5B, 0x62, 0x63, 0,    0,    0x64, 0x44, 0x45,
};

/* A grey key's usage, its code after E0; 0 none. */
static uint8_t grey(const uint8_t code)
{
    static const uint8_t keys[][2] = {
        {0x1C, 0x58}, {0x1D, 0xE4}, {0x35, 0x54}, {0x37, 0x46}, {0x38, 0xE6},
        {0x46, 0x48}, {0x47, 0x4A}, {0x48, 0x52}, {0x49, 0x4B}, {0x4B, 0x50},
        {0x4D, 0x4F}, {0x4F, 0x4D}, {0x50, 0x51}, {0x51, 0x4E}, {0x52, 0x49},
        {0x53, 0x4C}, {0x5B, 0xE3}, {0x5C, 0xE7}, {0x5D, 0x65},
    };

    for (uint32_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        if (keys[i][0] == code)
            return keys[i][1];

    return 0;
}

/* Pause's six bytes: down at its third, up at its last. */
static bool set1_pause(Set1 *const s, QxInputKind *const kind, uint16_t *const usage)
{
    s->pause++;

    if (s->pause != 2 && s->pause != PAUSE_BYTES)
        return false;

    *kind = s->pause == 2 ? QX_INPUT_KEY_DOWN : QX_INPUT_KEY_UP;
    *usage = PAUSE;

    if (s->pause == PAUSE_BYTES)
        s->prefix = 0;

    return true;
}

bool set1_feed(Set1 *const s, const uint8_t b, QxInputKind *const kind, uint16_t *const usage)
{
    if (s->prefix == E1)
        return set1_pause(s, kind, usage);

    if (b == E0 || b == E1) {
        s->prefix = b;
        s->pause = 0;
        return false;
    }

    const bool is_grey = s->prefix == E0;
    const uint8_t code = b & ~BREAK;
    s->prefix = 0;

    if (is_grey && (code == FAKE_SHIFT || code == FAKE_RSHIFT))
        return false;

    *usage = is_grey ? grey(code) : code < sizeof bare ? bare[code] : 0;

    if (!*usage)
        return false;

    const uint32_t at = code | (is_grey ? BREAK : 0), bit = 1u << at % 32;
    uint32_t *const word = &s->held[at / 32];

    if (b & BREAK) {
        *kind = QX_INPUT_KEY_UP;
        *word &= ~bit;
    } else {
        *kind = *word & bit ? QX_INPUT_KEY_REPEAT : QX_INPUT_KEY_DOWN;
        *word |= bit;
    }

    return true;
}
