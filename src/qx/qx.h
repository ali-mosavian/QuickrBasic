/* The native extension ABI: the one header an extension includes, and the host's side of it
 * (core/vm/native.c). docs/native-extensions-design.md is the design.
 *
 * # How it works
 * The host loads an extension's slice and calls qx_init_<name> with its QxHost table. The
 * extension returns its QxModule: its entries, each a name, the kinds of its arguments and a
 * QxFn. A native DECLARE in the module's interface binds to the entry of its ALIAS (else its own
 * name) when the program links; a call lays its arguments out as QxArgs and calls the entry.
 * tools/qbx.py glue writes the entries from the interface, so an author writes plain C.
 *
 * Kinds, a letter an argument: I a 32-bit INTEGER or LONG, W a SHORT, U a BYTE, F a SINGLE, D a
 * DOUBLE, S a string; R an array, T a record; & before a number passed by reference.
 *
 * Frozen for a major: QxStr, QxArray, QxArg, QxCall, QX_CALL and the kinds. A minor adds to the
 * end of QxHost and QxModule only: each side reads the other's size before a newer field.
 */
#ifndef QX_QX_H
#define QX_QX_H
#include <stdbool.h>
#include <stdint.h>

#if defined(__i386__)
#define QX_CALL __attribute__((cdecl, regparm(0))) /* cdecl alone keeps -mregparm's registers */
#else
#define QX_CALL
#endif
#if defined(_WIN32)
#define QX_EXPORT __declspec(dllexport)
#else
#define QX_EXPORT __attribute__((visibility("default")))
#endif

/* Minor 4 adds the GPU list's depth (qxlist.h); minor 5 a call's error said with why; minor 6
   the list's fixed pipeline (QX_SHADER_FIXED); minor 7 a fixed pipeline's INDEX targets, LOOKUP
   and COLOURS; minor 8 a texture's levels; minor 9 the keyboard's, mouse's and pads' changes. */
enum { QX_ABI = 1, QX_MINOR = 9 };

typedef struct QxCall QxCall;
typedef void QX_CALL QxFn(QxCall *c);

/* A string's bytes, read-only, for the call only: the collector may move them after. */
typedef struct {
    const char *ptr;
    uint32_t len;
} QxStr;

/* An array's elements, for the call only: count of them, each elem bytes, the first's index. */
typedef struct {
    void *data;
    uint32_t count, elem;
    int32_t lbound;
} QxArray;

/* An argument, as its kind says. */
typedef union {
    int32_t i; /* I, W, U by value */
    float f;
    double d;
    QxStr s;
    void *ref; /* T, and &: the variable */
    QxArray *a;
} QxArg;

/* What an extension's render is given: the rate asked, then what the host gives. */
typedef struct {
    uint32_t rate;
    bool stereo;
    void(QX_CALL *render)(int16_t *out, int32_t frames);
} QxAudio;

/* A shading language a GPU's host takes (qxlist.h's PIPELINE): MSL 2.0, ESSL 3.00 (WebGL2's),
   SPIR-V 1.0 (Vulkan's); FIXED (minor 6), none: the host's fixed-function pipeline. */
typedef enum : uint8_t {
    QX_SHADER_MSL = 1,
    QX_SHADER_ESSL,
    QX_SHADER_SPIRV,
    QX_SHADER_FIXED,
} QxShader;

/* A screen's flags the host reads. VSYNC: gfx_show and a list's SHOW wait for the display's
   refresh. DISCARD: after a SHOW the screen's pixels are undefined, so a host need not keep them. */
enum { QX_SCREEN_VSYNC = 1, QX_SCREEN_DISCARD = 16 };

/* A screen asked for (gfx_open), then what the host gives. */
typedef struct {
    uint16_t w, h;         /* the canvas */
    uint8_t depth, flags;  /* 8 bits a pixel; gfx.display's flags, QX_SCREEN_'s among them */
    uint8_t shaders;       /* the languages the extension brings, 1 << QxShader each */
    bool gpu;              /* given: the host plays GPU lists (qxlist.h), else it lends pages */
    QxShader shader;       /* given with gpu: the language its pipelines are in */
    bool y_down;           /* given with gpu: clip space's y runs down a texture's rows, else up */
    uint16_t out_w, out_h; /* given: the pixels the canvas is shown at */
    float hz;              /* given: the refresh, 0 unknown */
} QxScreen;

/* A monitor's full-screen mode: w by h pixels, bits a pixel, its refresh (0 unknown). */
typedef struct {
    uint16_t w, h;
    uint8_t bits;
    float hz;
} QxMode;

/* What the host saw: the canvas shown at w by h pixels; the window moved to monitor; focused or
   not; the GPU's textures lost, to be sent again; the window closed. */
typedef enum : uint8_t {
    QX_EVENT_RESIZED = 1,
    QX_EVENT_MOVED,
    QX_EVENT_FOCUS,
    QX_EVENT_LOST,
    QX_EVENT_QUIT,
} QxEventKind;

typedef struct {
    QxEventKind kind;
    uint8_t monitor;
    bool focused;
    uint16_t w, h;
} QxEvent;

/* A keyboard's, mouse's or pad's change (minor 9). A key is its USB HID usage, its place on a US
   keyboard whatever the layout types with it. A key held repeats as the platform repeats it: a
   REPEAT, never a second DOWN. TEXT is a character typed, as the layout types it. MOUSE_MOVE's x
   and y are the screen's pixel, as are a button's. A wheel's value is notches, up positive. A pad
   is a slot from 0, the lowest free when it is added; its buttons and axes are SDL's gamepad's, an
   axis -1 to 1. */
typedef enum : uint8_t {
    QX_INPUT_KEY_DOWN = 1,
    QX_INPUT_KEY_UP,
    QX_INPUT_KEY_REPEAT,
    QX_INPUT_TEXT,
    QX_INPUT_MOUSE_MOVE,
    QX_INPUT_MOUSE_DOWN,
    QX_INPUT_MOUSE_UP,
    QX_INPUT_WHEEL,
    QX_INPUT_PAD_ADDED,
    QX_INPUT_PAD_REMOVED,
    QX_INPUT_PAD_DOWN,
    QX_INPUT_PAD_UP,
    QX_INPUT_AXIS,
} QxInputKind;
/* A mouse button's code. */
enum : uint8_t { QX_BUTTON_LEFT, QX_BUTTON_RIGHT, QX_BUTTON_MIDDLE, QX_BUTTON_X1, QX_BUTTON_X2 };
/* A change, 24 bytes as a page writes it (web/wasm.mjs): when, in seconds of clock_us's clock; a
   wheel's or an axis's value; the mouse's pixel; a key's usage, a button's, a pad button's or an
   axis's number, a character's code; its QxInputKind; a pad's slot. */
typedef struct {
    double at;
    float value;
    int32_t x, y;
    uint16_t code;
    uint8_t kind, pad;
} QxInput;
typedef struct QxHost {
    uint32_t size, abi, minor;
    /* Memory the extension keeps: zeroed, null when none is left. */
    void *(QX_CALL *alloc)(uint32_t bytes);
    void(QX_CALL *free)(void *p);
    /* A FUNCTION's string result: its bytes copied. */
    void(QX_CALL *result_str)(QxCall *c, const char *p, uint32_t len);
    /* Ctrl+Break pressed during the call: a long entry looks, and returns. */
    bool(QX_CALL *stopped)(QxCall *c);
    /* A stream of samples, render called from elsewhere (docs/native-extensions-design.md):
       false, none on this machine. The rate and channels are then the device's. */
    bool(QX_CALL *audio_open)(QxAudio *a);
    /* render held off while what it reads changes, till audio_unlock with the token: nests. */
    uint32_t(QX_CALL *audio_lock)(void);
    void(QX_CALL *audio_unlock)(uint32_t token);
    /* Minor 1. A screen shown in the runtime's place until gfx_close or the run's end: false,
       none of that depth. */
    bool(QX_CALL *gfx_open)(QxScreen *s);
    void(QX_CALL *gfx_close)(void);
    /* The page to draw the next frame in, pitch bytes a row; the last frame's pixels still in it. */
    void *(QX_CALL *gfx_page)(uint32_t *pitch);
    /* The page is shown: at 8 bits with these 256 colours, &HRRGGBB. */
    void(QX_CALL *gfx_show)(const uint32_t *palette);
    /* Microseconds, only ever forward. */
    uint64_t(QX_CALL *clock_us)(void);
    /* The file at path (len bytes) whole, in alloc's memory, *bytes of it: null, none. */
    void *(QX_CALL *file_read)(const char *path, uint32_t len, uint32_t *bytes);
    /* Minor 2, for a screen gfx_open gave a GPU. The list played (qxlist.h): it returns when the
       host is done with the list's memory. */
    void(QX_CALL *gpu_play)(const uint32_t *list, uint32_t words);
    /* w by h pixels at x, y of a texture, as played so far, into out: bytes R, G, B and A, rows
       top first; an INDEX texture's index in each (minor 7). */
    void(QX_CALL
             *gpu_read)(uint32_t texture, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t *out);
    /* Minor 3. The monitors, numbered from 1. */
    uint32_t(QX_CALL *gfx_monitors)(void);
    /* A monitor's full-screen modes, numbered from 1, the first most into out: their count. */
    uint32_t(QX_CALL *gfx_modes)(uint32_t monitor, QxMode *out, uint32_t most);
    /* The screen full screen on monitor, n 0 in the desktop's mode, else in its nth; monitor 0, in
       a window again: false, it could not. Back in a window when the screen closes. */
    bool(QX_CALL *gfx_mode)(uint32_t monitor, uint32_t n);
    /* The next thing the host saw since gfx_open: false, none. A window closed ends the run, unless
       the extension has asked since gfx_open: then it is QUIT. */
    bool(QX_CALL *gfx_event)(QxEvent *e);
    /* Minor 5. The call's error (QxCall's) and why: text, said after the error's message. */
    void(QX_CALL *error_why)(QxCall *c, uint8_t error, const char *text);
    /* Minor 9. The changes up to now made ready for input_next, kept from the run's first call
       to its end. */
    void(QX_CALL *input_poll)(void);
    /* The oldest ready change: false, none. */
    bool(QX_CALL *input_next)(QxInput *e);
} QxHost;

/* One call: its arguments; a FUNCTION's result; an error raised at the calling line once the
   entry returns (0 none). */
struct QxCall {
    const QxHost *host;
    const QxArg *arg;
    QxArg result;
    uint8_t error;
};

typedef struct {
    const char *name, *kinds;
    QxFn *fn;
} QxEntry;

/* A TYPE the entries read, and its bytes: checked against the interface's at link. */
typedef struct {
    const char *name;
    uint32_t bytes;
} QxType;

typedef struct {
    uint32_t size, abi;
    const QxEntry *entries;
    uint32_t nentries;
    const QxType *types;
    uint32_t ntypes;
    void(QX_CALL *start)(void); /* a run starts */
    void(QX_CALL *stop)(void);  /* it ends: END, an error, CHAIN, its stop dropped (an edit) */
} QxModule;

typedef const QxModule *QX_CALL QxInit(const QxHost *host);
#endif
