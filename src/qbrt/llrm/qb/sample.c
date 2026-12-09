/* Samples (sample.h). Each one's frames are the platform's, in its own memory (dev_sample_new): a track is larger than
   the program's heap. They are read a part at a time into the runtime's memory and copied there. The table is blocks,
   and a list of them, that never move: a song's note reads a sample's rate in the tick. */
#include "sample.h"

enum { BLOCK = 64, BLOCKS = 1024, PART = 0x8000 }; /* DevVoice's `sample` is 16 bits */

typedef struct Sample {
    DevSample m; /* its frames the platform's; none: count 0 */
    unsigned long rate;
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
    const DevSample m = {0, whole / frame, (unsigned char)bits, (unsigned char)channels};
    void *const part = n ? dev_try(PART) : 0;
    unsigned long done, size;
    int got = n;

    if (!part)
        return SAMPLE_NO_MEMORY;
    dev_synth_open();
    if (!dev_sample_new((unsigned)n, &m)) {
        dev_give(part);
        return SAMPLE_NO_MEMORY;
    }
    for (done = 0; got == n && done < whole; done += size) {
        size = whole - done < PART ? whole - done : PART;
        if (!read(file, part, size))
            got = SAMPLE_SHORT;
        else if (!dev_sample_put((unsigned)n, part, size))
            got = SAMPLE_NO_MEMORY;
    }
    dev_give(part);
    if (got != n)
        dev_sample_free((unsigned)n);
    else
        blocks[(n - 1) / BLOCK][(n - 1) % BLOCK] = (Sample){m, rate};
    return got;
}

void sample_free(const int n)
{
    Sample *const s = sample_of(n);

    if (!s)
        return;
    dev_sample_free((unsigned)n);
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
