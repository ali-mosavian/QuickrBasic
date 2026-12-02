/* What the GPU drew, read back (backend/gpu/gpu.h's gpu_sync), and a root's texture found. */
#include "backend/gpu/gpu.h"
#include "gfx_qx.h"
#include "core/mem.h"

enum { RGBA = 4, HALF = 0x80 };

GpuTexture *gpu_made(Gpu *const g, const uint32_t h)
{
    const uint32_t slot = hdl_slot(h);
    GpuTexture *const e = slot < g->ntextures ? &g->textures[slot] : nullptr;

    return e && e->handle == h ? e : nullptr;
}

/* Rows top to bottom of the root h, whose pixels are px, read back: false, no memory. */
static bool rows_read(
    Gpu *const g,
    const Pixels px,
    const uint32_t h,
    const int32_t top,
    const int32_t bottom
)
{
    uint8_t *const rgba = mem_alloc((uint32_t)(px.w * (bottom - top)) * RGBA);

    if (!rgba)
        return false;

    qx_host->gpu_read(h, 0, top, px.w, bottom - top, rgba);
    g->count.waits++;
    const uint32_t bytes = px_bytes(px.format);

    /* an 8-bit root's index is in alpha: the shader's, or each byte a fixed host's */
    for (int32_t y = top; px.format == PX_8 && y < bottom; y++)
        for (int32_t x = 0; x < px.w; x++)
            px.p[y * px.pitch + (uint32_t)x] = rgba[((y - top) * px.w + x) * RGBA + 3];

    for (int32_t y = top; px.format != PX_8 && y < bottom; y++)
        for (int32_t x = 0; x < px.w; x++) {
            const uint8_t *const c = rgba + ((y - top) * px.w + x) * RGBA;
            const uint32_t rgb = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            const uint32_t v = px.format == PX_8    ? c[3]
                               : px.format == PX_32 ? (uint32_t)c[3] << 24 | rgb
                               : c[3] < HALF        ? 0
                                                    : px_pack(px.format, rgb);
            px_store(px.p + y * px.pitch + (uint32_t)x * bytes, v, bytes);
        }

    mem_free(rgba);
    return true;
}

/* Whether row y of e, its root at version, is the CPU's already: read back since the GPU last drew
   in it, or written by the CPU and not yet sent. */
static bool current(const GpuTexture *const e, const uint32_t version, const int32_t y)
{
    return (y >= e->fresh_top && y < e->fresh_bottom) ||
           (e->version != version && y >= e->top && y < e->bottom);
}

bool gpu_sync(Gpu *const g, const Source *const s, const int32_t top, const int32_t bottom)
{
    const Pixels px = s->root;
    const uint32_t h = s->texture;
    GpuTexture *const e = gpu_made(g, h);
    bool played = false;

    if (!e || !e->drawn)
        return true;

    for (int32_t y = top; y < bottom;) {
        int32_t end = y;

        while (end < bottom && !current(e, s->version, end))
            end++;

        if (end > y && !played) {
            gpu_play(g, false);
            played = true;
        }

        if (end > y && !rows_read(g, px, h, y, end))
            return false;

        y = end > y ? end : y + 1;
    }

    const bool joined =
        e->fresh_top < e->fresh_bottom && top <= e->fresh_bottom && bottom >= e->fresh_top;

    e->fresh_top = joined && e->fresh_top < top ? e->fresh_top : top;
    e->fresh_bottom = joined && e->fresh_bottom > bottom ? e->fresh_bottom : bottom;

    if (e->fresh_top <= 0 && e->fresh_bottom >= px.h) {
        e->drawn = false;
        e->fresh_top = e->fresh_bottom = 0;
    }

    g->epoch += played; /* the next draw into it fetches its target, which ends the rows fresh */
    return true;
}
