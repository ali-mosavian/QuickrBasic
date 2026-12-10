/* Input on DOS32 (plat/pinp.h).
 *
 * # How it works
 * While input is open, pkbd.asm's INT 9 handler rings each keyboard byte with the character the
 * BIOS made of it. pinp_poll decodes the bytes since the last (input/set1.h) and reads INT 33h's
 * mouse for what changed. There are no pads.
 */
#include "dos.h"
#include "plat/input/mouse.h"
#include "plat/input/queue.h"
#include "plat/input/set1.h"
#include "plat/pclk.h"
#include "plat/pinp.h"
#include "plat/pmou.h"

enum { KEYBOARD_RING = 4096, CHAR_SHIFT = 8, FIRST_TEXT = 0x20, LAST_TEXT = 0x7E };

CDECL void pkbd_hook(void);
CDECL void pkbd_unhook(void);
extern volatile uint16_t pkbd_ring[KEYBOARD_RING];
extern volatile uint32_t pkbd_pushed;

static struct {
    PinpQueue waiting;
    bool open;
    uint32_t read; /* pkbd_pushed at the last poll */
    Set1 keyboard;
    PinpMouse mouse;
} in;

static void put(const QxInput *const e)
{
    QxInput at = *e;
    at.at = (double)pclk_us() / 1e6;
    pinp_queue_put(&in.waiting, &at);
}

static void open_input(void)
{
    pinp_queue_empty(&in.waiting);
    in.read = pkbd_pushed;
    in.keyboard = (Set1){};

    in.mouse = (PinpMouse){-1, -1, 0};

    in.open = true;
    pkbd_hook();
}

void pinp_close(void)
{
    if (!in.open)
        return;

    pkbd_unhook();
    in.open = false;
    pinp_queue_empty(&in.waiting);
}

/* A ringed byte: its key event, then the character typed with it. */
static void keyboard(const uint16_t rung)
{
    QxInputKind kind;
    uint16_t usage;
    const uint8_t c = (uint8_t)(rung >> CHAR_SHIFT);

    if (set1_feed(&in.keyboard, (uint8_t)rung, &kind, &usage))
        put(&(QxInput){.kind = kind, .code = usage});

    if (c >= FIRST_TEXT && c <= LAST_TEXT)
        put(&(QxInput){.kind = QX_INPUT_TEXT, .code = c});
}

void pinp_poll(void)
{
    if (!in.open)
        open_input();

    const uint32_t end = pkbd_pushed;
    const uint32_t from = end - in.read > KEYBOARD_RING ? end - KEYBOARD_RING : in.read;

    for (uint32_t at = from; at != end; at++)
        keyboard(pkbd_ring[at % KEYBOARD_RING]);

    in.read = end;

    if (pmou_there()) {
        const PmouState m = pmou_state();
        pinp_mouse(&in.mouse, m.x, m.y, m.buttons & 7, put);
    }
}

bool pinp_next(QxInput *const e) { return pinp_queue_take(&in.waiting, e); }
