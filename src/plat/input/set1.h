/* A keyboard's bytes, scan code set 1 as port 60h gives them, as input's key events (plat/pinp.h).
 *
 * # How it works
 * E0 marks the next code a grey key's; E1 starts Pause's six bytes, its down and up. A key's code
 * again while it is held is a repeat. E0 2A and its kin, the shifts a grey key fakes, are dropped.
 */
#ifndef PLAT_INPUT_SET1_H
#define PLAT_INPUT_SET1_H
#include "plat/pinp.h"

typedef struct {
    uint8_t prefix;   /* E0, E1, or 0 */
    uint8_t pause;    /* Pause's bytes seen after its E1 */
    uint32_t held[8]; /* by code, a grey key's from 80h */
} Set1;

/* Byte b fed to s: its key event's kind and usage, or false: no event yet. */
bool set1_feed(Set1 *s, uint8_t b, QxInputKind *kind, uint16_t *usage);
#endif
