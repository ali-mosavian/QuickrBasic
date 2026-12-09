/* Input's waiting events (queue.h). */
#include "plat/input/queue.h"
#include "util/grow.h"

void pinp_queue_put(PinpQueue *const q, const PinpEvent *const e)
{
    if (q->head && q->n == q->cap) {
        memmove(q->items, q->items + q->head, (q->n - q->head) * sizeof *q->items);
        q->n -= q->head;
        q->head = 0;
    }

    if (GROW(q->items, q->cap, q->n + 1))
        q->items[q->n++] = *e;
}

bool pinp_queue_take(PinpQueue *const q, PinpEvent *const e)
{
    if (q->head == q->n)
        return false;

    *e = q->items[q->head++];
    return true;
}

void pinp_queue_empty(PinpQueue *const q)
{
    pmem_free(q->items);
    *q = (PinpQueue){};
}
