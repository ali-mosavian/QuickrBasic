/* Input on the host and on a page (plat/pinp.h).
 *
 * # How it works
 * A window's thread (inpush.c) or the page writes HostInput (host.h). pinp_poll moves its events,
 * then a test's steps due at this poll, into the run's queue, which grows on the platform's heap;
 * the run's own keys (host_input_scan) join it as they come. pinp_next takes from its head.
 */
#include <stdatomic.h>
#include "plat/host/host.h"
#include "plat/input/queue.h"
#include "plat/input/set1.h"
#include "plat/pclk.h"

static HostInput ring;

static struct {
    PinpQueue waiting;
    bool open;
    uint32_t polls; /* since pinp_open */
    const HostInputStep *steps;
    uint32_t nsteps;
    Set1 keyboard;
} in;

HostInput *host_input(void) { return &ring; }

void host_input_script(const HostInputStep *const steps, const uint32_t n)
{
    in.steps = steps;
    in.nsteps = n;
}

static void open_input(void)
{
    pinp_queue_empty(&in.waiting);
    atomic_store(&ring.read, atomic_load(&ring.pushed));
    atomic_store(&ring.open, true);
    in.open = true;
    in.polls = 0;
    in.keyboard = (Set1){};
}

void pinp_close(void)
{
    atomic_store(&ring.open, false);
    in.open = false;
    pinp_queue_empty(&in.waiting);
}

void pinp_poll(void)
{
    if (!in.open)
        open_input();

    const uint32_t end = atomic_load(&ring.pushed);

    for (uint32_t at = atomic_load(&ring.read); at != end; at++)
        pinp_queue_put(&in.waiting, &ring.items[at % HOST_INPUT]);

    atomic_store(&ring.read, end);
    in.polls++;

    for (uint32_t i = 0; i < in.nsteps; i++)
        if (in.steps[i].poll == in.polls)
            pinp_queue_put(&in.waiting, &in.steps[i].e);
}

bool pinp_next(QxInput *const e) { return pinp_queue_take(&in.waiting, e); }

void host_input_scan(const uint8_t b)
{
    QxInput e = {.at = (double)pclk_us() / 1e6};

    QxInputKind kind;

    if (in.open && set1_feed(&in.keyboard, b, &kind, &e.code)) {
        e.kind = kind;
        pinp_queue_put(&in.waiting, &e);
    }
}
