/* DOS memory's words as the runtime reads them.
 *
 * # How it works
 * qbrt is the compiled programs' runtime too: it reads and writes an array's integers in the
 * host's order. DOS memory holds them little-endian. On a big-endian host the runtime gets a copy
 * with the integers turned, and what it wrote is turned back.
 */
#include "vm/rtwords.h"
#include "io/repl.h"
#include "plat/pmem.h"
#include <string.h>

static void turn(uint8_t *const p, const RtWords w)
{
    for (uint32_t r = 0; r < w.count; r++)
        for (uint32_t k = 0; k < w.n; k++) {
            uint8_t *const q = p + r * w.stride + k * w.size;
            for (uint32_t i = 0; i < w.size / 2; i++) {
                const uint8_t b = q[i];
                q[i] = q[w.size - 1 - i];
                q[w.size - 1 - i] = b;
            }
        }
}

void *rtw_in(Session *const S, const Addr a, const uint32_t bytes, const RtWords w)
{
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    (void)S, (void)bytes, (void)w;
    return at(a);
#else
    /* kept, not freed: the runtime may raise an error and not return */
    static uint8_t *copy;
    static size_t room;

    if (bytes > room) {
        uint8_t *const grown = pmem_priv_resize(copy, bytes);
        if (!grown)
            repl_error(S, E_OM);
        copy = grown;
        room = bytes;
    }
    memcpy(copy, at(a), bytes);
    turn(copy, w);
    return copy;
#endif
}

void rtw_out(const Addr a, const RtWords w)
{
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
    turn(at(a), w);
#else
    (void)a, (void)w;
#endif
}
