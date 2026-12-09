/* A GPU's recorder: a frame's draws into the list its host plays (backend/gpu/list.h), the textures and
 * pipelines the list names, and the surfaces' pixels kept in step with them.
 *
 * # How it works
 * The first list makes the canvas and the palette's texture; a pipeline is made when first drawn
 * with (pipelines.h). A root surface's pixels, or a SOURCE_ texture's (surface.h), are sent when first
 * drawn from or into, and again when the CPU wrote them since (the root's version). A root drawn
 * from, half a page or smaller, is packed into an atlas page (atlas.h). Drawn into, a root has a
 * texture of its own, named by its handle; packed, it leaves its page. An 8-bit root is indices: a
 * byte a texel drawn from; drawn into, RGBA, its colour through row 0 and its index in alpha, or
 * on a fixed host indices still. An 8-bit canvas is shown as it is, its colours made again at a
 * flip after row 0 changed; a fixed host's through COLOURS, sent when row 0 changed. The
 * palette's texture holds its rows, then row 0's map (palette.h), sent when a draw needs it; the
 * remap tables' holds a table a row, sent whole when a draw through one finds them changed. A root
 * drawn into is ahead on the GPU (drawn) until gpu_sync reads it back, by the rows asked for: those
 * stay the CPU's till the GPU draws in it again. A draw reads its texture and
 * the palette. A texture keeps the rows the CPU wrote since it was sent (gpu_wrote), so it sends
 * only those. A root drawn into with depth has a depth texture too (gpu_depth), made on that first
 * draw, which every pass into it keeps after. A MIPMAP draw's source has a texture of its own with
 * its root's levels (core/levels.h), never a page: its view's levels, made on the CPU from its
 * texels, go in each level at the view's place halved, made again when what they were made from
 * changed. A host before minor 8 has none.
 *
 * A draw that reads what is behind its pixels (GpuCall.behind) reads a copy of its target, made
 * before it when the target changed under it since the last: drawn in, by a call before this one,
 * over the draw's box, or written by the CPU. A call's own draws never overlap. The copy is made
 * again only where the target was drawn in since, when it is of the same target.
 */
#ifndef GFX_GPU_GPU_H
#define GFX_GPU_GPU_H
#include "core/palette.h"
#include "gfx_qx.h"
#include "backend/gpu/list.h"
#include "core/surface.h"

/* The palette's texture, the copy of what is behind, the remap tables', the first atlas page's, a
   page's side; a root's depth texture is its handle with GPU_DEPTH's kind. */
enum {
    GPU_PALETTE = SOURCE_FONT + 1,
    GPU_BEHIND,
    GPU_REMAPS,
    GPU_PAGE_FIRST,
    GPU_PAGE = 1024,
    GPU_DEPTH = 8,
};

/* The palette's texture's rows: the palette's, then the map's, four cells a texel. */
enum { GPU_MAP_ROWS = PAL_CELLS / 4 / PAL_COLOURS, GPU_PALETTE_ROWS = PAL_ROWS + GPU_MAP_ROWS };

/* The boxes drawn in since the copy kept apart; past them, it is made again before the next read.
   The pipelines' ids, a bit of Gpu.made each. */
enum { GPU_DIRTY = 16, GPU_PIPELINES = 768 };

/* A box of a target's pixels, its edges at half pixels: none when x0 is not under x1. */
typedef struct {
    float x0, y0, x1, y1;
} GpuBox;

/* What a texture's levels after its first were made from: a view of its root at a version,
   keyed or not, and row 0's changes, and 1, when through it (0 not). */
typedef struct {
    bool held, keyed;
    Rect at;
    uint32_t version, row0;
} GpuLevels;

typedef struct {
    uint32_t handle, version;
    QxTextureFormat format; /* 0, none made */
    uint8_t levels;         /* its texture's: 0 or 1, the one */
    GpuLevels levelled;     /* what its levels after the first were made from */
    uint32_t page;          /* its page's texture; 0 its own */
    uint16_t x, y;          /* its place in the page */
    int32_t top, bottom;    /* the rows the CPU wrote since version was sent */
    int32_t fresh_top, fresh_bottom; /* rows read back since the GPU last drew in it */
    bool drawn;             /* the GPU drew in it since it was read back */
    bool depth;             /* its depth texture made */
    uint32_t matched;       /* fixed, a direct root's indices: row 0's changes they are of, and 1 */
} GpuTexture;

/* An atlas page: the next place, x along the row at y, row the row's height so far. */
typedef struct {
    QxTextureFormat format;
    uint32_t live; /* the roots in it */
    uint16_t x, y, row;
} GpuPage;

/* Where a source's root is: its texture, its place in it, whether it holds indices and them in
   alpha, its depth texture (0 none), and its view's levels there (1, its own alone). */
typedef struct {
    uint32_t id;
    uint16_t x, y;
    bool indexed, alpha;
    uint32_t depth;
    uint32_t levels;
} GpuSource;

/* What gpu_texture is asked for: a root drawn into, RGBA and ahead of the CPU till read back; on
   a fixed host a direct root's indices (matched); a view's levels (MIPMAP), keyed or not, its
   root read back first. */
enum { GPU_INTO = 1, GPU_MATCHED = 2, GPU_MIPMAP = 4, GPU_KEYED = 8 };

/* A lookup the host holds (fixed): what its words were made from, into an 8-bit target; given. */
typedef struct {
    PalKey key;
    bool eight, given;
} GpuLookup;

/* What the GPU was asked: draws (batches), texture uploads, and reads waited for. */
typedef struct {
    uint32_t batches, uploads, waits;
} GpuCount;

typedef struct {
    GpuList list;
    GpuTexture own[SOURCE_FONT + 1]; /* the SOURCE_ textures */
    GpuTexture *textures;            /* by a root's slot */
    uint32_t ntextures;
    GpuPage *pages; /* the first's texture PAGE_FIRST */
    uint32_t npages, cappages;
    bool passing;        /* a pass since the list began */
    uint32_t pass, deep; /* its texture and depth texture */
    int32_t w, h;        /* its size */
    Rect clip;
    uint32_t behind;            /* the texture GPU_BEHIND copies; 0 none */
    int32_t behind_w, behind_h; /* GPU_BEHIND's size; 0 not made */
    GpuBox dirty[GPU_DIRTY];    /* drawn in behind since the copy, by calls before this one */
    uint32_t ndirty;            /* past GPU_DIRTY, more */
    GpuBox call;                /* drawn in the pass by this call */
    uint32_t palette;           /* the palette's changes when sent, and 1; 0 not yet */
    uint32_t mapped;            /* row 0's changes when the map was sent, and 1; 0 not yet */
    uint32_t row0;              /* row 0's changes when the palette was last sent, and 1 */
    uint32_t remapped;          /* the remap tables' changes when sent, and 1; 0 not yet */
    uint32_t coloured;          /* those an 8-bit canvas's colours are of; 0 none */
    uint32_t colours;           /* fixed: those COLOURS last sent; 0 none */
    GpuLookup lookups[QX_LIST_LOOKUPS]; /* fixed: each the host holds */
    uint32_t looked;                    /* the one the draws go through */
    bool eight;                         /* the canvas is 8 bits */
    int32_t screen_w, screen_h;         /* its size */
    float down;      /* the shader's: 1 where clip space's y runs down a texture's rows, else -1 */
    uint32_t white;  /* the white texel shapes draw from */
    uint8_t *page;   /* the canvas's pixels, read back */
    uint32_t shader; /* the language (QxShader) */
    bool fixed;      /* it is FIXED: none (fixed.h) */
    bool mipmaps;    /* it takes a texture's levels: minor 8 */
    Palette *pal;    /* gfx's, for a fixed host's colours */
    uint64_t made[GPU_PIPELINES / 64]; /* the pipelines made, a bit each */
    GpuCount count;                    /* since gpu_counted */
    /* moved by each change to a texture's entry: what gpu_texture gave holds while it stays */
    uint32_t epoch;
} Gpu;

/* What a call's vertices share. */
typedef struct {
    Gpu *gpu;
    Vec at;             /* the target's place in its texture: a view's */
    Rect clip;          /* the target's */
    GpuVertex template; /* its vertices': tint and light; a texture's rectangle, row and stages */
    uint32_t texture;
    QxBlend blend;
    uint8_t depth; /* QxDepth */
    bool perspective;
    uint8_t alpha;
    bool eight;         /* the target is 8 bits: a shape's colour is an index */
    const uint8_t *lut; /* at 8 bits, the index each draws as (pal_lut); null each itself */
    uint32_t tint;
    uint32_t paint; /* a texture's colour: the tint, or SOLID's */
    bool solid;
    bool mipmap; /* its textures read their levels */
    bool behind; /* its pixels read what is behind them */
} GpuCall;

/* The canvas, s's size, 8 bits when eight, the palette pal and the pipelines, in the language s
   gave: false, no memory. */
bool gpu_open(Gpu *g, const QxScreen *s, bool eight, Palette *pal);
void gpu_close(Gpu *g);
/* p's root on the GPU, made and sent as it needs it, as want asks (GPU_'s). On a fixed host an
   8-bit root is INDEX, and a direct one too when matched: its texels the indices nearest them.
   False, no memory. */
bool gpu_texture(Gpu *g, const Source *p, uint32_t want, GpuSource *out);
/* p's root's depth texture, made, all 0, if it had none (*fresh then): false, no memory. */
bool gpu_depth(Gpu *g, const Source *p, uint32_t *id, bool *fresh);
/* Rows top to bottom of s's root written by the CPU, s its version before: those sent with them,
   from the first written to the last, read back first where the GPU drew. False, no memory. */
bool gpu_wrote(Gpu *g, const Source *s, int32_t top, int32_t bottom);
/* The draws after go into id, w by h, within clip, with depth texture deep (0 none), the list
   played first once it holds LIST_MOST bytes: false, no memory. */
bool gpu_target(Gpu *g, uint32_t id, uint32_t deep, int32_t w, int32_t h, Rect clip);
/* The palette sent, if it changed, and row 0's map when map; a fixed host's 8-bit canvas, row 0 as
   COLOURS: false, no memory. */
bool gpu_palette(Gpu *g, Palette *pal, bool map);
/* The remap tables sent, if they changed since: false, no memory. */
bool gpu_remaps(Gpu *g, Palette *pal);
/* n vertices, four a quad, drawn as t's call: false, no memory. */
bool gpu_draw(Gpu *g, const GpuCall *t, const GpuVertex *v, uint32_t n);
/* v's colour is the tint's alone, never keyed: its texel does not matter. */
static inline bool gpu_shared(const GpuVertex *const v)
{
    return (v->stages & (GPU_STAGE_SOLID | GPU_STAGE_KEYED)) == GPU_STAGE_SOLID;
}

/* n disc vertices, four a quad, drawn as t's call: false, no memory. */
bool gpu_discs(Gpu *g, const GpuCall *t, const GpuDisc *v, uint32_t n);
/* The list played, the canvas shown after it when show. */
void gpu_play(Gpu *g, bool show);
/* h's texture: null, none made. */
GpuTexture *gpu_made(Gpu *g, uint32_t h);
/* Rows top to bottom of s's root read back if the GPU drew in them since: false, no memory. */
bool gpu_sync(Gpu *g, const Source *s, int32_t top, int32_t bottom);
/* h, a root, freed: its texture with it. */
void gpu_forget(Gpu *g, uint32_t h);
/* The count since the last call, zeroed. */
GpuCount gpu_counted(Gpu *g);
#endif
