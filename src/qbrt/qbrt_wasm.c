/* The runtime's device on wasm: the headless one, as on the host (qbrt_host.c), its framebuffer
   the page's to show. The music's tick is the page's thread's, as the host's tick thread. */
#include <string.h>
#include <time.h>
#include "plat/pfil.h"
#include "plat/psys.h"
#include "qbrt/qbrt.h"
#include "dev.h"
#include "headless.h"
#include "wasm.h"

enum { HUNDREDTHS_A_TICK = 6, WAIT_NANOSECONDS = 1000000 };

static bool realtime = true;
static bool polled; /* PLAY(n) looked at since the last wait */

void qbrt_clock_set(const PclkTime *const t)
{
    headless_clock_set(((t->hour * 60L + t->min) * 60 + t->sec) * 100 + t->hund, 0);
    headless_set_real_time(1);
}

/* No logs: the page plays the sounds, and no test reads them here. */
void *headless_log_resize(void *const log, const size_t bytes) { return nullptr; }

void headless_log_free(void *const log) {}

void qbrt_device(void)
{
    headless_reset();
    PclkTime now;
    pclk_time(&now);
    qbrt_clock_set(&now);
    headless_set_stdout_is_screen(wasm_irq.keyboard); /* the page's: the screen; node's: a stream */
    headless_set_tick_thread(0);
    polled = false;
}

void qbrt_realtime(const bool yes)
{
    realtime = yes;
    polled = false;
}

void qbrt_tick_poll(void)
{
    if (!realtime && polled)
        headless_run(1);

    polled = true;
}

/* A wait for the music: a millisecond, the tick the page's thread's (host_tick_fire, wasm.mjs); not in
   real time, each wait a tick. */
void qbrt_tick_wait(void)
{
    static int32_t never;
    polled = false;

    if (realtime)
        __builtin_wasm_memory_atomic_wait32(&never, 0, WAIT_NANOSECONDS);
    else
        headless_run(HUNDREDTHS_A_TICK);
}

/* The OS calls the runtime makes (llrm_os.h): its console's output, its exit. */
int32_t llrm_os_write_file(const int handle, const unsigned char *const data, const size_t count)
{
    uint32_t put;
    return pfil_write((PfilHandle)handle, data, (uint32_t)count, &put) ? -1 : (int32_t)put;
}

void llrm_os_exit(const unsigned char code) { psys_exit(code); }

/* The speaker and the voices: each to the page as well (--wrap). */
void __real_dev_tone(unsigned hertz);
void __real_dev_voice(unsigned voice, const DevVoice *v);

void __wrap_dev_voice(const unsigned voice, const DevVoice *const v)
{
    js_voice(voice, v, 1u + v->layers);
    __real_dev_voice(voice, v);
}

/* A voice's frame and whether it sounds, the worklet's to write after each render: by voice, kept for good, as the
   worklet may write one after it is let go. */
typedef struct {
    uint32_t frame, sounding;
} Heard;
static Heard **heard;
static unsigned heard_count;

void __real_dev_voice_open(unsigned voice);
void __real_dev_voice_close(unsigned voice);

void __wrap_dev_voice_open(const unsigned voice)
{
    if (voice >= heard_count) {
        Heard **const more = dev_take((voice + 1) * 2 * sizeof *more);

        if (heard)
            memcpy(more, heard, heard_count * sizeof *more);
        dev_give(heard);
        heard = more;
        heard_count = (voice + 1) * 2;
    }
    if (!heard[voice]) {
        heard[voice] = dev_take(sizeof **heard);
        js_synth_heard(voice, heard[voice]);
    }
    __real_dev_voice_open(voice);
}

void __wrap_dev_voice_close(const unsigned voice)
{
    js_synth_close(voice);
    __real_dev_voice_close(voice);
}

void __wrap_dev_voice_seek(const unsigned voice, const unsigned long frame)
{
    js_synth_seek(voice, (uint32_t)frame);
}

unsigned long __wrap_dev_voice_at(const unsigned voice)
{
    return voice < heard_count && heard[voice] ? __atomic_load_n(&heard[voice]->frame, __ATOMIC_RELAXED) : 0;
}

int __wrap_dev_voice_sounding(const unsigned voice)
{
    return voice < heard_count && heard[voice] && __atomic_load_n(&heard[voice]->sounding, __ATOMIC_RELAXED);
}

/* The page gathers the frames out of the program's memory and sends them, once all have come, to the worklet, which
   keeps them in its own, the synthesizer's. */
int __wrap_dev_sample_new(const unsigned id, const DevSample *const m)
{
    return (int)js_synth_sample_new(id, (uint32_t)(m->count * m->channels * (m->bits / 8u)), m->bits, m->channels);
}

int __wrap_dev_sample_put(const unsigned id, const void *const frames, const unsigned long bytes)
{
    js_synth_sample_put(id, frames, (uint32_t)bytes);
    return 1;
}

void __wrap_dev_sample_free(const unsigned id) { js_synth_sample_free(id); }

void __wrap_dev_tone(const unsigned hertz)
{
    js_tone(hertz);
    __real_dev_tone(hertz);
}
