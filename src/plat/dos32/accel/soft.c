/* Draws into an INDEX texture's texels on the CPU (soft.h). */
#include "plat/dos32/accel/soft.h"
#include <stddef.h>
#include <string.h>

void
soft_filled(const soft_texels_t *const to, const AccelRect r, const uint8_t index)
{
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint16_t *const row = to->texels + (size_t) y * to->w;

        for (int32_t x = r.x; x < r.x + r.w; x++)
            row[x] = index;
    }
}

void
soft_copied(const soft_texels_t *const to, const AccelRect r, const soft_texels_t *const from,
            const int32_t s, const int32_t t, const bool flip_x, const bool flip_y,
            const uint8_t lookup[256], const bool keyed)
{
    const int32_t step = flip_x ? -1 : 1;

    for (int32_t j = 0; j < r.h; j++) {
        uint16_t *const       row = to->texels + (size_t) (r.y + j) * to->w + r.x;
        const uint16_t *const src = from->texels + (size_t) (flip_y ? t - j : t + j) * from->w + s;

        if (!lookup && !keyed && !flip_x) {
            memcpy(row, src, (size_t) r.w * sizeof *row);
            continue;
        }

        for (int32_t i = 0; i < r.w; i++) {
            const uint8_t k = (uint8_t) src[i * step];

            if (k || !keyed)
                row[i] = lookup ? lookup[k] : k;
        }
    }
}
