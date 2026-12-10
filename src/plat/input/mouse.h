/* A mouse's place and buttons, as the platform reports them, as input's events for what changed. */
#ifndef PLAT_INPUT_MOUSE_H
#define PLAT_INPUT_MOUSE_H
#include "plat/pinp.h"

/* The last reported: the pixel, the buttons down (bit n input's button n). */
typedef struct {
    int32_t x, y;
    uint8_t buttons;
} PinpMouse;

/* The mouse now at x, y, buttons down: a QX_INPUT_MOUSE_MOVE if it moved, then a down or up for each
   button that changed, each to put; m the new state. */
void pinp_mouse(
    PinpMouse *m,
    int32_t x,
    int32_t y,
    uint8_t buttons,
    void (*put)(const QxInput *)
);
#endif
