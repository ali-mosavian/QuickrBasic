/* Input: the keys by their place, the mouse and the pads, each change a QxInput (qx.h) in order,
 * none dropped.
 *
 * # How it works
 * pinp_poll makes ready the changes up to now; its first call since the start or pinp_close starts
 * keeping them, none waiting, so a program that never asks keeps nothing. pinp_next takes the
 * oldest ready one. pinp_close stops and drops those waiting.
 *
 * On DOS32 the keys are an INT 9 handler's, chained to the BIOS's, the text the BIOS's; the mouse
 * is INT 33h's, polled; there are no pads.
 */
#ifndef PLAT_PINP_H
#define PLAT_PINP_H
#include "base.h"
#include "qx/qx.h"

void pinp_poll(void);
bool pinp_next(QxInput *e);
void pinp_close(void);
#endif
