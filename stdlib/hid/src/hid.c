/* hid: the keyboard, the mouse and the pads (hid.bas), over the host's changes (qx.h's QxInput).
 *
 * # How it works
 * update counts updates from 1 and takes each change the host made ready into the state: each key,
 * button and pad button down now and the update it last went down and came up in, so pressed and
 * released hold for that one update with nothing cleared; the mouse's pixel, the wheel's notches,
 * the text typed; each change but text and a move kept for poll, in order. The text and the
 * changes grow in the host's memory.
 */
#include <stddef.h>
#include "hid_qx.h"

enum { KEYS = 256, BUTTONS = 5, PAD_BUTTONS = 15, AXES = 6, PADS = 8, ILLEGAL_CALL = 5 };

/* A key's or a button's: down now; the update it last went down in, and came up in (0 never). */
typedef struct {
    bool down;
    uint32_t went_down, came_up;
} Held;

typedef struct {
    bool on;
    Held held[PAD_BUTTONS];
    float axes[AXES];
} Pad;

static struct {
    uint32_t updates;
    Held keys[KEYS], buttons[BUTTONS];
    Pad pads[PADS];
    int32_t x, y;
    float notches;
    char *text;
    uint32_t typed, text_cap;
    hid_hidevent *changes;
    uint32_t kept, read, changes_cap;
} hid;

void hid_init(void) {}

void hid_start(void) {}

void hid_stop(void)
{
    if (hid.text)
        qx_host->free(hid.text);

    if (hid.changes)
        qx_host->free(hid.changes);

    hid = (typeof(hid)){};
}

/* *items grown to hold need of size bytes each, *cap counting them: false, no memory. */
static bool grow(void **const items, uint32_t *const cap, const uint32_t need, const uint32_t size)
{
    if (need <= *cap)
        return true;

    const uint32_t more = need > *cap * 2 ? need : *cap * 2;
    void *const grown = qx_host->alloc(more * size);

    if (!grown)
        return false;

    if (*items) {
        __builtin_memcpy(grown, *items, (size_t)*cap * size);
        qx_host->free(*items);
    }

    *items = grown;
    *cap = more;
    return true;
}

static void press(Held *const h, const bool down)
{
    h->down = down;
    *(down ? &h->went_down : &h->came_up) = hid.updates;
}

static void type(const uint16_t c)
{
    if (grow((void **)&hid.text, &hid.text_cap, hid.typed + 1, 1))
        hid.text[hid.typed++] = (char)c;
}

static void keep(const QxInput *const e)
{
    if (grow((void **)&hid.changes, &hid.changes_cap, hid.kept + 1, sizeof *hid.changes))
        hid.changes[hid.kept++] = (hid_hidevent){e->kind, e->code, e->pad, e->value, e->at};
}

/* e taken into the state: whether it is kept for poll. */
static bool take(const QxInput *const e)
{
    Pad *const pad = e->pad < PADS ? &hid.pads[e->pad] : nullptr;
    const bool down = e->kind == QX_INPUT_KEY_DOWN || e->kind == QX_INPUT_MOUSE_DOWN ||
                      e->kind == QX_INPUT_PAD_DOWN;

    switch (e->kind) {
    case QX_INPUT_KEY_DOWN:
    case QX_INPUT_KEY_UP:
        if (e->code >= KEYS)
            return false;
        press(&hid.keys[e->code], down);
        return true;
    case QX_INPUT_KEY_REPEAT:
        return e->code < KEYS;
    case QX_INPUT_TEXT:
        type(e->code);
        return false;
    case QX_INPUT_MOUSE_MOVE:
        hid.x = e->x;
        hid.y = e->y;
        return false;
    case QX_INPUT_MOUSE_DOWN:
    case QX_INPUT_MOUSE_UP:
        if (e->code >= BUTTONS)
            return false;
        hid.x = e->x;
        hid.y = e->y;
        press(&hid.buttons[e->code], down);
        return true;
    case QX_INPUT_WHEEL:
        hid.notches += e->value;
        return true;
    case QX_INPUT_PAD_ADDED:
    case QX_INPUT_PAD_REMOVED:
        if (!pad)
            return false;
        *pad = (Pad){.on = e->kind == QX_INPUT_PAD_ADDED};
        return true;
    case QX_INPUT_PAD_DOWN:
    case QX_INPUT_PAD_UP:
        if (!pad || !pad->on || e->code >= PAD_BUTTONS)
            return false;
        press(&pad->held[e->code], down);
        return true;
    case QX_INPUT_AXIS:
        if (!pad || !pad->on || e->code >= AXES)
            return false;
        pad->axes[e->code] = e->value;
        return true;
    default:
        return false;
    }
}

void hid_update(void)
{
    hid.updates++;
    hid.notches = 0;
    hid.typed = hid.kept = hid.read = 0;
    qx_host->input_poll();

    QxInput e;

    while (qx_host->input_next(&e))
        if (take(&e))
            keep(&e);
}

int32_t hid_poll(hid_hidevent *const e)
{
    if (hid.read == hid.kept)
        return 0;

    *e = hid.changes[hid.read++];
    return e->kind;
}

static const Held NONE;

/* n is 0 to most - 1: else the call fails. */
static bool within(const int32_t n, const int32_t most)
{
    if (n >= 0 && n < most)
        return true;

    qx_fail(ILLEGAL_CALL);
    return false;
}

static const Held *key(const int32_t k) { return within(k, KEYS) ? &hid.keys[k] : &NONE; }

static const Held *button(const int32_t b) { return within(b, BUTTONS) ? &hid.buttons[b] : &NONE; }

static const Pad *pad_at(const int32_t p)
{
    return p >= 0 && p < PADS && hid.pads[p].on ? &hid.pads[p] : nullptr;
}

/* Pad p's button b: nothing held with no pad there. */
static const Held *pad_button(const int32_t p, const int32_t b)
{
    const Pad *const pad = pad_at(p);
    return within(b, PAD_BUTTONS) && pad ? &pad->held[b] : &NONE;
}

/* QBasic's true for h held. */
static int32_t is_down(const Held *const h) { return h->down ? -1 : 0; }

/* QBasic's true when at is this update. */
static int32_t now(const uint32_t at) { return at && at == hid.updates ? -1 : 0; }

int32_t hid_key_down(const int32_t k) { return is_down(key(k)); }

int32_t hid_key_pressed(const int32_t k) { return now(key(k)->went_down); }

int32_t hid_key_released(const int32_t k) { return now(key(k)->came_up); }

QxStr hid_typed(void) { return (QxStr){hid.text, hid.typed}; }

int32_t hid_mouse_x(void) { return hid.x; }

int32_t hid_mouse_y(void) { return hid.y; }

float hid_wheel(void) { return hid.notches; }

int32_t hid_mouse_down(const int32_t b) { return is_down(button(b)); }

int32_t hid_mouse_pressed(const int32_t b) { return now(button(b)->went_down); }

int32_t hid_mouse_released(const int32_t b) { return now(button(b)->came_up); }

int32_t hid_pads(void)
{
    int32_t n = PADS;

    while (n > 0 && !hid.pads[n - 1].on)
        n--;

    return n;
}

int32_t hid_pad_down(const int32_t p, const int32_t b) { return is_down(pad_button(p, b)); }

int32_t hid_pad_pressed(const int32_t p, const int32_t b)
{
    return now(pad_button(p, b)->went_down);
}

int32_t hid_pad_released(const int32_t p, const int32_t b)
{
    return now(pad_button(p, b)->came_up);
}

float hid_axis(const int32_t p, const int32_t a)
{
    const Pad *const pad = pad_at(p);
    return within(a, AXES) && pad ? pad->axes[a] : 0;
}
