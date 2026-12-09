/* Input: the keys by their place, the mouse and the pads, each change an event in order, none
 * dropped.
 *
 * # How it works
 * pinp_open starts keeping events, none waiting; pinp_close stops and drops those waiting, so a
 * program that never asks keeps nothing. pinp_poll makes ready the events up to now; pinp_next
 * takes the oldest ready one.
 *
 * A key is its USB HID usage (SDL's scancode): its place on a US keyboard, whatever the layout
 * types with it. A key held repeats as the platform repeats it: PINP_KEY_REPEAT, never a second
 * down. PINP_TEXT is a character typed, as the layout types it. The mouse's x and y are the
 * screen's pixel; a wheel's value is notches, up positive. A pad is a slot from 0, the lowest free
 * when it is added; its buttons and axes are SDL's gamepad's, an axis -1 to 1.
 *
 * On DOS32 the keys are an INT 9 handler's, chained to the BIOS's, the text the BIOS's; the mouse
 * is INT 33h's, polled; there are no pads.
 */
#ifndef PLAT_PINP_H
#define PLAT_PINP_H
#include "base.h"

typedef enum : uint8_t {
    PINP_NONE,
    PINP_KEY_DOWN,
    PINP_KEY_UP,
    PINP_KEY_REPEAT,
    PINP_TEXT,
    PINP_MOUSE_MOVE,
    PINP_MOUSE_DOWN,
    PINP_MOUSE_UP,
    PINP_WHEEL,
    PINP_PAD_ADDED,
    PINP_PAD_REMOVED,
    PINP_PAD_DOWN,
    PINP_PAD_UP,
    PINP_AXIS,
} PinpKind;

/* A mouse button's code. */
enum : uint8_t { PINP_LEFT, PINP_RIGHT, PINP_MIDDLE, PINP_X1, PINP_X2 };

/* An event, 24 bytes as a page writes it (web/wasm.mjs): when, in seconds of pclk_us's clock;
   a wheel's or an axis's value; the mouse's pixel; a key's usage, a button's, a pad button's or
   an axis's number, a character's code; its PinpKind; a pad's slot. */
typedef struct {
    double at;
    float value;
    int32_t x, y;
    uint16_t code;
    uint8_t kind, pad;
} PinpEvent;

void pinp_open(void);
void pinp_close(void);
void pinp_poll(void);
bool pinp_next(PinpEvent *e);
#endif
