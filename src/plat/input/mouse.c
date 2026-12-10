/* A mouse's changes as input's events (mouse.h). */
#include "plat/input/mouse.h"

enum { BUTTONS = QX_BUTTON_X2 + 1 };

void pinp_mouse(
    PinpMouse *const m,
    const int32_t x,
    const int32_t y,
    const uint8_t buttons,
    void (*const put)(const QxInput *)
)
{
    if (x != m->x || y != m->y)
        put(&(QxInput){.kind = QX_INPUT_MOUSE_MOVE, .x = x, .y = y});

    for (uint8_t b = 0; b < BUTTONS; b++)
        if ((buttons ^ m->buttons) >> b & 1)
            put(&(QxInput){
                .kind = buttons >> b & 1 ? QX_INPUT_MOUSE_DOWN : QX_INPUT_MOUSE_UP,
                .code = b,
                .x = x,
                .y = y,
            });

    *m = (PinpMouse){x, y, buttons};
}
