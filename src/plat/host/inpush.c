/* The window's side of input's ring (host.h): what the ring has no room for waits, in order, in a
 * list of the window's own till it has. */
#include <stdatomic.h>
#include <stdlib.h>
#include "plat/host/host.h"
#include "plat/pclk.h"

/* The window's events the ring had no room for, oldest first. */
static struct {
    PinpEvent *items;
    uint32_t n, cap;
} over;

/* e into the ring: false, full. */
static bool put(const PinpEvent *const e)
{
    HostInput *const ring = host_input();
    const uint32_t at = atomic_load(&ring->pushed);

    if (at - atomic_load(&ring->read) == HOST_INPUT)
        return false;

    ring->items[at % HOST_INPUT] = *e;
    atomic_store(&ring->pushed, at + 1);
    return true;
}

void host_input_flush(void)
{
    HostInput *const ring = host_input();
    uint32_t i = 0;

    while (atomic_load(&ring->open) && i < over.n && put(&over.items[i]))
        i++;

    over.n = atomic_load(&ring->open) ? over.n - i : 0;
    memmove(over.items, over.items + i, over.n * sizeof *over.items);
}

void host_input_push(const PinpEvent *const e)
{
    HostInput *const ring = host_input();
    host_input_flush();

    if (!atomic_load(&ring->open))
        return;

    PinpEvent now = *e;
    now.at = (double)pclk_us() / 1e6;

    if (!over.n && put(&now))
        return;

    if (over.n == over.cap) {
        const uint32_t cap = over.cap ? over.cap * 2 : HOST_INPUT;
        PinpEvent *const more = realloc(over.items, cap * sizeof *more);

        if (!more)
            return;

        over.items = more;
        over.cap = cap;
    }

    over.items[over.n++] = now;
}
