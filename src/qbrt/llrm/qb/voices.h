/* The program's own voices (voices.c): each a sample played, numbered on from PLAY's (DEV_VOICES + 1 on), taken and
   let go as the program asks. Volume and pan in PLAY's units, V's and S's, in hundredths. */
#ifndef QB_VOICES_H
#define QB_VOICES_H

#include "dev.h"
#include "qb.h"

/* A voice, silent: its number. */
int voices_new(void);
/* It sounds on to its silence, its number the next voice's. */
void voices_free(int v);
/* Sample s from its start, at the rate set; stopped: let go, its release. */
void voices_play(int v, int s);
void voices_stop(int v);
void voices_set_volume(int v, long hundredths);
void voices_set_pan(int v, long hundredths);
/* Frames a second; 0, as a new voice's, the sample's own. */
void voices_set_rate(int v, long hertz);
void voices_set_loop(int v, int loop);
/* The frame it is at, as last heard; on from a frame. */
long voices_position(int v);
void voices_set_position(int v, long frame);
int voices_playing(int v);
/* Every voice let go: the program's end. */
void voices_give(void);

#endif
