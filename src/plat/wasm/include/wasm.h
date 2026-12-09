/* What the JS host gives the module (web/wasm.mjs): its imports, by their names there. */
#ifndef PLAT_WASM_H
#define PLAT_WASM_H
#include <stddef.h>
#include <stdint.h>

#define IMPORT(name) [[clang::import_module("qb"), clang::import_name(#name)]]

/* The files: each returns its result, or an errno negated. */
IMPORT(fs_open) int js_fs_open(const char *path, int flags);
IMPORT(fs_read) int js_fs_read(int fd, void *p, size_t n);
IMPORT(fs_write) int js_fs_write(int fd, const void *p, size_t n);
IMPORT(fs_seek) double js_fs_seek(int fd, double off, int whence);
IMPORT(fs_close) int js_fs_close(int fd);
IMPORT(fs_truncate) int js_fs_truncate(int fd, double size);
/* *out: mode, size, then the time it was changed in ms since 1970 (f64). */
IMPORT(fs_stat) int js_fs_stat(const char *path, int fd, void *out);
IMPORT(fs_isatty) int js_fs_isatty(int fd);
IMPORT(fs_mkdir) int js_fs_mkdir(const char *path);
IMPORT(fs_rmdir) int js_fs_rmdir(const char *path);
IMPORT(fs_unlink) int js_fs_unlink(const char *path);
IMPORT(fs_rename) int js_fs_rename(const char *from, const char *to);
IMPORT(fs_chmod) int js_fs_chmod(const char *path, int mode);
IMPORT(fs_chdir) int js_fs_chdir(const char *path);
IMPORT(fs_getcwd) int js_fs_getcwd(char *buf, size_t cap);
/* The directory's entry at index, its name's length in buf; -1 past the last. */
IMPORT(fs_readdir) int js_fs_readdir(const char *path, uint32_t index, char *buf, size_t cap);

/* The time in ms since 1970, and the local time's offset from it then, in minutes. */
IMPORT(now) double js_now(void);
/* A steady clock in ms, finer than one, the same on every thread. */
IMPORT(clock) double js_clock(void);
IMPORT(tz) double js_tz(double ms);
/* The process: its arguments (space separated, cap bytes), its exit. */
IMPORT(args) int js_args(char *buf, size_t cap);
[[noreturn]]
IMPORT(exit) void js_exit(int code);
/* A tone of hz, 0 none. */
IMPORT(tone) void js_tone(uint32_t hz);
/* A synthesizer's voice set: v its DevVoice (qbrt's dev/voice.h), read before the call returns. */
IMPORT(voice) void js_voice(uint32_t voice, const void *v, uint32_t count);
/* The synthesizer told (web/synth.mjs): where to write a voice's frame and whether it sounds after each render, two
   uint32_ts; a voice let go; a voice on from a frame. Sample `id` of `bytes` to come, gathered by the page (0: no
   room), its next `bytes` copied from frames, sent once all have come; sample `id` gone. */
IMPORT(synth_heard) void js_synth_heard(uint32_t voice, void *at);
IMPORT(synth_close) void js_synth_close(uint32_t voice);
IMPORT(synth_seek) void js_synth_seek(uint32_t voice, uint32_t frame);
IMPORT(synth_sample_new) uint32_t js_synth_sample_new(uint32_t id, uint32_t bytes, uint32_t bits, uint32_t channels);
IMPORT(synth_sample_put) void js_synth_sample_put(uint32_t id, const void *frames, uint32_t bytes);
IMPORT(synth_sample_free) void js_synth_sample_free(uint32_t id);
/* A native extension's side module, bytes at slice, instantiated here: qx_init_<name>'s table
   index, 0 none (plat/wasm/pext.c). */
IMPORT(ext_load) uint32_t js_ext_load(const void *slice, uint32_t bytes, const char *name, size_t len);
/* The page's GPU, plat/pgfx.h's PgfxPlayer (web/gpu.mjs): a screen w by h opened, 0 none; closed;
   a list played; pixels read; hidden or shown again. */
IMPORT(gpu_open) int js_gpu_open(uint32_t w, uint32_t h);
IMPORT(gpu_close) void js_gpu_close(void);
IMPORT(gpu_hide) void js_gpu_hide(bool hidden);
IMPORT(gpu_play) bool js_gpu_play(const uint32_t *list, uint32_t words);
IMPORT(gpu_read)
void js_gpu_read(uint32_t texture, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t *out);
/* gfx's screen full screen, on the page's next click or key (the Fullscreen API's rule), or not. */
IMPORT(fullscreen) void js_fullscreen(int on);
/* An extension's render (its table index) played on the device's thread, its stereo frames written
   at out, on its own stack (its top), under the lock word at lock: the rate, 0 no device. */
IMPORT(audio_open) uint32_t js_audio_open(uint32_t render, void *out, void *stack, volatile int32_t *lock);

/* What the page's thread writes while the module runs, in its shared memory (irq()'s address): the
   tick's and STOP's flags and bits, ORed in as the interrupts would; the keys typed, a ring it
   fills at tail and the module takes from head, Atomics.notify on tail; the mouse. */
enum { WASM_NKEY = 64 };
typedef struct {
    volatile uint8_t *tick;
    volatile uint8_t *stop;
    uint8_t tick_bit, stop_bit;
    uint8_t shift;    /* the shift flags, pkey's PKEY_* */
    uint8_t keyboard; /* the ring is the keyboard (the page), else standard input is */
    uint32_t head, tail;
    uint16_t keys[WASM_NKEY];
    uint8_t mouse_row, mouse_col, mouse_buttons; /* the page's, as INT 33h AX=3 */
    uint8_t mouse_on;                            /* pmou_init found it: the page has a pointer */
    int32_t mouse_shown;                         /* pmou_show's count less pmou_hide's */
    uint16_t mouse_x, mouse_y;                   /* the pixel under it, as pmou_state's */
    uint32_t press_count[2];                     /* the left's and the right's, the page adds */
    uint32_t press_xy[2];                        /* the last press's x, y << 16 */
    uint16_t press_cell[2];                      /* its row, col << 8 */
} WasmIrq;
extern WasmIrq wasm_irq;

#endif
