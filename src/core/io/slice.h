/* A sample's frames in a file (snd's sample_load, sample_raw): where they lie and what they are. A decoder a file:
   wav.c, raw.c. */
#ifndef IO_SLICE_H
#define IO_SLICE_H
#include "plat/pfil.h"

typedef struct SampleSlice {
    uint32_t offset, bytes, rate; /* bytes from offset; frames a second */
    uint8_t bits, channels;       /* 8 (unsigned) or 16 (signed); 1 or 2, a frame's samples in turn */
} SampleSlice;

/* s from file h's WAV header, its data's: 0, or QB's error: Bad file mode, not 8- or 16-bit PCM of 1 or 2 channels;
   Input past end of file, its data cut short. */
uint16_t wav_slice(PfilHandle h, SampleSlice *s);
/* s as given, checked: 0, or Illegal function call, a format there is none of; Input past end of file, past h's
   end. */
uint16_t raw_slice(PfilHandle h, const SampleSlice *s);

#endif
