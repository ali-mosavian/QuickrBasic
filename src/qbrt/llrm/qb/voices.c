/* The program's own voices (voices.h). Each keeps its sound, changed a setting at a time and given to the synthesizer
   whole, as PLAY's are; a new note is a new trigger, so its attack starts again. */
#include <string.h>
#include "sample.h"
#include "voices.h"

enum { FULL = 100, HIGHEST = 15, MIDDLE = 8 };

typedef struct Voice {
    DevVoice sound;
    unsigned long rate; /* 0: the sample's own */
    unsigned char taken;
} Voice;

static Voice *voices; /* by number less DEV_VOICES + 1 */
static unsigned count;

static void illegal(void)
{
    qb_error(BE_ILLFUN);
}

static Voice *voice_of(const int v)
{
    const unsigned i = (unsigned)v - DEV_VOICES - 1;

    if (v <= DEV_VOICES || i >= count || !voices[i].taken)
        illegal();
    return &voices[i];
}

static unsigned id_of(const Voice *const v)
{
    return (unsigned)(v - voices) + DEV_VOICES;
}

/* The sound as it is now, to the synthesizer. */
static void sound(Voice *const v)
{
    dev_voice(id_of(v), &v->sound);
}

int voices_new(void)
{
    unsigned i;
    Voice *v;

    for (i = 0; i < count && voices[i].taken; i++)
        ;
    if (i == count) {
        Voice *const more = dev_take((count * 2 + 4) * sizeof *more);

        if (voices)
            memcpy(more, voices, count * sizeof *more);
        dev_give(voices);
        voices = more;
        count = count * 2 + 4;
    }
    v = &voices[i];
    dev_synth_open();
    dev_voice_open(id_of(v));
    *v = (Voice){{.envelope = 0x00F0, .wave = DEV_SAMPLE, .volume = HIGHEST, .pan = MIDDLE}, 0, 1};
    return (int)(i + DEV_VOICES + 1);
}

void voices_free(const int v)
{
    Voice *const at = voice_of(v);

    at->sound.gate = 0;
    sound(at);
    dev_voice_close(id_of(at));
    at->taken = 0;
}

void voices_play(const int v, const int s)
{
    Voice *const at = voice_of(v);
    const unsigned long rate = sample_rate(s);

    if (!rate)
        illegal();
    at->sound.sample = (unsigned short)s;
    at->sound.hertz = (unsigned)(at->rate ? at->rate : rate);
    at->sound.gate = 1;
    at->sound.trigger++;
    sound(at);
}

void voices_stop(const int v)
{
    Voice *const at = voice_of(v);

    at->sound.gate = 0;
    sound(at);
}

/* hundredths from `least` to 15, as a whole and hundredths over it */
static void split(const long hundredths, const unsigned least, unsigned char *const whole, unsigned char *const part)
{
    if (hundredths < (long)least * FULL || hundredths > HIGHEST * FULL)
        illegal();
    *whole = (unsigned char)(hundredths / FULL);
    *part = (unsigned char)(hundredths % FULL);
}

void voices_set_volume(const int v, const long hundredths)
{
    Voice *const at = voice_of(v);

    split(hundredths, 0, &at->sound.volume, &at->sound.loud);
    sound(at);
}

void voices_set_pan(const int v, const long hundredths)
{
    Voice *const at = voice_of(v);

    split(hundredths, 1, &at->sound.pan, &at->sound.lean);
    sound(at);
}

void voices_set_rate(const int v, const long hertz)
{
    Voice *const at = voice_of(v);

    if (hertz < 0 || hertz > SAMPLE_RATE_MOST)
        illegal();
    at->rate = (unsigned long)hertz;
    at->sound.hertz = (unsigned)(hertz ? at->rate : sample_rate(at->sound.sample));
    sound(at);
}

void voices_set_loop(const int v, const int loop)
{
    Voice *const at = voice_of(v);

    at->sound.loop = loop != 0;
    sound(at);
}

long voices_position(const int v)
{
    return (long)dev_voice_at(id_of(voice_of(v)));
}

void voices_set_position(const int v, const long frame)
{
    Voice *const at = voice_of(v);

    if (frame < 0)
        illegal();
    dev_voice_seek(id_of(at), (unsigned long)frame);
}

int voices_playing(const int v)
{
    return dev_voice_sounding(id_of(voice_of(v)));
}

void voices_give(void)
{
    unsigned i;

    for (i = 0; i < count; i++)
        if (voices[i].taken)
            voices_free((int)(i + DEV_VOICES + 1));
    dev_give(voices);
    voices = 0;
    count = 0;
}
