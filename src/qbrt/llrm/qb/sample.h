/* Samples (sample.c): sounds read from files, by number from 1, for the program's voices (voices.c) and PLAY's W5. */
#ifndef QB_SAMPLE_H
#define QB_SAMPLE_H

#include "dev.h"
#include "qb.h"

/* What sample_load gives besides a sample's number; the most frames a second. */
enum { SAMPLE_NO_MEMORY = -1, SAMPLE_SHORT = -2, SAMPLE_RATE_MOST = 1000000 };

/* A sample of `bytes` of frames, read by read(file, at, bytes) (false: fewer): 8-bit unsigned or 16-bit signed, a
   frame its channels' in turn, `rate` frames a second. Its number, or SAMPLE_*. */
int sample_load(unsigned long bytes, unsigned long rate, unsigned bits, unsigned channels,
                int (*read)(void *file, void *at, unsigned long bytes), void *file);
/* The sample gone, the voices playing it cut; none: nothing. */
void sample_free(int n);
/* Its frames, and its frames a second; 0 none. From the tick too. */
unsigned long sample_frames(int n);
unsigned long sample_rate(int n);
/* Every sample gone: the program's end. */
void sample_give(void);

#endif
