/* Samples (sample.h). Each one's frames are read into the runtime's memory and told to the platform (dev_sample),
   which reads them there or takes a copy of its own, and then they are given back at once. The table is blocks, and
   a list of them, that never move: a song's note reads a sample's rate in the tick. */
#include "sample.h"

enum { BLOCK = 64, BLOCKS = 1024 }; /* DevVoice's `sample` is 16 bits */

typedef struct Sample {
    DevSample m; /* none: count 0 */
    unsigned long rate;
    void *frames; /* the runtime's, while the platform reads them there */
} Sample;

static Sample **blocks; /* BLOCKS of them, taken at the first sample: sample n is block (n - 1) / BLOCK's */

static Sample *sample_of(const int n)
{
    const unsigned i = (unsigned)n - 1;
    Sample *const b = blocks && n >= 1 && i / BLOCK < BLOCKS ? blocks[i / BLOCK] : 0;

    return b && b[i % BLOCK].m.count ? &b[i % BLOCK] : 0;
}

/* The number of a sample to come, free or in a new block; 0: none. */
static int slot(void)
{
    unsigned i, k;

    if (!blocks && !(blocks = dev_try(BLOCKS * sizeof *blocks)))
        return 0;
    for (i = 0; i < BLOCKS && blocks[i]; i++)
        for (k = 0; k < BLOCK; k++)
            if (!blocks[i][k].m.count && i * BLOCK + k + 1 < 0x10000)
                return (int)(i * BLOCK + k + 1);
    if (i == BLOCKS || !(blocks[i] = dev_try(BLOCK * sizeof *blocks[i])))
        return 0;
    return (int)(i * BLOCK + 1);
}

int sample_load(const unsigned long bytes, const unsigned long rate, const unsigned bits, const unsigned channels,
                int (*const read)(void *file, void *at, unsigned long bytes), void *const file)
{
    const unsigned frame = bits / 8u * channels;
    const unsigned long whole = bytes / frame * frame;
    const int n = whole ? slot() : 0;
    void *const frames = n ? dev_try(whole) : 0;
    Sample *at;

    if (!frames)
        return SAMPLE_NO_MEMORY;
    if (!read(file, frames, whole)) {
        dev_give(frames);
        return SAMPLE_SHORT;
    }
    at = &blocks[(n - 1) / BLOCK][(n - 1) % BLOCK];
    *at = (Sample){{frames, whole / frame, (unsigned char)bits, (unsigned char)channels}, rate, frames};
    dev_synth_open();
    if (!dev_sample((unsigned)n, &at->m)) {
        dev_give(frames);
        at->frames = 0;
    }
    return n;
}

void sample_free(const int n)
{
    Sample *const s = sample_of(n);

    if (!s)
        return;
    dev_sample((unsigned)n, 0);
    dev_give(s->frames);
    *s = (Sample){0};
}

unsigned long sample_frames(const int n)
{
    const Sample *const s = sample_of(n);

    return s ? s->m.count : 0;
}

unsigned long sample_rate(const int n)
{
    const Sample *const s = sample_of(n);

    return s ? s->rate : 0;
}

void sample_give(void)
{
    unsigned i;

    if (!blocks)
        return;
    for (i = 0; i < BLOCKS * BLOCK; i++)
        sample_free((int)i + 1);
    for (i = 0; i < BLOCKS; i++)
        dev_give(blocks[i]);
    dev_give(blocks);
    blocks = 0;
}
