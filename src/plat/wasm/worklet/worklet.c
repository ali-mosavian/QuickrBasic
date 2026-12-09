/* The synthesizer (plat/synth) for the page's AudioWorklet (web/synth.mjs), built alone to synth.wasm: a voice's
   DevVoices, its layers after it, are written at worklet_init's address, then worklet_voice; worklet_render's frames, left then right, are at its address. */
#include "plat/synth/synth.h"
#include "util/heap.h"

enum { QUANTUM = 128, PAGE = 65536 }; /* an AudioWorklet's frames a call; wasm's page */

static_assert(sizeof(DevVoice) == 48, "wasm.mjs's VOICE_BYTES");

extern unsigned char __heap_base;

static Synth synth;
static DevVoice in[DEV_LAYERS];
static int16_t out[QUANTUM * 2]; /* a frame its left sample then its right */
static Heap heap;

/* The module's own memory, for voices and samples: grown by as much as it has at least, so its regions stay few. */
[[clang::export_name("worklet_take")]] void *take(const size_t bytes)
{
    void *const p = heap_resize(&heap, nullptr, bytes);
    const size_t have = __builtin_wasm_memory_size(0) * PAGE, more = bytes + PAGE > have ? bytes + PAGE : have;

    if (p)
        return p;
    const size_t first = __builtin_wasm_memory_grow(0, (more + PAGE - 1) / PAGE);

    if (first == (size_t)-1 || !heap_add(&heap, (void *)(first * PAGE), more))
        return nullptr;
    return heap_resize(&heap, nullptr, bytes);
}

[[clang::export_name("worklet_give")]] void give(void *const block)
{
    heap_free(&heap, block);
}

[[clang::export_name("worklet_init")]] DevVoice *worklet_init(const uint32_t rate)
{
    const uintptr_t have = __builtin_wasm_memory_size(0) * PAGE;

    heap_init(&heap);
    heap_add(&heap, &__heap_base, have - (uintptr_t)&__heap_base);
    synth_init(&synth, rate, &(SynthHeap){take, give});
    return in;
}

/* A message comes between renders: the program's side, where a voice is opened. */
[[clang::export_name("worklet_voice")]] void worklet_voice(const uint32_t voice)
{
    synth_voice_open(&synth, voice);
    synth_voice(&synth, voice, in);
}

[[clang::export_name("worklet_voice_close")]] void worklet_voice_close(const uint32_t voice)
{
    synth_voice_close(&synth, voice);
}

[[clang::export_name("worklet_voice_seek")]] void worklet_voice_seek(const uint32_t voice, const uint32_t frame)
{
    synth_voice_seek(&synth, voice, frame);
}

[[clang::export_name("worklet_voice_at")]] uint32_t worklet_voice_at(const uint32_t voice)
{
    return synth_voice_at(&synth, voice);
}

[[clang::export_name("worklet_voice_sounding")]] bool worklet_voice_sounding(const uint32_t voice)
{
    return synth_voice_sounding(&synth, voice);
}

/* Sample `id` the frames at `at` (worklet_take's), or none (0); false: no room. */
[[clang::export_name("worklet_sample")]] bool worklet_sample(const uint32_t id, const void *const at,
                                                             const uint32_t bytes, const uint8_t bits,
                                                             const uint8_t channels)
{
    return synth_sample(&synth, id, at ? &(DevSample){at, bytes / (bits / 8u * channels), bits, channels} : nullptr);
}

[[clang::export_name("worklet_render")]] int16_t *worklet_render(const int32_t count)
{
    synth_render_stereo(&synth, out, count < QUANTUM ? count : QUANTUM);
    return out;
}
