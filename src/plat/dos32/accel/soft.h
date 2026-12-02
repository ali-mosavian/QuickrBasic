/* Draws into an INDEX texture's texels on the CPU: a rectangle filled, and a rectangle of another's
 * texels copied one to one, mirrored or not, through a lookup and keyed or not. A card that cannot
 * read what it drew as texels has them read back over the bus, which costs more than these.
 */
#ifndef PLAT_DOS32_ACCEL_SOFT_H
#define PLAT_DOS32_ACCEL_SOFT_H
#include "plat/dos32/accel/driver.h"

/* An INDEX texture's texels: w by h, an index in each's low byte. */
typedef struct soft_texels_t {
    uint16_t *texels;
    uint16_t  w, h;
} soft_texels_t;

/* r of to, inside it, made index. */
void
soft_filled(const soft_texels_t *to, AccelRect r, uint8_t index);

/* r of to, inside it, from's texels at s, t on: one a pixel, leftward when flip_x, upward when
   flip_y, every one inside from; each through lookup (null, as it is), keyed: a texel 0 left out. */
void
soft_copied(const soft_texels_t *to, AccelRect r, const soft_texels_t *from, int32_t s, int32_t t,
            bool flip_x, bool flip_y, const uint8_t lookup[256], bool keyed);
#endif
