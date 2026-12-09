/* The synthesizer (plat/synth) for the page's AudioWorklet (web/synth.mjs), built alone to synth.wasm: a voice's
   DevVoices, its layers after it, are written at worklet_init's address, then worklet_voice; worklet_render's frames, left then right, are at its address. */
#include "plat/synth/synth.h"

enum { QUANTUM = 128, PAGE = 65536, ALIGN = 16 }; /* an AudioWorklet's frames a call; wasm's page */

static_assert(sizeof(DevVoice) == 44, "wasm.mjs's VOICE_BYTES");

extern unsigned char __heap_base;

static Synth synth;
static DevVoice in[DEV_LAYERS];
static int16_t out[QUANTUM * 2]; /* a frame its left sample then its right */
static unsigned char *heap_top = &__heap_base;

/* The module's own memory, grown as voices are opened: never given back, as a voice let go is kept for the next. */
static void *take(const size_t bytes)
{
    const uintptr_t at = ((uintptr_t)heap_top + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1);
    const uintptr_t end = at + bytes, have = __builtin_wasm_memory_size(0) * PAGE;

    if (end > have && __builtin_wasm_memory_grow(0, (end - have + PAGE - 1) / PAGE) == (size_t)-1)
        return nullptr;
    heap_top = (unsigned char *)end;
    return (void *)at;
}

[[clang::export_name("worklet_init")]] DevVoice *worklet_init(const uint32_t rate)
{
    synth_init(&synth, rate, &(SynthHeap){.take = take});
    return in;
}

/* A message comes between renders: the program's side, where a voice is opened. */
[[clang::export_name("worklet_voice")]] void worklet_voice(const uint32_t voice)
{
    synth_voice_open(&synth, voice);
    synth_voice(&synth, voice, in);
}

[[clang::export_name("worklet_render")]] int16_t *worklet_render(const int32_t count)
{
    synth_render_stereo(&synth, out, count < QUANTUM ? count : QUANTUM);
    return out;
}
