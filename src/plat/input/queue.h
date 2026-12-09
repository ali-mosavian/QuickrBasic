/* Input's events waiting for the run, oldest first, on the platform's heap (util/grow.h). */
#ifndef PLAT_INPUT_QUEUE_H
#define PLAT_INPUT_QUEUE_H
#include "plat/pinp.h"

typedef struct {
    PinpEvent *items; /* from head to n waiting */
    uint32_t head, n, cap;
} PinpQueue;

/* e at q's tail; with no memory, dropped. */
void pinp_queue_put(PinpQueue *q, const PinpEvent *e);
/* q's oldest into e: false, none. */
bool pinp_queue_take(PinpQueue *q, PinpEvent *e);
/* None waiting, q's memory freed. */
void pinp_queue_empty(PinpQueue *q);
#endif
