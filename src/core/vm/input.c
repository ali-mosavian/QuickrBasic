/* Input's services. How it works: input.h.
 *
 * # asm structure
 * | asm | here | |
 * |---|---|---|
 * | (none) | vinp_* | NEW |
 */
#include "session.h"

void vinp_clear(Vinp *const in)
{
    if (in->open)
        pinp_close();

    *in = (Vinp){};
}

/* INPOLL ( -- ). */
void vinp_poll(Session *const S)
{
    if (!S->vinp.open)
        pinp_open();

    S->vinp.open = true;
    pinp_poll();
}

/* INTAKE ( -- kind ). */
void vinp_take(Session *const S)
{
    Vinp *const in = &S->vinp;

    exec_pushi(&S->vm, pinp_next(&in->e) ? in->e.kind : PINP_NONE);
}

void vinp_code(Session *const S) { exec_pushi(&S->vm, S->vinp.e.code); }
void vinp_pad(Session *const S) { exec_pushi(&S->vm, S->vinp.e.pad); }
void vinp_x(Session *const S) { exec_pushi(&S->vm, S->vinp.e.x); }
void vinp_y(Session *const S) { exec_pushi(&S->vm, S->vinp.e.y); }
void vinp_value(Session *const S) { exec_pushd(&S->vm, S->vinp.e.value); }
void vinp_at(Session *const S) { exec_pushd(&S->vm, S->vinp.e.at); }
