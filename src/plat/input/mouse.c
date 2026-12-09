/* A mouse's changes as input's events (mouse.h). */
#include "plat/input/mouse.h"

enum { BUTTONS = PINP_X2 + 1 };

void pinp_mouse(
    PinpMouse *const m,
    const int32_t x,
    const int32_t y,
    const uint8_t buttons,
    void (*const put)(const PinpEvent *)
)
{
    if (x != m->x || y != m->y)
        put(&(PinpEvent){.kind = PINP_MOUSE_MOVE, .x = x, .y = y});

    for (uint8_t b = 0; b < BUTTONS; b++)
        if ((buttons ^ m->buttons) >> b & 1)
            put(&(PinpEvent){
                .kind = buttons >> b & 1 ? PINP_MOUSE_DOWN : PINP_MOUSE_UP,
                .code = b,
                .x = x,
                .y = y,
            });

    *m = (PinpMouse){x, y, buttons};
}
