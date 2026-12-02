/* gfx's GPU lists (qx/qxlist.h's FIXED) played through an accelerator's driver (accel.h).
 *
 * # How it works
 * A texture's texels are kept here as a card takes them (texels.h), from when they are first
 * written or drawn from: the screen's never are. The card holds them as tiles,
 * sent as they are drawn from, and the rows changed since. A texture drawn into is a target of the
 * card's too, whose pixels are then ahead of the texels: read back before it is drawn from. A
 * texture written to while a target is painted onto it from its tiles.
 *
 * The screen is the first RGBA texture made of the screen's size, drawn in the card's screen. Once a frame is
 * shown, the card's next one is undefined: carried from the shown one as it is first drawn in,
 * unless that draw covers all of it opaque.
 *
 * Triangles go to the driver in batches, sent before any other call, which might change what they
 * draw. State and aim are sent when they change.
 *
 * An INDEX texture's tiles are the driver's indexed ones, drawn through the card's palette: made
 * for the target as indices.h holds it, and sent when another than the card's. Into a target
 * holding codes, its texel alone, and a blend drawn where its alpha is at least a half.
 *
 * A texture's levels after its first are kept here as sent. The card holds them, and a MIPMAP
 * draw reads them, only for a texture that is one tile of its own size and no target; any other
 * is drawn from its first.
 */
#include "plat/dos32/accel/accel.h"
#include "lib/reciprocal.h"
#include "plat/dos32/accel/indices.h"
#include "plat/dos32/accel/owed.h"
#include "plat/dos32/accel/soft.h"
#include "plat/dos32/accel/texels.h"
#include "plat/pmem.h"
#include "qx/qxlist.h"
#include <stddef.h>
#include <string.h>

enum : uint32_t { NONE = UINT32_MAX, WHITE = 0xFFFFFFFF, BYTE = 0xFF };

enum {
    RADIX = 8,
    FAN = 1 << RADIX,
    LEVELS = 32 / RADIX - 1, /* the trie's below its root */
    BATCH = 3 * 64,
    FANS = BATCH / 3, /* a polygon three corners at least */
    BAND = 16,        /* rows read back at once */
    RGBA = 4,
    ATTRIBUTES = 4,
    RECT = 4,
    QUAD = 4,
    TWO = 6, /* a rectangle's two triangles' corners */
    OPAQUE = 255,
    BITS = 64,
    ENTRY_BITS = 32, /* a palette's entries a word, as the CPU's */
    ENTRY_WORDS = INDICES / ENTRY_BITS,
    MILLI = 1000,
    HALF = 128,
    CARRIES = 32, /* rectangles carried a call */
    OWED_REST = 4, /* a carry takes the rest owed when this share of the screen or less */
};

static_assert((int)ACCEL_COLOUR == QX_FIXED_COLOUR && (int)ACCEL_TEXEL == QX_FIXED_TEXEL);
static_assert((int)ACCEL_MASK == QX_FIXED_MASK);
static_assert((int)ACCEL_NONE == QX_BLEND_NONE && (int)ACCEL_KEEP == QX_BLEND_KEEP);
static_assert((int)ACCEL_MIX == QX_BLEND_MIX && (int)ACCEL_ADD == QX_BLEND_ADD);
static_assert(ACCEL_DEPTH_TEST == QX_DEPTH_TEST && ACCEL_DEPTH_WRITE == QX_DEPTH_WRITE);
static_assert(ACCEL_KEY == QX_FIXED_KEY && ACCEL_LINEAR == QX_FIXED_LINEAR);
static_assert(CUT_CORNERS <= ACCEL_SIDES && QUAD <= ACCEL_SIDES);

/* The list's objects by their ids: a byte of an id a level, so each is found in four steps. */
typedef struct {
    void **root;
} Ids;

typedef void Each(void *object);

typedef struct {
    uint8_t *bytes;
    uint32_t n;
} Buffer;

typedef struct {
    AccelSource source;
    uint8_t flags; /* QX_FIXED_'s */
    AccelBlend blend;
    uint8_t depth;
    uint32_t stride;
    uint32_t at[ATTRIBUTES]; /* each location's offset: NONE, not given */
} Pipeline;

typedef struct {
    uint16_t *texels; /* w by h: null, none yet, every texel 0 */
    uint16_t w, h;
    bool depth; /* a depth texture: no texels */
    bool index; /* INDEX: a texel's low byte its index */
    CutGrid grid;
    uint32_t *tiles;     /* the grid's texture slots, a row across: 0, not made */
    int32_t top, bottom; /* the texel rows its tiles lack: none, top not under bottom */
    uint32_t target;     /* its target's slot, ACCEL_SCREEN the screen's: NONE, none */
    bool deep;           /* the target has a depth buffer */
    bool ahead;          /* the target's pixels are newer than the texels */
    bool blank;          /* every texel 0, as made */
    uint32_t serial;     /* a depth texture's, none other's the same */
    uint32_t held;       /* the depth texture's serial the target's depth buffer holds: 0, none */
    uint32_t used;       /* the play it was last drawn from */
    uint32_t passed;     /* the pass it was last drawn into */
    uint32_t indices[ENTRY_WORDS]; /* INDEX: the indices its texels may hold, a bit each */
    bool any;                      /* INDEX: drawn into, its texels may hold any */
    uint32_t changes;              /* its texels', counted */
    struct Looked *looked;         /* a one-tile INDEX texture's, by lookup: null, none made */
    uint8_t levels;                /* TEXTURE's, the first counted */
    uint16_t *chain;               /* its levels after the first, in turn: null, none yet, all 0 */
    uint8_t tile_levels;           /* its tile's when made */
    uint32_t stale;                /* the levels its tile lacks, a bit each */
} Texture;

/* A one-tile INDEX texture's tile with its texels through a lookup, drawn through the palette
   as it is: its slot (0, none); the lookup's giving, the texels' changes and the key it is of;
   none, it cannot be (a texel but 0 looked up as 0, the key); the indices it holds. */
typedef struct Looked {
    uint32_t slot, giving, changes;
    bool keyed, none;
    uint32_t indices[ENTRY_WORDS];
} Looked;

/* A draw's pieces: its texture, the tiles drawn from (its own, or one through a lookup), and
   state. */
typedef struct {
    const Texture *t;
    const uint32_t *tiles;
    AccelState s;
} Pieces;

/* What the card's palette is made of: the target's hold, the lookup's giving (0, each index
   itself) and COLOURS' of that count (0, not read). */
typedef struct {
    IndicesHeld held;
    uint32_t lookups, colourings;
} Paletted;

static struct {
    const AccelDriver *d; /* null, none open */
    AccelCard card;
    uint16_t w, h;
    bool vsync, discard; /* the screen's QX_SCREEN_VSYNC and QX_SCREEN_DISCARD */
    Ids buffers, textures, pipelines;
    uint32_t screen; /* the texture shown: NONE, none yet */
    owed_t owed;     /* the screen's next frame owed the shown one's pixels */
    bool shown;      /* by this play */
    uint32_t plays, serials, passes;

    Texture *pass; /* the draws' target: null, none */
    bool pass_deep;
    bool pass_card; /* the pass is the card's target; else drawn on the CPU till a draw needs the card */
    AccelRect clip;

    /* what the driver was sent: the target aimed at (NONE, none) and its clip; the state */
    uint32_t aimed;
    AccelRect aimed_clip;
    AccelState sent;
    bool stated;
    AccelVertex batch[BATCH];
    uint8_t sides[FANS]; /* each polygon's corners */
    uint32_t batched, fans;

    uint64_t slots[ACCEL_TEXTURES / BITS], targets[ACCEL_TARGETS / BITS]; /* taken */
    Texture *target_of[ACCEL_TARGETS];                                    /* each target's */
    void *scratch; /* a tile's rows, or a band read back */
    size_t scratch_n;

    /* the lookups' words, null until one is given, each's giving counted (0, each index itself),
       the one drawn through; COLOURS' words, counted as given; the card's palette, its entries sent
       and those right for what it is made of, a bit each; the nearest index of each 565 word, of
       COLOURS' count memo_of */
    uint32_t (*lookups)[INDICES];
    uint32_t given[QX_LIST_LOOKUPS], gives, looked;
    uint32_t colours[INDICES], colourings;
    uint32_t palette[INDICES];
    uint32_t sent_entries[ENTRY_WORDS], made[ENTRY_WORDS];
    Paletted paletted;
    uint16_t *memo;
    uint32_t memo_of;
} p;

static void *zeroed(const size_t bytes)
{
    void *const z = pmem_resize(nullptr, bytes);

    if (z)
        memset(z, 0, bytes);

    return z;
}

static void *id_get(const Ids *const t, const uint32_t id)
{
    void *const *at = t->root;

    for (uint32_t shift = 32 - RADIX; at && shift; shift -= RADIX)
        at = (void *const *)at[id >> shift & (FAN - 1)];

    return at ? at[id & (FAN - 1)] : nullptr;
}

/* id's object made v: false, no memory. */
static bool id_put(Ids *const t, const uint32_t id, void *const v)
{
    void **at = t->root ? t->root : (t->root = zeroed(FAN * sizeof(void *)));

    for (uint32_t shift = 32 - RADIX; at && shift; shift -= RADIX) {
        void **const next = &at[id >> shift & (FAN - 1)];
        at = *next ? *next : (*next = zeroed(FAN * sizeof(void *)));
    }

    if (at)
        at[id & (FAN - 1)] = v;

    return at;
}

/* Each object under page, level levels up from its leaves, to each; the pages freed when done. */
static void walked(void **const page, const uint32_t level, Each *const each, const bool done)
{
    for (uint32_t i = 0; page && i < FAN; i++)
        if (page[i] && level)
            walked(page[i], level - 1, each, done);
        else if (page[i])
            each(page[i]);

    if (done)
        pmem_free(page);
}

/* The first slot of bits' n not taken, taken: 0, none left. */
static uint32_t taken(uint64_t *const bits, const uint32_t n)
{
    for (uint32_t w = 0; w < n / BITS; w++) {
        const uint64_t open = ~bits[w] & (w ? ~0ull : ~1ull); /* slot 0 is none */

        if (open) {
            const uint32_t b = (uint32_t)__builtin_ctzll(open);
            bits[w] |= 1ull << b;
            return w * BITS + b;
        }
    }

    return 0;
}

static void given_back(uint64_t *const bits, const uint32_t slot)
{
    bits[slot / BITS] &= ~(1ull << slot % BITS);
}

static void *scratch(const size_t bytes)
{
    if (bytes > p.scratch_n) {
        void *const s = pmem_resize(p.scratch, bytes);

        if (!s)
            return nullptr;

        p.scratch = s;
        p.scratch_n = bytes;
    }

    return p.scratch;
}

static void flushed(void)
{
    if (p.fans)
        p.d->fans(p.batch, p.sides, p.fans);

    p.batched = p.fans = 0;
}

/* The screen's cells marked to carry made the shown frame's. */
static void carried_marked(void)
{
    AccelRect r[CARRIES];

    for (uint32_t n; (n = owed_carried(&p.owed, r, CARRIES));) {
        flushed();
        p.d->carry(r, n);
    }
}

/* The screen's next frame made the shown one's where owed. */
static void carried(void)
{
    if (!p.owed.n)
        return;

    owed_read(&p.owed, (AccelRect){0, 0, p.w, p.h});
    carried_marked();
}

/* t to be drawn in or read from: the screen's frame carried first. */
static void touched(const Texture *const t)
{
    if (t->target == ACCEL_SCREEN)
        carried();
}

static bool same_rect(const AccelRect a, const AccelRect b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static void aimed(const uint32_t target, const AccelRect clip)
{
    if (target == p.aimed && same_rect(clip, p.aimed_clip))
        return;

    flushed();
    p.d->aim(target, clip);
    p.aimed = target;
    p.aimed_clip = clip;
}

static bool same_state(const AccelState *const a, const AccelState *const b)
{
    return a->texture == b->texture && a->source == b->source && a->flags == b->flags &&
           a->blend == b->blend && a->alpha == b->alpha && a->depth == b->depth;
}

/* The driver's state s, sent if it is not. */
static void stated(const AccelState *const s)
{
    if (p.stated && same_state(s, &p.sent))
        return;

    flushed();
    p.d->state(s);
    p.sent = *s;
    p.stated = true;
}

/* A polygon of n corners in the batch, in the state sent: its corners' place. */
static AccelVertex *room(const uint32_t n)
{
    if (p.batched + n > BATCH || p.fans == FANS)
        flushed();

    AccelVertex *const at = &p.batch[p.batched];

    p.batched += n;
    p.sides[p.fans++] = (uint8_t)n;
    return at;
}

/* The polygon room last gave taken back. */
static void unroomed(void) { p.batched -= p.sides[--p.fans]; }

/* The polygon room last gave cut to its first n corners. */
static void shortened(const uint32_t n)
{
    p.batched -= p.sides[p.fans - 1] - n;
    p.sides[p.fans - 1] = (uint8_t)n;
}

/* Whether corners a and b lie at one place, told by their bits. */
static bool at_one_place(const AccelVertex *const a, const AccelVertex *const b)
{
    static_assert(offsetof(AccelVertex, y) == offsetof(AccelVertex, x) + sizeof(float));

    uint64_t at_a, at_b;

    memcpy(&at_a, &a->x, sizeof at_a);
    memcpy(&at_b, &b->x, sizeof at_b);
    return at_a == at_b;
}

/* Polygon v, n corners round, in the state sent. */
static void appended(const AccelVertex *const v, const uint32_t n)
{
    AccelVertex *const at = room(n);

    for (uint32_t i = 0; i < n; i++)
        at[i] = v[i];
}

/* Polygon v, n corners round, drawn with state s. */
static void drawn(const AccelState *const s, const AccelVertex *const v, const uint32_t n)
{
    stated(s);
    appended(v, n);
}

/* A quad over pixels x0 up to x1, y0 up to y1, its texels s0, t0 on, at depth 0. */
static void quad(
    AccelVertex v[QUAD],
    const float x0,
    const float y0,
    const float x1,
    const float y1,
    const float s0,
    const float t0
)
{
    const float s1 = s0 + (x1 - x0), t1 = t0 + (y1 - y0);

    v[0] = (AccelVertex){x0, y0, 0, 1, s0, t0, WHITE};

    v[1] = (AccelVertex){x1, y0, 0, 1, s1, t0, WHITE};

    v[2] = (AccelVertex){x1, y1, 0, 1, s1, t1, WHITE};

    v[3] = (AccelVertex){x0, y1, 0, 1, s0, t1, WHITE};
}

static void dirtied(Texture *const t, const int32_t top, const int32_t bottom)
{
    const bool none = t->top >= t->bottom;

    t->changes++;

    t->top = none || top < t->top ? top : t->top;
    t->bottom = none || bottom > t->bottom ? bottom : t->bottom;
}

static uint32_t tiles_of(const Texture *const t) { return (uint32_t)t->grid.across * t->grid.down; }

/* t's tiles through lookups given back. */
static void unlooked(void *const object)
{
    Texture *const t = object;

    for (uint32_t i = 0; t->looked && i < QX_LIST_LOOKUPS; i++) {
        if (!t->looked[i].slot)
            continue;

        flushed();
        p.d->forget(t->looked[i].slot);
        given_back(p.slots, t->looked[i].slot);
        t->looked[i] = (Looked){};
    }
}

/* t's tiles given back. */
static void forgotten(Texture *const t)
{
    for (uint32_t i = 0; t->tiles && i < tiles_of(t); i++) {
        if (!t->tiles[i])
            continue;

        flushed();
        p.d->forget(t->tiles[i]);
        given_back(p.slots, t->tiles[i]);
        t->tiles[i] = 0;
    }

    unlooked(t);
}

/* A texture not drawn from in this play: its tiles given back, for room. */
static void evicted(void *const object)
{
    Texture *const t = object;

    if (t->used != p.plays)
        forgotten(t);
}

/* A texture slot made w by h with levels, indexed or not; if no room, the tiles of each texture not
   drawn from in this play given back, then, unless for a lookup's, each tile through a lookup: 0,
   no room still. */
static uint32_t tile_made(
    const uint16_t w,
    const uint16_t h,
    const uint8_t levels,
    const bool indexed,
    const bool looked
)
{
    for (uint32_t tries = 0; tries < (looked ? 2u : 3u); tries++) {
        const uint32_t slot = taken(p.slots, ACCEL_TEXTURES);

        flushed();

        if (slot && (indexed ? p.d->indexed(slot, w, h, levels) : p.d->texture(slot, w, h, levels)))
            return slot;

        if (slot)
            given_back(p.slots, slot);

        walked(p.textures.root, LEVELS, tries ? unlooked : evicted, false);
    }

    return 0;
}

/* t's texels, made 0 as first needed: null, no memory. */
static uint16_t *texels_of(Texture *const t)
{
    if (!t->texels)
        t->texels = zeroed((size_t)t->w * t->h * sizeof *t->texels);

    return t->texels;
}

/* t's tile is to hold its levels: one tile of its own size, no target's. */
static bool chained(const Texture *const t)
{
    const CutGrid *const g = &t->grid;

    return t->levels > 1 && g->across == 1 && g->down == 1 && t->w == g->tile_w &&
           t->h == g->tile_h && t->target == NONE;
}

/* t's tile holds its levels, and a draw reads them. */
static bool mipmapped(const Texture *const t) { return t->tile_levels > 1 && chained(t); }

/* t's level k, k from 1: its texels' first in the chain. */
static uint32_t level_at(const Texture *const t, const uint32_t k)
{
    uint32_t at = 0;

    for (uint32_t i = 1; i < k; i++)
        at += (uint32_t)(t->w >> i) * (uint32_t)(t->h >> i);

    return at;
}

/* t's chain, made 0 as first needed: null, no memory. */
static uint16_t *chain_of(Texture *const t)
{
    if (!t->chain)
        t->chain = zeroed((size_t)level_at(t, t->levels) * sizeof *t->chain);

    return t->chain;
}

/* t's tiles made and holding its texels, and its levels when chained: false, no room. */
static bool tiled(Texture *const t)
{
    const CutGrid *const g = &t->grid;
    const uint8_t levels = chained(t) ? t->levels : 1;

    if (!texels_of(t) || (t->levels > 1 && !chain_of(t)))
        return false;

    t->used = p.plays;

    for (uint32_t row = 0; row < g->down; row++)
        for (uint32_t column = 0; column < g->across; column++) {
            uint32_t *const slot = &t->tiles[row * g->across + column];
            const int32_t top = (int32_t)(row * g->tile_h);
            const bool made = !*slot, last = row + 1 == g->down;
            /* the texels a draw reaches, the driver's words two texels wide, or four indices */
            const uint32_t word = t->index ? TEXELS_INDEXED : 2;
            const uint32_t reached = texels_reached(t->w, column * g->tile_w, g->tile_w);
            const uint32_t wide = (reached + word - 1) & ~(word - 1);
            const int32_t tall = (int32_t)texels_reached(t->h, (uint32_t)top, g->tile_h);

            if (!made && t->top >= t->bottom)
                continue;

            if (made && !(*slot = tile_made(g->tile_w, g->tile_h, levels, t->index, false)))
                return false;

            if (made) {
                t->tile_levels = levels;
                t->stale = (1u << levels) - 2;
            }

            const int32_t from = t->top - top,
                          to = last && t->bottom >= t->h ? tall : t->bottom - top;
            const int32_t y0 = made || from < 0 ? 0 : from, y1 = made || to > tall ? tall : to;

            if (y0 >= y1)
                continue;

            uint16_t *const rows = scratch((size_t)wide * (uint32_t)(y1 - y0) * sizeof *rows);

            if (!rows)
                return false;

            texels_tile(
                t->texels,
                t->w,
                t->h,
                g,
                column,
                row,
                (uint32_t)y0,
                (uint32_t)y1,
                wide,
                rows
            );
            flushed();
            p.d->upload(*slot, 0, (AccelRect){0, y0, (int32_t)wide, y1 - y0}, rows, wide);
        }

    for (uint32_t k = 1; k < t->tile_levels && t->tiles[0]; k++)
        if (t->stale >> k & 1) {
            const uint16_t w = t->w >> k, h = t->h >> k;

            flushed();
            p.d->upload(
                t->tiles[0],
                (uint8_t)k,
                (AccelRect){0, 0, w, h},
                t->chain + level_at(t, k),
                w
            );
        }

    t->stale = 0;
    t->top = t->bottom = 0;
    return true;
}

/* t's tile through the lookup drawn through, into a target holding held, keyed or not: made, and
   its texels looked up, if not. Null, t draws through the palette's lookup: into colours, through
   each index itself, a target, of more tiles, no room or memory, or a texel but 0 keyed. */
static const Looked *looked_through(Texture *const t, const IndicesHeld held, const bool keyed)
{
    const uint32_t id = p.looked, giving = p.given[id];
    const CutGrid *const g = &t->grid;

    if (held == HELD_COLOURS || !giving || t->target != NONE || g->across != 1 || g->down != 1 ||
        (!t->looked && !(t->looked = zeroed(QX_LIST_LOOKUPS * sizeof *t->looked))))
        return nullptr;

    Looked *const l = &t->looked[id];

    if (l->giving == giving && l->changes == t->changes && l->keyed == keyed)
        return l->none ? nullptr : l;

    /* each index's through the lookup, keyed index 0 kept, the key's; the indices t's texels may
       hold, through it */
    const uint32_t *const lookup = p.lookups[id];
    uint8_t to[INDICES];
    uint32_t indices[ENTRY_WORDS] = {};
    bool none = false;

    for (uint32_t i = 0; i < INDICES; i++)
        to[i] = (uint8_t)(i || !keyed ? lookup[i] : 0);

    for (uint32_t w = 0; w < ENTRY_WORDS; w++)
        for (uint32_t b = t->indices[w]; b; b &= b - 1) {
            const uint32_t i = w * ENTRY_BITS + (uint32_t)__builtin_ctz(b);

            none |= i && keyed && !to[i];
            indices[to[i] / ENTRY_BITS] |= 1u << to[i] % ENTRY_BITS;
        }

    const uint32_t reached = texels_reached(t->w, 0, g->tile_w);
    const uint32_t wide = (reached + TEXELS_INDEXED - 1) & ~(TEXELS_INDEXED - 1);
    const uint32_t tall = texels_reached(t->h, 0, g->tile_h);
    const uint32_t slot =
        l->slot || none ? l->slot : tile_made(g->tile_w, g->tile_h, 1, true, true);

    *l = (Looked){slot, giving, t->changes, keyed, none || !slot, {}};

    uint16_t *const rows = l->none ? nullptr : scratch((size_t)wide * tall * sizeof *rows);

    if (!rows) {
        l->giving = l->none ? giving : 0; /* no memory: tried again */
        return nullptr;
    }

    texels_tile(t->texels, t->w, t->h, g, 0, 0, 0, tall, wide, rows);
    memcpy(l->indices, indices, sizeof indices);

    for (uint32_t i = 0; i < wide * tall; i++)
        rows[i] = (uint16_t)((rows[i] & ~BYTE) | to[rows[i] & BYTE]);

    flushed();
    p.d->upload(slot, 0, (AccelRect){0, 0, (int32_t)wide, (int32_t)tall}, rows, wide);
    return l;
}

/* What t's target holds (indices.h): the screen's indices COLOURS' colours. */
static IndicesHeld held_by(const Texture *const t)
{
    return !t->index ? HELD_COLOURS : t->target == ACCEL_SCREEN ? HELD_SHOWN : HELD_CODES;
}

/* The nearest indices' memo, of COLOURS as they are: null, no memory. */
static uint16_t *memo(void)
{
    if (!p.memo)
        p.memo = zeroed(INDICES_CELLS * sizeof *p.memo);
    else if (p.memo_of != p.colourings)
        memset(p.memo, 0, INDICES_CELLS * sizeof *p.memo);

    p.memo_of = p.colourings;
    return p.memo;
}

/* n pixels read back from INDEX texture t's target made their indices in place, each in every
   byte: false, no memory. */
static bool as_indices(const Texture *const t, uint8_t *const rgba, const uint32_t n)
{
    const bool shown = held_by(t) == HELD_SHOWN;
    uint16_t *const m = shown ? memo() : nullptr;

    if (shown && !m)
        return false;

    for (uint32_t i = 0; i < n; i++) {
        uint8_t *const c = rgba + (size_t)i * RGBA;
        memset(c, shown ? indices_nearest(c, p.colours, m) : indices_of_code(c), RGBA);
    }

    return true;
}

/* The palette's run of n entries from first sent, the draws before it first. */
static void entries_sent(const uint32_t first, const uint32_t n, bool *const sent)
{
    if (!*sent)
        flushed();

    *sent = true;
    p.d->palette(p.palette, first, n);
}

/* Whether the card's palette has had each of indices sent: drawn as a mask, a texel's colour is
   not drawn, and the driver keys index 0 alone. */
static bool sent_all(const uint32_t *const indices)
{
    uint32_t unsent = 0;

    for (uint32_t w = 0; w < ENTRY_WORDS; w++)
        unsent |= indices[w] & ~p.sent_entries[w];

    return !unsent;
}

/* The card's palette for INDEX texels holding indices into a target holding held, through the
   lookup drawn through or, own, each index itself: those entries sent where another than the
   card's, in runs. */
static void paletted(const IndicesHeld held, const bool own, const uint32_t *const indices)
{
    const Paletted k = {held, own ? 0 : p.given[p.looked], held == HELD_SHOWN ? p.colourings : 0};

    if (k.held != p.paletted.held || k.lookups != p.paletted.lookups ||
        k.colourings != p.paletted.colourings) {
        p.paletted = k;
        memset(p.made, 0, sizeof p.made);
    }

    uint32_t need = 0;

    for (uint32_t w = 0; w < ENTRY_WORDS; w++)
        need |= indices[w] & ~p.made[w];

    if (!need)
        return;

    const uint32_t *const lookup = k.lookups ? p.lookups[p.looked] : nullptr;
    uint32_t first = 0, n = 0; /* the run of entries changed, not yet sent */
    bool sent = false;

    for (uint32_t w = 0; w < ENTRY_WORDS; w++) {
        uint32_t b = indices[w] & ~p.made[w];

        p.made[w] |= b;

        for (; b; b &= b - 1) {
            const uint32_t at = (uint32_t)__builtin_ctz(b), i = w * ENTRY_BITS + at;
            const uint32_t e = indices_entry(i, lookup, p.colours, held);

            if (p.sent_entries[w] >> at & 1 && p.palette[i] == e)
                continue;

            p.palette[i] = e;
            p.sent_entries[w] |= 1u << at;

            if (n && first + n == i) {
                n++;
                continue;
            }

            if (n)
                entries_sent(first, n, &sent);

            first = i;
            n = 1;
        }
    }

    if (n)
        entries_sent(first, n, &sent);
}

/* t's texels made its target's pixels, if ahead: false, no memory. */
static bool pulled(Texture *const t)
{
    if (!t->ahead)
        return true;

    uint16_t *const texels = texels_of(t);
    uint8_t *const band = scratch((size_t)t->w * BAND * RGBA);

    if (!texels || !band)
        return false;

    touched(t);
    flushed();

    for (uint32_t y = 0; y < t->h; y += BAND) {
        const uint32_t n = t->h - y < BAND ? t->h - y : BAND;
        uint16_t *const row = texels + (size_t)y * t->w;
        p.d->read(t->target, (AccelRect){0, (int32_t)y, t->w, (int32_t)n}, band);

        if (!t->index)
            texels_from_rgba(row, t->w, band, (uint32_t)t->w * RGBA, t->w, n);
        else if (!as_indices(t, band, (uint32_t)t->w * n))
            return false;
        else
            for (uint32_t i = 0; i < (uint32_t)t->w * n; i++)
                row[i] = band[(size_t)i * RGBA];
    }

    t->ahead = t->blank = false;
    dirtied(t, 0, t->h);
    return true;
}

/* r of t's target made its texels. */
static void painted(Texture *const t, const AccelRect r)
{
    const CutGrid *const g = &t->grid;

    AccelState s = {
        .source = ACCEL_TEXEL,
        .flags = t->index ? ACCEL_REPLACE : 0,
        .blend = ACCEL_NONE,
        .alpha = OPAQUE,
    };

    AccelVertex v[QUAD];

    if (!tiled(t))
        return;

    touched(t);
    aimed(t->target, r);

    if (t->index)
        paletted(held_by(t), true, t->indices);

    for (uint32_t row = 0; row < g->down; row++)
        for (uint32_t column = 0; column < g->across; column++) {
            const int32_t left = (int32_t)(column * g->tile_w), top = (int32_t)(row * g->tile_h);
            const int32_t x0 = r.x > left ? r.x : left, y0 = r.y > top ? r.y : top;
            const int32_t right = left + g->tile_w, bottom = top + g->tile_h;
            const int32_t x1 = r.x + r.w < right ? r.x + r.w : right;
            const int32_t y1 = r.y + r.h < bottom ? r.y + r.h : bottom;

            if (x0 >= x1 || y0 >= y1)
                continue;

            s.texture = t->tiles[row * g->across + column];
            quad(
                v,
                (float)x0,
                (float)y0,
                (float)x1,
                (float)y1,
                (float)(x0 - left),
                (float)(y0 - top)
            );
            drawn(&s, v, QUAD);
        }
}

/* t's target's depth buffer made 0, far. */
static void depth_cleared(const Texture *const t)
{
    const AccelRect all = {0, 0, t->w, t->h};

    aimed(t->target, all);
    flushed();
    p.d->clear(all, 0, ACCEL_CLEAR_DEPTH);
}

/* t's target given back; the screen's is kept. */
static void dropped(Texture *const t)
{
    if (t->target == NONE || t->target == ACCEL_SCREEN)
        return;

    flushed();
    p.d->drop(t->target);
    given_back(p.targets, t->target);
    p.target_of[t->target] = nullptr;
    p.aimed = p.aimed == t->target ? NONE : p.aimed;
    t->target = NONE;
}

/* The target drawn into longest ago given back, its pixels pulled into its texels: false, none,
   or no memory. */
static bool target_evicted(void)
{
    Texture *oldest = nullptr;

    for (uint32_t i = 1; i < ACCEL_TARGETS; i++) {
        Texture *const t = p.target_of[i];

        if (t && (!oldest || t->passed < oldest->passed))
            oldest = t;
    }

    if (!oldest || !pulled(oldest))
        return false;

    dropped(oldest);
    return true;
}

/* t a target, with a depth buffer when deep, its pixels its texels, the oldest others given back
   for room: false, no room. */
static bool targeted(Texture *const t, const bool deep)
{
    if (t->target != NONE && (t->deep || !deep))
        return true;

    if (t->target != NONE && !pulled(t))
        return false;

    dropped(t);

    uint32_t slot;

    for (;;) {
        slot = taken(p.targets, ACCEL_TARGETS);
        flushed();

        if (slot && p.d->target(slot, t->w, t->h, deep))
            break;

        if (slot)
            given_back(p.targets, slot);

        if (!target_evicted())
            return false;
    }

    p.target_of[slot] = t;
    t->target = slot;
    t->deep = deep;
    t->held = 0;

    if (!t->blank)
        painted(t, (AccelRect){0, 0, t->w, t->h});

    return true;
}

/* t, the texture shown, drawn in the card's screen from now on. */
static void bound(Texture *const t)
{
    if (t->target == ACCEL_SCREEN || t->w != p.w || t->h != p.h)
        return;

    if (!pulled(t))
        return;

    dropped(t);
    t->target = ACCEL_SCREEN;
    t->deep = true;
    t->held = 0;

    if (!t->blank)
        painted(t, (AccelRect){0, 0, t->w, t->h});
}

static void discarded(void *const object)
{
    Texture *const t = object;

    pmem_free(t->texels);
    pmem_free(t->chain);
    pmem_free(t->tiles);
    pmem_free(t->looked);
    pmem_free(t);
}

static void buffer_discarded(void *const object)
{
    Buffer *const b = object;

    pmem_free(b->bytes);
    pmem_free(b);
}

static void texture_freed(const uint32_t id)
{
    Texture *const t = id_get(&p.textures, id);

    if (!t)
        return;

    forgotten(t);
    dropped(t);
    p.pass = p.pass == t ? nullptr : p.pass;
    discarded(t);
    id_put(&p.textures, id, nullptr);
}

/* The draw's index at i; its vertices bound-checked as fetched. */
static uint32_t index_at(const Buffer *const ib, const uint32_t i)
{
    uint32_t v;

    memcpy(&v, ib->bytes + (size_t)i * sizeof v, sizeof v);
    return v;
}

/* A draw's vertices: its pipeline's layout, its buffer's bytes, and the whole vertices they hold. */
typedef struct {
    const Pipeline *pl;
    const uint8_t *bytes;
    uint32_t n;
} Vertices;

static Vertices vertices_of(const Pipeline *const pl, const Buffer *const vb)
{
    return (Vertices){pl, vb->bytes, pl->stride ? vb->n / pl->stride : 0};
}

/* Whether a float's bits are above 0, +inf too: as w > 0 reads them, no NaN. */
static bool above_zero(const uint32_t bits) { return (int32_t)bits > 0 && bits <= 0x7F800000u; }

/* The bytes of the draw's vertex at index: null, past the vertices. */
static const uint8_t *vertex_at(const Vertices *const f, const uint32_t index)
{
    return index < f->n ? f->bytes + index * f->pl->stride : nullptr;
}

/* The vertex of pl's layout at b into *v: false, its w not above 0. A w of 1, a 2D draw's, is not
   divided. The words only moved are moved as integers: a float through a 486's FPU costs 10
   cycles to load and store. */
static bool fetched(const Pipeline *const pl, const uint8_t *const b, AccelVertex *const v)
{
    static_assert(offsetof(AccelVertex, z) == 2 * sizeof(float));
    static_assert(offsetof(AccelVertex, t) == offsetof(AccelVertex, s) + sizeof(float));

    uint32_t w, rgba = WHITE;
    float q;

    const uint8_t *const at = b + pl->at[QX_FIXED_AT_POSITION];

    memcpy(&w, at + 3 * sizeof(float), sizeof w);

    if (!above_zero(w))
        return false;

    memcpy(&q, &w, sizeof q);
    memcpy(&v->x, at, 3 * sizeof(float)); /* x, y and z */
    v->q = reciprocal(q);

    if (pl->at[QX_FIXED_AT_TEXEL] != NONE)
        memcpy(&v->s, b + pl->at[QX_FIXED_AT_TEXEL], 2 * sizeof(float));
    else
        memset(&v->s, 0, 2 * sizeof(float));

    if (pl->at[QX_FIXED_AT_COLOUR] != NONE)
        memcpy(&rgba, b + pl->at[QX_FIXED_AT_COLOUR], sizeof rgba);

    /* R, G, B, A bytes in order to ARGB: red and blue swapped */
    v->colour = (rgba & 0xFF00FF00) | (rgba >> 16 & 0xFF) | (rgba & 0xFF) << 16;
    return true;
}

/* The wrap's rectangle of the vertex of pl's layout at b to r. */
static void rect_of(const Pipeline *const pl, const uint8_t *const b, uint16_t r[RECT])
{
    if (pl->at[QX_FIXED_AT_RECT] != NONE)
        memcpy(r, b + pl->at[QX_FIXED_AT_RECT], RECT * sizeof *r);
    else
        memset(r, 0, RECT * sizeof *r);
}

/* The corners at indices into v, the first's bytes at b, a bit each fetched: one following the
   last found by an add, not a 486's multiply, as a quad's do. */
static uint32_t fetched_all(
    const Vertices *const f,
    const uint32_t *const indices,
    const uint32_t n,
    const uint8_t *b,
    AccelVertex *const v
)
{
    uint32_t ok = b && fetched(f->pl, b, &v[0]);

    for (uint32_t i = 1; i < n; i++) {
        const bool next = b && indices[i] == indices[i - 1] + 1 && indices[i] < f->n;

        b = next ? b + f->pl->stride : vertex_at(f, indices[i]);
        ok |= b && fetched(f->pl, b, &v[i]) ? 1u << i : 0;
    }

    return ok;
}

/* Whether rectangles a and b are the same, as words. */
static bool same_rect_words(const uint16_t a[RECT], const uint16_t b[RECT])
{
    uint64_t x, y;

    memcpy(&x, a, sizeof x);
    memcpy(&y, b, sizeof y);
    return x == y;
}

/* The draw's first two triangles are a rectangle over all of the pass, drawn opaque. */
static bool covers(
    const Pipeline *const pl,
    const Buffer *const vb,
    const Buffer *const ib,
    const uint32_t first,
    const uint32_t count
)
{
    enum { CORNERS = 4 };

    const Texture *const into = p.pass;

    const Vertices f = vertices_of(pl, vb);

    AccelVertex v[TWO];
    uint32_t omitted[2];

    if (count < TWO || pl->blend != ACCEL_NONE || pl->flags & QX_FIXED_KEY ||
        pl->depth & ACCEL_DEPTH_TEST || !same_rect(p.clip, (AccelRect){0, 0, into->w, into->h}))
        return false;

    for (uint32_t i = 0; i < TWO; i++) {
        const uint8_t *const b = vertex_at(&f, index_at(ib, first + i));

        if (!b || !fetched(pl, b, &v[i]))
            return false;
    }

    float x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;

    for (uint32_t i = 1; i < TWO; i++) {
        x0 = v[i].x < x0 ? v[i].x : x0;
        x1 = v[i].x > x1 ? v[i].x : x1;
        y0 = v[i].y < y0 ? v[i].y : y0;
        y1 = v[i].y > y1 ? v[i].y : y1;
    }

    if (x0 > 0 || y0 > 0 || x1 < into->w || y1 < into->h)
        return false;

    /* each the rectangle's corners but one, those left out opposite */
    for (uint32_t k = 0; k < 2; k++) {
        uint32_t seen = 0;

        for (uint32_t i = 3 * k; i < 3 * k + 3; i++) {
            const bool right = v[i].x == x1, bottom = v[i].y == y1;

            if ((!right && v[i].x != x0) || (!bottom && v[i].y != y0))
                return false;

            seen |= 1u << (right | bottom << 1);
        }

        if (__builtin_popcount(seen) != 3)
            return false;

        omitted[k] = (uint32_t)__builtin_ctz(~seen & ((1u << CORNERS) - 1));
    }

    return (omitted[0] ^ omitted[1]) == 3;
}

/* The x and y of the vertex of pl's layout at b: false, its w not above 0. */
static bool placed(const Pipeline *const pl, const uint8_t *const b, float *const xy)
{
    uint32_t w;

    const uint8_t *const at = b + pl->at[QX_FIXED_AT_POSITION];

    memcpy(&w, at + 3 * sizeof(float), sizeof w);
    memcpy(xy, at, 2 * sizeof(float));
    return above_zero(w);
}

/* The integers v lies between. */
static int32_t floored(const float v)
{
    const int32_t i = (int32_t)v;
    return (float)i > v ? i - 1 : i;
}

static int32_t ceiled(const float v)
{
    const int32_t i = (int32_t)v;
    return (float)i < v ? i + 1 : i;
}

/* r held in the clip. */
static AccelRect clipped_to(const AccelRect r)
{
    const AccelRect c = p.clip;
    const int32_t x0 = r.x > c.x ? r.x : c.x, y0 = r.y > c.y ? r.y : c.y;
    const int32_t x1 = r.x + r.w < c.x + c.w ? r.x + r.w : c.x + c.w;
    const int32_t y1 = r.y + r.h < c.y + c.h ? r.y + r.h : c.y + c.h;

    return x0 < x1 && y0 < y1 ? (AccelRect){x0, y0, x1 - x0, y1 - y0} : (AccelRect){};
}

/* The screen's cells a draw into it needs carried before it marked, its polygons in turn: one
   that writes every pixel of a cell draws it, one that reads it or writes some of it needs it.
   Opaque, a polygon writes each pixel it covers; a rectangle along the axes, every pixel whole
   inside it. */
static void owed_by(
    const Pipeline *const pl,
    const Buffer *const vb,
    const Buffer *const ib,
    const uint32_t first,
    const uint32_t count,
    const AccelBlend blend
)
{
    const Vertices f = vertices_of(pl, vb);
    const bool opaque = blend == ACCEL_NONE && !(pl->flags & QX_FIXED_KEY) &&
                        !(pl->depth & ACCEL_DEPTH_TEST);

    for (uint32_t i = 0; i + 3 <= count && p.owed.n;) {
        const uint32_t at = first + i;
        const bool four = i + 6 <= count && index_at(ib, at + 3) == index_at(ib, at) &&
                          index_at(ib, at + 4) == index_at(ib, at + 2);
        const uint32_t n = four ? QUAD : 3;
        const uint32_t corner[QUAD] = {
            index_at(ib, at),
            index_at(ib, at + 1),
            index_at(ib, at + 2),
            four ? index_at(ib, at + 5) : 0,
        };
        float xy[QUAD][2];
        bool ok = true;

        i += four ? TWO : 3;

        for (uint32_t k = 0; k < n && ok; k++) {
            const uint8_t *const b = vertex_at(&f, corner[k]);
            ok = b && placed(pl, b, xy[k]);
        }

        if (!ok) { /* a corner past the vertices or behind the eye: anywhere */
            owed_read(&p.owed, p.clip);
            continue;
        }

        float x0 = xy[0][0], x1 = x0, y0 = xy[0][1], y1 = y0;

        for (uint32_t k = 1; k < n; k++) {
            x0 = xy[k][0] < x0 ? xy[k][0] : x0;
            x1 = xy[k][0] > x1 ? xy[k][0] : x1;
            y0 = xy[k][1] < y0 ? xy[k][1] : y0;
            y1 = xy[k][1] > y1 ? xy[k][1] : y1;
        }

        /* a rectangle along the axes: each corner at one of the four, all four met */
        uint32_t seen = 0;

        for (uint32_t k = 0; k < n && four; k++) {
            const bool right = xy[k][0] == x1, bottom = xy[k][1] == y1;

            if ((right || xy[k][0] == x0) && (bottom || xy[k][1] == y0))
                seen |= 1u << (right | bottom << 1);
        }

        /* the pixels it may reach, and those whole inside it */
        const int32_t ax = floored(x0), ay = floored(y0);
        const int32_t bx = ceiled(x1), by = ceiled(y1);

        if (opaque && seen == 0xF) {
            const int32_t cx = ceiled(x0), cy = ceiled(y0);
            const int32_t dx = floored(x1), dy = floored(y1);

            owed_written(&p.owed, clipped_to((AccelRect){cx, cy, dx - cx, dy - cy}));

            /* on whole pixels: none it may reach but those it writes */
            if (cx == ax && cy == ay && dx == bx && dy == by)
                continue;
        }

        owed_read(&p.owed, clipped_to((AccelRect){ax, ay, bx - ax, by - ay}));
    }
}

/* t's grid for a draw of flags, its wrap rectangle r: the card's own wrap where it can, the
   card's flags to *flags. */
static CutGrid gridded(
    const Texture *const t,
    const uint8_t flags,
    const uint16_t r[RECT],
    uint8_t *out
)
{
    const AccelRect whole = {0, 0, t->w, t->h};

    const AccelRect wrap = r[2] && r[3] ? (AccelRect){r[0], r[1], r[2], r[3]} : whole;

    const bool on_s = flags & QX_FIXED_WRAP_U, on_t = flags & QX_FIXED_WRAP_V;

    CutGrid g = t->grid;

    const bool card_s = on_s && g.across == 1 && t->w == g.tile_w && !wrap.x && wrap.w == t->w;
    const bool card_t = on_t && g.down == 1 && t->h == g.tile_h && !wrap.y && wrap.h == t->h;

    g.wrap = wrap;
    g.wrap_s = on_s && !card_s;
    g.wrap_t = on_t && !card_t;
    *out = (uint8_t)((flags & (ACCEL_KEY | ACCEL_LINEAR)) | (card_s ? ACCEL_WRAP_S : 0) |
                     (card_t ? ACCEL_WRAP_T : 0));
    return g;
}

static void piece(
    void *const ctx,
    const uint32_t column,
    const uint32_t row,
    const AccelVertex *const v,
    const uint32_t n
)
{
    Pieces *const c = ctx;

    if (c->tiles)
        c->s.texture = c->tiles[row * c->t->grid.across + column];

    drawn(&c->s, v, n);
}

static void op_buffer(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;

    Buffer *b = id_get(&p.buffers, a[0]);

    if (!b && (b = zeroed(sizeof *b)) && !id_put(&p.buffers, a[0], b)) {
        pmem_free(b);
        return;
    }

    uint8_t *const bytes = b && b->n < a[1] ? pmem_resize(b->bytes, a[1]) : nullptr;

    if (bytes) {
        b->bytes = bytes;
        b->n = a[1];
    }
}

static void op_write(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;
    Buffer *const b = id_get(&p.buffers, a[0]);

    if (b && a[1] && a[1] <= b->n)
        memcpy(b->bytes, qx_list_pointer(a + 2), a[1]);
}

static void op_texture(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;
    const uint32_t id = a[0], w = a[1], h = a[2], levels = e->args > 4 ? a[4] : 1;
    const bool depth = a[3] == QX_TEXTURE_DEPTH, index = a[3] == QX_TEXTURE_INDEX;

    texture_freed(id);

    if (!w || !h || w > UINT16_MAX || h > UINT16_MAX ||
        (!depth && !index && a[3] != QX_TEXTURE_RGBA) || !levels || levels > BITS / 2 ||
        !(w >> (levels - 1)) || !(h >> (levels - 1)))
        return;

    Texture *const t = zeroed(sizeof *t);

    if (!t)
        return;

    *t = (Texture){
        .w = (uint16_t)w,
        .h = (uint16_t)h,
        .depth = depth,
        .index = index,
        .target = NONE,
        .blank = true,
        .indices = {1},
        .levels = depth ? 1 : (uint8_t)levels,
    };

    if (depth) {
        t->serial = ++p.serials;
    } else {
        t->grid = texels_grid(t->w, t->h, index, &p.card);
        t->tiles = zeroed(tiles_of(t) * sizeof *t->tiles);
        dirtied(t, 0, t->h);
    }

    if ((!depth && !t->tiles) || !id_put(&p.textures, id, t)) {
        discarded(t);
        return;
    }

    if (p.screen == NONE && !depth && w == p.w && h == p.h)
        p.screen = id;

    if (id == p.screen)
        bound(t);
}

static void op_free(const QxListEntry *const e) { texture_freed(e->arg[0]); }

/* The indices h rows of w, pitch bytes apart, hold: among those INDEX texture t's texels may. */
static void marked(
    Texture *const t,
    const uint8_t *const from,
    const uint32_t pitch,
    const uint32_t w,
    const uint32_t h
)
{
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t i = from[(size_t)y * pitch + x];
            t->indices[i / ENTRY_BITS] |= 1u << i % ENTRY_BITS;
        }
}

static void op_upload(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;
    const uint32_t x = a[1], y = a[2], w = a[3], h = a[4], k = e->args > 8 ? a[8] : 0;
    Texture *const t = id_get(&p.textures, a[0]);
    const uint32_t wide = t ? (uint32_t)t->w >> k : 0, tall = t ? (uint32_t)t->h >> k : 0;

    if (!t || t->depth || k >= t->levels || !w || !h || x > wide || w > wide - x || y > tall ||
        h > tall - y)
        return;

    uint16_t *const texels = k ? chain_of(t) : texels_of(t);

    if (!texels)
        return;

    uint16_t *const to = texels + (k ? level_at(t, k) : 0) + (size_t)y * wide + x;

    if (t->index) {
        texels_from_indices(to, wide, qx_list_pointer(a + 6), a[5], w, h);
        marked(t, qx_list_pointer(a + 6), a[5], w, h);
    } else
        texels_from_rgba(to, wide, qx_list_pointer(a + 6), a[5], w, h);

    if (k) {
        t->stale |= 1u << k;
        return;
    }

    t->blank = false;
    dirtied(t, (int32_t)y, (int32_t)(y + h));

    if (t->target != NONE)
        painted(t, (AccelRect){(int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h});
}

static void op_pipeline(const QxListEntry *const e)
{
    static const uint8_t formats[ATTRIBUTES] = {
        QX_ATTRIBUTE_FLOAT4,
        QX_ATTRIBUTE_FLOAT2,
        QX_ATTRIBUTE_UBYTE4,
        QX_ATTRIBUTE_USHORT4,
    };

    static const uint8_t bytes[ATTRIBUTES] = {16, 8, 4, 8};

    const uint32_t *const a = e->arg;
    const uint32_t attributes = (e->args - QX_PIPELINE_ATTRIBUTES) / QX_ATTRIBUTE_WORDS;

    Pipeline pl = {
        .source = (AccelSource)a[QX_FIXED_SOURCE],
        .flags = (uint8_t)a[QX_FIXED_FLAGS],
        .blend = (AccelBlend)(a[1] & 0xFF),
        .depth = (uint8_t)(a[1] >> 8),
        .stride = a[2],
        .at = {NONE, NONE, NONE, NONE},
    };

    if (pl.source < ACCEL_COLOUR || pl.source > ACCEL_MASK || pl.blend > ACCEL_KEEP)
        return;

    for (uint32_t i = 0; i < attributes; i++) {
        const uint32_t *const at = a + QX_PIPELINE_ATTRIBUTES + i * QX_ATTRIBUTE_WORDS;
        const uint32_t location = at[0];

        if (location >= ATTRIBUTES || at[1] != formats[location] || at[2] > pl.stride ||
            bytes[location] > pl.stride - at[2])
            return;

        pl.at[location] = at[2];
    }

    Pipeline *had = id_get(&p.pipelines, a[0]);

    if (pl.at[QX_FIXED_AT_POSITION] == NONE)
        return;

    if (!had && (had = zeroed(sizeof *had)) && !id_put(&p.pipelines, a[0], had)) {
        pmem_free(had);
        return;
    }

    if (had)
        *had = pl;
}

static void op_pass(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;
    Texture *const t = id_get(&p.textures, a[0]);
    const Texture *const depth = t && e->args > 1 && a[1] ? id_get(&p.textures, a[1]) : nullptr;
    const bool deep = depth && depth->depth && depth->w == t->w && depth->h == t->h;

    p.pass = nullptr;

    if (!t || t->depth)
        return;

    /* an INDEX texture the card is not ahead in is drawn on the CPU while it can be */
    p.pass_card = !t->index || deep || t->target == ACCEL_SCREEN || (t->target != NONE && t->ahead);

    if (p.pass_card && !targeted(t, deep))
        return;

    t->passed = ++p.passes;

    if (deep && t->held != depth->serial) {
        depth_cleared(t);
        t->held = depth->serial;
    }

    p.pass = t;
    p.pass_deep = deep;
    p.clip = (AccelRect){0, 0, t->w, t->h};
}

static void op_clip(const QxListEntry *const e)
{
    const int32_t *const a = (const int32_t *)e->arg;

    if (!p.pass)
        return;

    const int32_t x0 = a[0] > 0 ? a[0] : 0, y0 = a[1] > 0 ? a[1] : 0;
    const int32_t x1 = a[0] + a[2] < p.pass->w ? a[0] + a[2] : p.pass->w;
    const int32_t y1 = a[1] + a[3] < p.pass->h ? a[1] + a[3] : p.pass->h;

    p.clip = (AccelRect){x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
}

/* The first pixel whose centre is at or past f, f's bits under 2 to the 18th: f snapped to the
   card's sixteenths by one add, not a 486's float to integer, its control word set and reset. */
static int32_t first_pixel(const float f)
{
    const float snapped = f + 786432.0f; /* 1.5 * 2^19: its last bit a sixteenth */
    uint32_t b;

    memcpy(&b, &snapped, sizeof b);
    return ((int32_t)(b & 0x7FFFFF) - (1 << 22) + 7) >> 4; /* centre i at 16 i + 8 */
}

/* The pixels, clipped, quad v fills as one colour along the axes, to *r: false, not one. Told by
   the bits, the FPU spared. */
static bool filled_rect(const AccelVertex v[QUAD], AccelRect *const r)
{
    enum : uint32_t { ONE = 0x3F800000, FAR = 0x48800000, MAGNITUDE = 0x7FFFFFFF }; /* 1's, 2^18's */

    uint32_t x[QUAD], y[QUAD], q;

    for (uint32_t i = 0; i < QUAD; i++) {
        memcpy(&x[i], &v[i].x, sizeof *x);
        memcpy(&y[i], &v[i].y, sizeof *y);
        memcpy(&q, &v[i].q, sizeof q);

        if (q != ONE || v[i].colour != v[0].colour || (x[i] & MAGNITUDE) >= FAR ||
            (y[i] & MAGNITUDE) >= FAR)
            return false;
    }

    const bool across = x[0] == x[3] && x[1] == x[2] && y[0] == y[1] && y[2] == y[3];
    const bool down = x[0] == x[1] && x[2] == x[3] && y[0] == y[3] && y[1] == y[2];

    if (!across && !down)
        return false;

    const int32_t xa = first_pixel(v[0].x), xb = first_pixel(v[2].x);
    const int32_t ya = first_pixel(v[0].y), yb = first_pixel(v[2].y);
    const int32_t x0 = xa < xb ? xa : xb, y0 = ya < yb ? ya : yb;

    *r = clipped_to((AccelRect){x0, y0, (xa < xb ? xb : xa) - x0, (ya < yb ? yb : ya) - y0});
    return true;
}

/* The draw's count indices from first, triangles of pipeline pl from texture t, or its tile l
   through a lookup, at alpha, into the pass holding held, blending as blend. An INDEX texel's alone
   unless blended, LINEAR not across a key a filter would mix; a colour as the pass holds it. */
static void triangles_drawn(
    const Pipeline *const pl,
    const Buffer *const vb,
    const Buffer *const ib,
    const uint32_t first,
    const uint32_t count,
    const Texture *const t,
    const Looked *const l,
    const uint8_t alpha,
    const AccelBlend blend,
    const IndicesHeld held
)
{
    const bool index = t && t->index, texel = pl->source == ACCEL_TEXEL;
    const bool alone = index && texel && (blend == ACCEL_NONE || blend == ACCEL_KEEP);
    /* a quad of one colour along the axes, opaque, is the card's fill: no triangles' setup */
    const bool fills = pl->source == ACCEL_COLOUR && blend == ACCEL_NONE && !pl->depth;
    const uint8_t cut = index && pl->flags & QX_FIXED_KEY ? ACCEL_LINEAR : 0;

    const Vertices f = vertices_of(pl, vb);

    Pieces c = {
        t,
        l   ? &l->slot
        : t ? t->tiles
            : nullptr,
        {.source = pl->source, .blend = blend, .alpha = alpha, .depth = pl->depth},
    };
    /* the x and y the card takes: the pass's sides and its reach past them */
    const int32_t reach = p.card.reach;
    const AccelRect band =
        reach ? (AccelRect){-reach, -reach, p.pass->w + 2 * reach, p.pass->h + 2 * reach}
              : (AccelRect){};
    /* the grid of the wrap's rectangle last met: a draw's triangles share it; whole, a triangle
       needs no cut but to the band; ready, the state sent is theirs */
    CutGrid g = {.across = 1, .down = 1, .band = band};
    uint16_t gridded_for[RECT] = {};
    bool grid = false, whole = false, ready = false;

    if (index && (texel || !sent_all(t->indices)))
        paletted(held, l, l ? l->indices : t->indices);

    for (uint32_t i = 0; i + 3 <= count;) {
        const uint32_t at = first + i;
        /* triangles a, b, c and a, c, d, as gfx draws a quad: one polygon */
        const bool four = i + 6 <= count && index_at(ib, at + 3) == index_at(ib, at) &&
                          index_at(ib, at + 4) == index_at(ib, at + 2);
        const uint32_t n = four ? QUAD : 3;
        const uint32_t corner[QUAD] = {
            index_at(ib, at),
            index_at(ib, at + 1),
            index_at(ib, at + 2),
            four ? index_at(ib, at + 5) : 0,
        };
        const uint8_t *const b = vertex_at(&f, corner[0]);
        uint16_t r[RECT]; /* the first corner's: the wrap's */

        i += four ? TWO : 3;

        if (!b)
            continue;

        if (t)
            rect_of(pl, b, r);

        if (t && (!grid || !same_rect_words(r, gridded_for))) {
            uint8_t flags;

            g = gridded(t, (uint8_t)(pl->flags & ~cut), r, &flags);
            g.band = band;
            memcpy(gridded_for, r, sizeof r);
            c.s.flags = flags | (alone ? ACCEL_REPLACE : 0) |
                        (!l && pl->flags & QX_FIXED_MIPMAP && mipmapped(t) ? ACCEL_MIPMAP : 0);
            c.s.texture = c.tiles[0];
            grid = true;
            whole = g.across == 1 && g.down == 1 && !g.wrap_s && !g.wrap_t;
            ready = false;
        }

        if (!ready && (!t || whole)) {
            stated(&c.s);
            ready = true;
        }

        AccelVertex kept[QUAD];
        AccelVertex *const v = t && !whole ? kept : room(n);
        const uint32_t ok = fetched_all(&f, corner, n, b, v);
        /* a triangle as gfx sends one, a quad whose fourth corner is its third: the second
           triangle has no area, and drawn it took a fourth of a strip's corners */
        const uint32_t m = n == QUAD && (ok & 0xC) == 0xC && at_one_place(&v[2], &v[3]) ? 3 : n;

        for (uint32_t k = 0; k < m && !texel; k++)
            v[k].colour = indices_colour(v[k].colour, p.colours, held);

        AccelRect fill;

        if (fills && m == QUAD && ok == 0xF && filled_rect(v, &fill)) {
            const uint32_t argb = v[0].colour;

            unroomed();

            if (fill.w) {
                flushed();
                p.d->clear(fill, argb, ACCEL_CLEAR_COLOUR);
            }

            continue;
        }

        if (v != kept && ok == (1u << n) - 1 && cut_inside(&band, v, m)) {
            shortened(m);
            continue;
        }

        if (v != kept) { /* a corner not fetched or past the band: each triangle alone */
            unroomed();
            memcpy(kept, v, n * sizeof *v);
        }

        /* a sprite across tiles: cut at their seams by its sides, not clipped as triangles */
        if (t && !whole && m == QUAD && ok == 0xF && cut_rect(&g, kept, piece, &c)) {
            ready = false;
            continue;
        }

        for (uint32_t k = 0; k < m - 2; k++) {
            const uint32_t need = k ? 0xD : 0x7; /* a, b, c; a, c, d */

            if ((ok & need) != need)
                continue;

            if (k)
                kept[1] = kept[0];

            const AccelVertex *const tri = kept + k; /* a, b, c; then a, c, d */

            if ((t && !whole) || !cut_inside(&band, tri, 3)) {
                cut_triangle(&g, tri, piece, &c);
                ready = false; /* a piece's tile may be another's */
                continue;
            }

            appended(tri, 3);
        }
    }
}

/* A rectangle along the pixels' edges a draw's quad is: its pixels r, held in the clip, and its
   texels' first, s and t, stepping back along x when flip_x, along y when flip_y, one a pixel. */
typedef struct {
    AccelRect r;
    int32_t s, t;
    bool flip_x, flip_y;
    uint32_t colour;
} SoftQuad;

static bool whole_number(const float f) { return (float)(int32_t)f == f; }

/* The quad of corners v, a, b, c, d round, as a SoftQuad of texels from a texture w by h, or a
   colour when w is 0, its texels unread: false, not one (along the axes, at whole pixels and
   texels, one to one, flat and in the texture). */
static bool soft_quad(const AccelVertex v[QUAD], const uint32_t w, const uint32_t h, SoftQuad *const q)
{
    const AccelVertex *at[QUAD] = {};
    float x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;

    for (uint32_t i = 0; i < QUAD; i++) {
        if (v[i].q != 1 || v[i].colour != v[0].colour || !whole_number(v[i].x) ||
            !whole_number(v[i].y) || (w && (!whole_number(v[i].s) || !whole_number(v[i].t))))
            return false;

        x0 = v[i].x < x0 ? v[i].x : x0;
        x1 = v[i].x > x1 ? v[i].x : x1;
        y0 = v[i].y < y0 ? v[i].y : y0;
        y1 = v[i].y > y1 ? v[i].y : y1;
    }

    for (uint32_t i = 0; i < QUAD; i++) {
        const bool right = v[i].x == x1, bottom = v[i].y == y1;

        if ((!right && v[i].x != x0) || (!bottom && v[i].y != y0) || at[right | bottom << 1])
            return false;

        at[right | bottom << 1] = &v[i];
    }

    const AccelRect whole = {(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
    const AccelRect r = clipped_to(whole);

    *q = (SoftQuad){r, 0, 0, false, false, v[0].colour};

    if (!w || !r.w)
        return true;

    const float ds = at[1]->s - at[0]->s, dt = at[2]->t - at[0]->t;

    if (at[2]->s != at[0]->s || at[3]->s != at[1]->s || at[1]->t != at[0]->t ||
        at[3]->t != at[2]->t || (ds != x1 - x0 && ds != x0 - x1) || (dt != y1 - y0 && dt != y0 - y1))
        return false;

    q->flip_x = ds < 0;
    q->flip_y = dt < 0;
    q->s = (int32_t)at[0]->s + (q->flip_x ? -1 - (r.x - whole.x) : r.x - whole.x);
    q->t = (int32_t)at[0]->t + (q->flip_y ? -1 - (r.y - whole.y) : r.y - whole.y);

    const int32_t s_end = q->s + (q->flip_x ? 1 - r.w : r.w - 1);
    const int32_t t_end = q->t + (q->flip_y ? 1 - r.h : r.h - 1);

    return q->s >= 0 && s_end >= 0 && q->s < (int32_t)w && s_end < (int32_t)w && q->t >= 0 &&
           t_end >= 0 && q->t < (int32_t)h && t_end < (int32_t)h;
}

/* The draw's quads, a, b, c and a, c, d by their indices, from the n-th on as SoftQuads, each to
   each: false, one is not, or not a quad. */
static bool soft_quads(
    const Pipeline *const pl,
    const Buffer *const vb,
    const Buffer *const ib,
    const uint32_t first,
    const uint32_t count,
    const Texture *const src,
    SoftQuad *const out,
    const bool keep
)
{
    const Vertices f = vertices_of(pl, vb);

    if (count % TWO)
        return false;

    for (uint32_t i = 0; i < count; i += TWO) {
        const uint32_t at = first + i;
        const uint32_t corner[QUAD] = {
            index_at(ib, at), index_at(ib, at + 1), index_at(ib, at + 2), index_at(ib, at + 5)};
        AccelVertex v[QUAD];
        SoftQuad q;

        if (index_at(ib, at + 3) != corner[0] || index_at(ib, at + 4) != corner[2] ||
            fetched_all(&f, corner, QUAD, vertex_at(&f, corner[0]), v) != 0xF ||
            !soft_quad(v, src ? src->w : 0, src ? src->h : 0, &q))
            return false;

        if (keep)
            out[i / TWO] = q;
    }

    return true;
}

/* A draw into the pass, an INDEX texture the card is not ahead in, drawn into its texels on the
   CPU: each quad a rectangle along the pixels' edges filled with its colour's index, its red, or
   an INDEX texture's texels copied one to one through the lookup. Blended into indices, it draws
   where its alpha is at least a half, as itself, as the card does into codes. False, not such a
   draw, or no memory: nothing drawn. */
static bool soft_drawn(
    const Pipeline *const pl,
    const Buffer *const vb,
    const Buffer *const ib,
    const uint32_t first,
    const uint32_t count,
    Texture *const src,
    const uint32_t alpha
)
{
    enum { MOST = 64 };

    Texture *const into = p.pass;
    const bool texel = pl->source == ACCEL_TEXEL;
    const bool blended = pl->blend == ACCEL_MIX || pl->blend == ACCEL_ADD;
    SoftQuad q[MOST];

    if (pl->blend == ACCEL_KEEP || pl->depth || pl->source == ACCEL_MASK ||
        pl->flags & ~(QX_FIXED_KEY | QX_FIXED_LINEAR) || count / TWO > MOST ||
        (texel && (!src || !src->index || src->depth || src == into)))
        return false;

    if (blended && alpha < HALF)
        return true;

    if ((texel && !pulled(src)) || !soft_quads(pl, vb, ib, first, count, texel ? src : nullptr, q, true))
        return false;

    uint16_t *const to = texels_of(into);
    uint16_t *const from = texel ? texels_of(src) : nullptr;

    if (!to || (texel && !from))
        return false;

    const uint32_t *const lookup = p.lookups && p.given[p.looked] ? p.lookups[p.looked] : nullptr;
    uint8_t through[INDICES];

    for (uint32_t i = 0; lookup && i < INDICES; i++)
        through[i] = (uint8_t)lookup[i];

    const soft_texels_t dst = {to, into->w, into->h}, s = {from, texel ? src->w : 0, texel ? src->h : 0};

    for (uint32_t k = 0; k < count / TWO; k++) {
        const AccelRect r = q[k].r;

        if (!r.w)
            continue;

        if (texel)
            soft_copied(&dst, r, &s, q[k].s, q[k].t, q[k].flip_x, q[k].flip_y,
                        lookup ? through : nullptr, pl->flags & QX_FIXED_KEY);
        else {
            const uint8_t index = (uint8_t)(q[k].colour >> 16);

            soft_filled(&dst, r, index);
            into->indices[index / ENTRY_BITS] |= 1u << index % ENTRY_BITS;
        }

        dirtied(into, r.y, r.y + r.h);
    }

    /* the indices src holds, through the lookup: without one, as they are, a word at a time */
    for (uint32_t w = 0; texel && w < ENTRY_WORDS; w++) {
        if (!lookup) {
            into->indices[w] |= src->indices[w];
            continue;
        }

        for (uint32_t b = src->indices[w]; b; b &= b - 1) {
            const uint8_t i = through[w * ENTRY_BITS + (uint32_t)__builtin_ctz(b)];
            into->indices[i / ENTRY_BITS] |= 1u << i % ENTRY_BITS;
        }
    }

    into->changes++;
    into->blank = false;
    dropped(into); /* the card's target, if any, behind its texels now */
    return true;
}

static void op_draw(const QxListEntry *const e)
{
    const uint32_t *const a = e->arg;
    const Pipeline *const pl = id_get(&p.pipelines, a[0]);
    const Buffer *const vb = id_get(&p.buffers, a[1]), *const ib = id_get(&p.buffers, a[2]);
    const uint32_t first = a[3], count = a[QX_DRAW_COUNT], alpha = a[5];
    const bool texel = pl && pl->source != ACCEL_COLOUR;
    Texture *const into = p.pass;
    Texture *const t =
        texel && e->args > QX_DRAW_TEXTURES ? id_get(&p.textures, a[QX_DRAW_TEXTURES]) : nullptr;

    if (!pl || !vb || !ib || !into || (pl->depth && !p.pass_deep) || !p.clip.w || !p.clip.h ||
        ((uint64_t)first + count) * sizeof(uint32_t) > ib->n)
        return;

    if (!p.pass_card) {
        if (soft_drawn(pl, vb, ib, first, count, t, alpha)) {
            return;
        }

        if (!targeted(into, false))
            return;

        p.pass_card = true;
    }

    /* into codes a blend is drawn where its alpha is at least a half, as itself */
    const IndicesHeld held = held_by(into);
    const bool coded = held == HELD_CODES,
               blended = pl->blend == ACCEL_MIX || pl->blend == ACCEL_ADD;
    const AccelBlend blend = coded && blended ? ACCEL_NONE : pl->blend;

    if ((coded && blended && alpha < HALF) ||
        (texel && (!t || t->depth || !pulled(t) || !tiled(t))))
        return;

    if (pl->blend != ACCEL_KEEP && into->target == ACCEL_SCREEN && p.owed.n) {
        if (covers(pl, vb, ib, first, count))
            owed_none(&p.owed);
        else
            owed_by(pl, vb, ib, first, count, blend);

        /* little left owed: all of it carried with these, one wait on the card, none tracked */
        if (p.owed.carry && p.owed.n <= (uint32_t)p.owed.across * p.owed.down / OWED_REST) {
            owed_read(&p.owed, (AccelRect){0, 0, p.w, p.h});
        }

        carried_marked();
    }

    aimed(into->target, p.clip);

    const bool looked = t && t->index && pl->source == ACCEL_TEXEL;
    const Looked *const l = looked ? looked_through(t, held, pl->flags & QX_FIXED_KEY) : nullptr;

    triangles_drawn(pl, vb, ib, first, count, t, l, (uint8_t)alpha, blend, held);

    if (pl->blend != ACCEL_KEEP) {
        into->ahead = true;
        into->blank = false;

        if (into->index && !into->any) {
            memset(into->indices, 0xFF, sizeof into->indices);
            into->any = true;
        }
    }
}

static void op_show(const QxListEntry *const e)
{
    const Texture *const t = id_get(&p.textures, e->arg[0]);

    if (!t || t->target != ACCEL_SCREEN)
        return;

    /* nothing drawn since the last show: the frame on the screen is this one, the next retrace
       waited for with vsync, as its swap would, the draws' pace kept */
    if (!p.discard && !p.owed.carry && p.owed.n == (uint32_t)p.owed.across * p.owed.down) {
        if (p.vsync)
            p.d->retrace();

        p.shown = true;
        return;
    }

    carried(); /* shown again undrawn: the next frame, undefined till carried */
    flushed();
    p.d->show(p.vsync);
    if (!p.discard)
        owed_shown(&p.owed);
    p.shown = true;
}

/* 256 words from a pointer's into to. */
static void words_taken(uint32_t *const to, const uint32_t *const a)
{
    memcpy(to, qx_list_pointer(a), INDICES * sizeof *to);
}

/* Whether lookup takes each index to itself. */
static bool itself(const uint32_t *const lookup)
{
    for (uint32_t i = 0; i < INDICES; i++)
        if (lookup[i] != i)
            return false;

    return true;
}

static void op_lookup(const QxListEntry *const e)
{
    const uint32_t id = e->arg[0];
    const uint32_t *const words = qx_list_pointer(e->arg + 1);

    if (id >= QX_LIST_LOOKUPS)
        return;

    if (words) {
        if (!p.lookups && !(p.lookups = zeroed(QX_LIST_LOOKUPS * sizeof *p.lookups)))
            return;

        /* the same words given again: the same lookup, its tiles kept */
        if (!p.given[id] || memcmp(p.lookups[id], words, sizeof p.lookups[id])) {
            words_taken(p.lookups[id], e->arg + 1);
            /* each index itself: none, each texture drawn from its own tiles */
            p.given[id] = itself(p.lookups[id]) ? 0 : ++p.gives;
        }
    }

    p.looked = id;
}

static void op_colours(const QxListEntry *const e)
{
    words_taken(p.colours, e->arg);
    p.colourings++;
}

typedef void Op(const QxListEntry *e);

/* Each op's, and its arguments at least; UNIFORMS, none: a fixed pipeline reads none. */
static const struct {
    Op *run;
    uint32_t args;
} OPS[] = {
    [QX_LIST_BUFFER] = {op_buffer, 3},
    [QX_LIST_WRITE] = {op_write, 4},
    [QX_LIST_TEXTURE] = {op_texture, 4},
    [QX_LIST_FREE] = {op_free, 1},
    [QX_LIST_UPLOAD] = {op_upload, 8},
    [QX_LIST_PIPELINE] = {op_pipeline, QX_PIPELINE_ATTRIBUTES},
    [QX_LIST_PASS] = {op_pass, 1},
    [QX_LIST_CLIP] = {op_clip, 4},
    [QX_LIST_DRAW] = {op_draw, QX_DRAW_TEXTURES},
    [QX_LIST_SHOW] = {op_show, 1},
    [QX_LIST_LOOKUP] = {op_lookup, 3},
    [QX_LIST_COLOURS] = {op_colours, 2},
};

bool accel_open(
    const AccelDriver *const d,
    const PciFunction *const card,
    const uint16_t w,
    const uint16_t h,
    const uint8_t flags
)
{
    AccelCard c = {};

    accel_close();

    if (!d->open(card, w, h, &c))
        return false;

    p.d = d;
    p.card = c;
    p.w = w;
    p.h = h;
    p.vsync = flags & QX_SCREEN_VSYNC;
    p.discard = flags & QX_SCREEN_DISCARD;
    p.screen = p.aimed = NONE;
    p.colourings = 1;

    uint8_t *const cells = zeroed(owed_bytes(w, h));

    if (!cells) {
        accel_close();
        return false;
    }

    owed_open(&p.owed, w, h, cells);
    return true;
}

void accel_close(void)
{
    if (!p.d)
        return;

    flushed();
    p.d->close();
    walked(p.textures.root, LEVELS, discarded, true);
    walked(p.buffers.root, LEVELS, buffer_discarded, true);
    walked(p.pipelines.root, LEVELS, pmem_free, true);
    pmem_free(p.scratch);
    pmem_free(p.memo);
    pmem_free(p.lookups);
    pmem_free(p.owed.cells);
    memset(&p, 0, sizeof p);
}

bool accel_play(const uint32_t *const list, const uint32_t words)
{
    QxListEntry e;
    uint32_t at = 0;

    if (!p.d)
        return false;

    p.plays++;
    p.shown = false;

    while (qx_list_next(list, words, &at, &e) && e.op != QX_LIST_END)
        if (e.op < sizeof OPS / sizeof *OPS && OPS[e.op].run && e.args >= OPS[e.op].args)
            OPS[e.op].run(&e);

    flushed();
    return p.shown;
}

void accel_read(
    const uint32_t texture,
    const int32_t x,
    const int32_t y,
    const int32_t w,
    const int32_t h,
    uint8_t *const out
)
{
    const Texture *const t = p.d ? id_get(&p.textures, texture) : nullptr;

    if (!t || t->depth || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > t->w || y + h > t->h)
        return;

    if (!t->ahead && !t->texels) {
        memset(out, 0, (size_t)w * (uint32_t)h * RGBA);
        return;
    }

    if (!t->ahead) {
        const uint16_t *const from = t->texels + (size_t)y * t->w + x;

        if (t->index)
            texels_to_indices(out, from, t->w, (uint32_t)w, (uint32_t)h);
        else
            texels_to_rgba(out, from, t->w, (uint32_t)w, (uint32_t)h);

        return;
    }

    touched(t);
    flushed();
    p.d->read(t->target, (AccelRect){x, y, w, h}, out);

    if (t->index && !as_indices(t, out, (uint32_t)w * (uint32_t)h))
        memset(out, 0, (size_t)w * (uint32_t)h * RGBA);
}

float accel_hz(void) { return p.d ? (float)p.card.millihz / MILLI : 0; }
