/* The host platform's own: what tests drive and inspect. Only plat/host and tests include it. */
#ifndef PLAT_HOST_H
#define PLAT_HOST_H
#include "base.h"
#include "plat/pinp.h"
#include "plat/pscr.h"
#include "qx/qx.h"

/* A key for pkey_read and pkey_wait: scan code << 8 | character. */
void host_key_push(uint16_t key);
/* A byte from the keyboard for port 60h: a key's scan code as it goes down, with 80h as it comes up. */
void host_scan_push(uint8_t scan);
/* The bytes not yet read: one thread pushes, the program's reads. A page writes it as host_scan_push does. */
enum { HOST_SCANS = 32 };
typedef struct {
    uint8_t bytes[HOST_SCANS];
    _Atomic uint32_t pushed, read;
} HostScans;
HostScans *host_scans(void);
/* What a display shows, written by a window's thread or a page: the frames shown, port 3DAh's vertical retrace
   read as begun once for each (while 0 no display shows frames, and the retrace begins and ends at each look);
   its refresh in thousandths of a Hz, 0 unknown; a page's screen, w by h pixels. A page adds a frame as
   host_frame_shown does, and notifies. */
typedef struct {
    _Atomic uint32_t frames, millihz, w, h;
} HostDisplay;
HostDisplay *host_display(void);
void host_frame_shown(void);
/* Back once frames passes seen, or after us: at once while it is 0. */
void host_frame_wait(uint32_t seen, uint32_t us);
/* What a display saw, for gfx's poll (plat/pgfx.h): a window's thread or the page pushes, the
   program's pops; asked, the program has popped since its screen opened. A page writes it as
   host_event_push does. */
enum { HOST_EVENTS = 16 };
typedef struct {
    QxEvent items[HOST_EVENTS];
    _Atomic uint32_t pushed, read;
    _Atomic bool asked;
} HostEvents;
HostEvents *host_events(void);
/* e for the program, dropped while HOST_EVENTS wait; a QUIT only when it asked: false, not pushed. */
bool host_event_push(const QxEvent *e);
/* Input's events (plat/pinp.h) from a window's thread or a page: a ring only it writes and the
   run reads, open while the run keeps events. A writer that finds it full keeps the rest and
   writes them, in order, as room comes; while it is closed it drops them. A page writes it as
   host_input_push does. */
enum { HOST_INPUT = 256 };
typedef struct {
    PinpEvent items[HOST_INPUT];
    _Atomic uint32_t pushed, read;
    _Atomic bool open;
} HostInput;
HostInput *host_input(void);
/* e, stamped now, to the ring: the window's thread's. host_input_flush writes what waits, as the
   window does each frame. */
void host_input_push(const PinpEvent *e);
void host_input_flush(void);
/* A keyboard's byte, scan code set 1, typed by the run itself: port 64h's D2 (ports.c). */
void host_input_scan(uint8_t b);
/* A test's events: steps[i].e made ready at the steps[i].poll'th pinp_poll since pinp_open, from
   1. Kept, not copied; null none. */
typedef struct {
    uint32_t poll;
    PinpEvent e;
} HostInputStep;
void host_input_script(const HostInputStep *steps, uint32_t n);
/* Page's cell at row, col. */
PscrCell host_cell(uint8_t page, uint8_t row, uint8_t col);

/* The screen as a display shows it: the page shown's cells, its cursor and shape, the 16 colours
   (6 bits a channel, as pscr_palette's). */
typedef struct {
    const PscrCell *cells;
    uint8_t page, cols, rows, row, col;
    uint16_t shape;
    uint8_t palette[48];
} HostScreen;
HostScreen host_screen(void);

/* The terminal as the keyboard, if standard input is one (pterm.c); on, a key is waiting, the next
   key (scan code << 8 | character; 0 Ctrl+Break). */
void host_term_open(void);
/* The terminal as it was, for a child process (yes), and back. */
void host_term_pause(bool yes);
bool host_term_on(void);
bool host_term_ready(void);
uint16_t host_term_key(void);
/* The shift flags (PKEY_*): none on a terminal. */
uint8_t host_term_shift(void);
/* A window's keys as well: BIOS keys (uint16_t) written to fd, its shift flags set as they change. */
void host_term_feed(int fd);
/* The keys are a window's: it is the console. */
bool host_term_window(void);
void host_term_set_shift(uint8_t flags);

/* The mouse a window has (pmou.c): its text cell, pixel and buttons as pmou_state's, set as it moves
   (a button going down is a press); on, it has one. shown is pmou_show's count less pmou_hide's. */
void host_mouse_on(void);
void host_mouse_set(uint8_t row, uint8_t col, uint16_t x, uint16_t y, uint8_t buttons);
bool host_mouse_shown(void);
/* SIGINT came since the last call (psys.c). */
bool host_stop_taken(void);
/* A key on a US keyboard by the character it types unshifted ('a', '1', ' '), or one of these. */
enum : uint32_t {
    HK_ENTER = 0x100,
    HK_ESC,
    HK_BACKSPACE,
    HK_TAB,
    HK_INSERT,
    HK_DELETE,
    HK_HOME,
    HK_END,
    HK_PGUP,
    HK_PGDN,
    HK_UP,
    HK_DOWN,
    HK_LEFT,
    HK_RIGHT,
    HK_F1, /* .. HK_F1 + 11, F12 */
};
/* Its BIOS key (scan code << 8 | character) with the shift flags (PKEY_*) held: typed the character
   it types, 0 for a US keyboard's; -1 none. */
int32_t host_bios_key(uint32_t key, uint32_t typed, uint8_t flags);
/* The key that types ch on a US keyboard, *shift whether with Shift. */
uint32_t host_key_of(uint8_t ch, bool *shift);

/* A terminal's input (ttyin.c): a key, the mouse (its cell, its buttons as INT 33h's), the shift
   flags changed (kitty's Alt alone), or nothing a BIOS has. flags: the shift flags after it. */
typedef enum { TTY_NONE, TTY_KEY, TTY_MOUSE, TTY_SHIFT } TtyKind;
typedef struct {
    TtyKind kind;
    uint16_t key;
    uint8_t flags, row, col, buttons;
} TtyEvent;
typedef struct {
    bool kitty;      /* its keys come as kitty's protocol has them */
    uint8_t mods;    /* the shift flags kitty's said are down */
    uint8_t buttons; /* the mouse's down */
} TtyIn;
/* The first event of in's n bytes to *e: the bytes it took; 0, they may be the start of a longer
   one (final: no more are coming, an ESC alone is Esc). */
uint32_t tty_parse(TtyIn *t, const uint8_t *in, uint32_t n, bool final, TtyEvent *e);
#endif
