/* The 18.2 Hz tick on the host: a SIGALRM timer; the profiler's 10 kHz sampling, the system's own
 * high-resolution timer (a strict GCD timer on macOS, a timerfd on Linux), which interrupts no
 * system call; and the wait for a display's frame. */
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#else
#include <sys/timerfd.h>
#endif
#include <stdatomic.h>
#include <sys/time.h>
#include <time.h>

#include "plat/host/host.h"
#include "plat/pclk.h"

enum { NAP_NS = 250000, SAMPLE_NS = 100000 }; /* the sampling: each 0.1 ms */

static volatile uint8_t *tick_flag;
static uint8_t tick_bit;

static void on_tick(int sig) { *tick_flag |= tick_bit; }

void pclk_init(volatile uint8_t *const flag, const uint8_t bit)
{
    tick_flag = flag;
    tick_bit = bit;
    signal(SIGALRM, on_tick);
    const struct itimerval every = {{0, 54925}, {0, 54925}};

    setitimer(ITIMER_REAL, &every, nullptr);
}

/* The sampling timer's: its flag and bit, and the periods counted. */
static struct {
    volatile uint8_t *_Atomic flag;
    uint8_t bit;
    _Atomic uint32_t periods;
} smp;

/* n periods gone by, the timer late for all but the last: counted, the bit ORed in. */
static void fired(const uint32_t n)
{
    volatile uint8_t *const f = atomic_load(&smp.flag);

    if (!f)
        return;

    atomic_fetch_add(&smp.periods, n);
    __atomic_fetch_or(f, smp.bit, __ATOMIC_RELAXED); /* lost, should the VM clear a bit meanwhile */
}

uint32_t pclk_sampled(void) { return atomic_load(&smp.periods); }

#ifdef __APPLE__
/* A strict GCD timer on a queue of its own: its data, the fires since its handler last ran. */
static struct {
    dispatch_queue_t queue;
    dispatch_source_t timer;
} gcd;

static void gcd_fired(void *const ctx)
{
    (void)ctx;
    fired((uint32_t)dispatch_source_get_data(gcd.timer));
}

static void drained(void *const ctx) { (void)ctx; }

static bool timer_start(void)
{
    if (!gcd.queue) {
        const dispatch_queue_attr_t a = dispatch_queue_attr_make_with_qos_class(
            DISPATCH_QUEUE_SERIAL,
            QOS_CLASS_USER_INTERACTIVE,
            0
        );
        gcd.queue = dispatch_queue_create("pclk.sample", a);
    }

    gcd.timer =
        dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, DISPATCH_TIMER_STRICT, gcd.queue);

    if (!gcd.timer)
        return false;

    dispatch_source_set_event_handler_f(gcd.timer, gcd_fired);
    dispatch_source_set_timer(gcd.timer, dispatch_time(DISPATCH_TIME_NOW, SAMPLE_NS), SAMPLE_NS, 0);
    dispatch_resume(gcd.timer);
    return true;
}

static void timer_stop(void)
{
    if (!gcd.timer)
        return;

    dispatch_source_cancel(gcd.timer);
    dispatch_sync_f(gcd.queue, nullptr, drained); /* its last handler done */
    dispatch_release(gcd.timer);
    gcd.timer = nullptr;
}
#else
/* A timerfd on CLOCK_MONOTONIC, read by a thread: a read gives the expirations since the last. */
static struct {
    pthread_t thread;
    int fd;
    bool running;
} tfd;

static void *tfd_reading(void *const arg)
{
    (void)arg;
    uint64_t n;

    while (atomic_load(&smp.flag) && read(tfd.fd, &n, sizeof n) == sizeof n)
        fired((uint32_t)n);

    return nullptr;
}

static bool timer_start(void)
{
    tfd.fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    const struct itimerspec every = {{0, SAMPLE_NS}, {0, SAMPLE_NS}};

    if (tfd.fd < 0 || timerfd_settime(tfd.fd, 0, &every, nullptr) ||
        pthread_create(&tfd.thread, nullptr, tfd_reading, nullptr)) {
        if (tfd.fd >= 0)
            close(tfd.fd);

        return false;
    }

    tfd.running = true;
    return true;
}

static void timer_stop(void) /* smp.flag null: its thread ends at the next expiration */
{
    if (!tfd.running)
        return;

    pthread_join(tfd.thread, nullptr);
    close(tfd.fd);
    tfd.running = false;
}
#endif

uint32_t pclk_sample(volatile uint8_t *const flag, const uint8_t bit)
{
    atomic_store(&smp.flag, nullptr);
    timer_stop();

    if (!flag)
        return 0;

    smp.bit = bit;
    atomic_store(&smp.flag, flag);

    if (timer_start())
        return SAMPLE_NS;

    atomic_store(&smp.flag, nullptr);
    return 0;
}

void pclk_done(void)
{
    const struct itimerval off = {};

    setitimer(ITIMER_REAL, &off, nullptr);
    pclk_sample(nullptr, 0);
}

/* Polled: the window's thread only counts. */
void host_frame_wait(const uint32_t seen, const uint32_t us)
{
    const uint64_t until = pclk_us() + us;

    while (seen && atomic_load(&host_display()->frames) == seen && pclk_us() < until)
        nanosleep(&(const struct timespec){.tv_nsec = NAP_NS}, nullptr);
}
