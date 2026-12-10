/* The window's keys, mouse and gamepads as input's events (plat/pinp.h), host_input_push's. */
#include "plat/host/host.h"
#include "plat/input/mouse.h"
#include "sdl.h"

enum { PADS = 8 };

/* The gamepads open, by slot: 0 a free one. */
static SDL_JoystickID pads[PADS];
static SDL_Gamepad *opened[PADS];

static void push(const QxInput e) { host_input_push(&e); }

/* The slot of the gamepad id; -1 none. */
static int32_t slot(const SDL_JoystickID id)
{
    for (int32_t i = 0; i < PADS; i++)
        if (pads[i] == id)
            return i;

    return -1;
}

static void added(const SDL_JoystickID id)
{
    const int32_t free = slot(0);
    SDL_Gamepad *const g = free < 0 || slot(id) >= 0 ? nullptr : SDL_OpenGamepad(id);

    if (!g)
        return;

    pads[free] = id;
    opened[free] = g;
    push((QxInput){.kind = QX_INPUT_PAD_ADDED, .pad = (uint8_t)free});
}

static void removed(const SDL_JoystickID id)
{
    const int32_t at = slot(id);

    if (at < 0)
        return;

    SDL_CloseGamepad(opened[at]);
    pads[at] = 0;
    opened[at] = nullptr;
    push((QxInput){.kind = QX_INPUT_PAD_REMOVED, .pad = (uint8_t)at});
}

/* An axis's value: a stick's -1 to 1, a trigger's 0 to 1. */
static float axis(const int16_t v)
{
    const float f = (float)v / SDL_JOYSTICK_AXIS_MAX;
    return f < -1 ? -1 : f;
}

void sdl_input_saw(const SDL_Event *const e)
{
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        push((QxInput){
            .kind = e->key.repeat ? QX_INPUT_KEY_REPEAT : QX_INPUT_KEY_DOWN,
            .code = (uint16_t)e->key.scancode,
        });

        const uint8_t c = sdl_text(&e->key);

        if (c)
            push((QxInput){.kind = QX_INPUT_TEXT, .code = c});

        break;
    }

    case SDL_EVENT_KEY_UP:
        push((QxInput){.kind = QX_INPUT_KEY_UP, .code = (uint16_t)e->key.scancode});

        break;

    case SDL_EVENT_MOUSE_WHEEL:
        if (e->wheel.y != 0)
            push((QxInput){
                .kind = QX_INPUT_WHEEL,
                .value = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y,
            });

        break;

    case SDL_EVENT_GAMEPAD_ADDED:
        added(e->gdevice.which);
        break;

    case SDL_EVENT_GAMEPAD_REMOVED:
        removed(e->gdevice.which);
        break;

    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (slot(e->gbutton.which) >= 0)
            push((QxInput){
                .kind = e->gbutton.down ? QX_INPUT_PAD_DOWN : QX_INPUT_PAD_UP,
                .pad = (uint8_t)slot(e->gbutton.which),
                .code = e->gbutton.button,
            });

        break;

    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (slot(e->gaxis.which) >= 0)
            push((QxInput){
                .kind = QX_INPUT_AXIS,
                .pad = (uint8_t)slot(e->gaxis.which),
                .code = e->gaxis.axis,
                .value = axis(e->gaxis.value),
            });

        break;

    default:
        break;
    }
}

void sdl_input_mouse(const int32_t x, const int32_t y, const uint8_t buttons)
{
    static PinpMouse was = {-1, -1, 0};

    pinp_mouse(&was, x, y, buttons, host_input_push);
}
