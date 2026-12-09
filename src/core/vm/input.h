/* Input's services (syscalls.def): the platform's events (plat/pinp.h), one at a time, for
 * stdlib/input.bas.
 *
 * # How it works
 * INPOLL makes ready the events up to now, keeping them from its first call; INTAKE takes the
 * next into the slot and gives its kind, 0 none; the rest read the slot. CLR stops the keeping.
 */
#ifndef CORE_VM_INPUT_H
#define CORE_VM_INPUT_H
#include "plat/pinp.h"

typedef struct {
    PinpEvent e;
    bool open;
} Vinp;

/* CLR: no events kept, none waiting. */
void vinp_clear(Vinp *in);
#endif
