/* A triangle cut to a card's reach, then at a texture's tiles and a wrap's periods (cut.h). */
#include "plat/dos32/accel/cut.h"

enum { S, T, X, Y, STEPS = 4, CHANNEL = 255, BYTE = 8 };

/* A corner as it goes across the screen, linearly: s and t times q. */
typedef struct {
    float x, y, z, q, s, t;
    float colour[4];
} Corner;

typedef struct {
    Corner c[CUT_CORNERS];
    uint32_t n;
} Poly;

typedef struct {
    const CutGrid *g;
    CutPiece *piece;
    void *ctx;
} Cut;

/* The whole number at most f; DOS's C has no libm. */
static int32_t floored(const float f)
{
    const int32_t i = (int32_t)f;
    return (float)i > f ? i - 1 : i;
}

static Corner corner(const AccelVertex *const v)
{
    Corner c = {v->x, v->y, v->z, v->q, v->s * v->q, v->t * v->q, {}};

    for (uint32_t i = 0; i < 4; i++)
        c.colour[i] = (float)(v->colour >> (BYTE * i) & CHANNEL);

    return c;
}

static AccelVertex vertex(const Corner *const c)
{
    AccelVertex v = {c->x, c->y, c->z, c->q, c->s / c->q, c->t / c->q, 0};

    for (uint32_t i = 0; i < 4; i++) {
        const float f = c->colour[i] + 0.5f;
        const uint32_t byte = f <= 0 ? 0 : f >= CHANNEL ? CHANNEL : (uint32_t)f;
        v.colour |= byte << (BYTE * i);
    }

    return v;
}

static Corner between(const Corner *const a, const Corner *const b, const float f)
{
    Corner c = {
        a->x + (b->x - a->x) * f,
        a->y + (b->y - a->y) * f,
        a->z + (b->z - a->z) * f,
        a->q + (b->q - a->q) * f,
        a->s + (b->s - a->s) * f,
        a->t + (b->t - a->t) * f,
        {},
    };

    for (uint32_t i = 0; i < 4; i++)
        c.colour[i] = a->colour[i] + (b->colour[i] - a->colour[i]) * f;

    return c;
}

static float texel(const Corner *const c, const uint32_t axis)
{
    return (axis == S ? c->s : c->t) / c->q;
}

/* How far c is on the kept side of axis's line at: at least at when above, else at most; texels
   along S and T, pixels along X and Y. */
static float side(const Corner *const c, const uint32_t axis, const float at, const bool above)
{
    const float d = axis == S   ? c->s - at * c->q
                    : axis == T ? c->t - at * c->q
                    : axis == X ? c->x - at
                                : c->y - at;
    return above ? d : -d;
}

/* in's part on the kept side of axis's line at into out. */
static void clipped(
    const Poly *const in,
    Poly *const out,
    const uint32_t axis,
    const float at,
    const bool above
)
{
    out->n = 0;

    for (uint32_t i = 0; i < in->n; i++) {
        const Corner *const a = &in->c[i], *const b = &in->c[i + 1 < in->n ? i + 1 : 0];
        const float da = side(a, axis, at, above), db = side(b, axis, at, above);

        if (da >= 0 && out->n < CUT_CORNERS)
            out->c[out->n++] = *a;

        if ((da >= 0) == (db >= 0) || out->n == CUT_CORNERS)
            continue;

        Corner c = between(a, b, da / (da - db));

        /* on the line itself: past a card's reach by a rounding, a corner wraps round */
        if (axis == X)
            c.x = at;
        else if (axis == Y)
            c.y = at;

        out->c[out->n++] = c;
    }
}

/* p's texels along axis moved by -by. */
static void moved(Poly *const p, const uint32_t axis, const float by)
{
    for (uint32_t i = 0; i < p->n; i++) {
        Corner *const c = &p->c[i];

        if (axis == S)
            c->s -= by * c->q;
        else
            c->t -= by * c->q;
    }
}

static void emitted(
    const Cut *const c,
    const Poly *const p,
    const uint32_t column,
    const uint32_t row
)
{
    AccelVertex v[CUT_CORNERS];

    for (uint32_t i = 0; i < p->n; i++)
        v[i] = vertex(&p->c[i]);

    c->piece(c->ctx, column, row, v, p->n);
}

/* p's pieces from step on: s's periods, t's, s's tiles, then t's; column and row, its tile's so
   far. */
static void stepped(
    const Cut *const c,
    const Poly *const p,
    const uint32_t step,
    const uint32_t column,
    const uint32_t row
)
{
    if (p->n < 3)
        return;

    if (step == STEPS) {
        emitted(c, p, column, row);
        return;
    }

    const CutGrid *const g = c->g;
    const uint32_t axis = step % 2;
    const bool tiles = step >= 2, wraps = axis == S ? g->wrap_s : g->wrap_t;

    if (!tiles && !wraps) {
        stepped(c, p, step + 1, column, row);
        return;
    }

    const float origin = tiles ? 0 : (float)(axis == S ? g->wrap.x : g->wrap.y);
    const float size =
        (float)(tiles ? (axis == S ? g->tile_w : g->tile_h) : (axis == S ? g->wrap.w : g->wrap.h));
    const int32_t cells = tiles ? (axis == S ? g->across : g->down) : 0;

    float lo = texel(&p->c[0], axis), hi = lo;

    for (uint32_t i = 1; i < p->n; i++) {
        const float f = texel(&p->c[i], axis);
        lo = f < lo ? f : lo;
        hi = f > hi ? f : hi;
    }

    int32_t first = floored((lo - origin) / size);
    int32_t last = -floored((origin - hi) / size) - 1;

    last = last < first ? first : last;

    /* past the edge tiles, the card holds their edges */
    if (tiles) {
        first = first < 0 ? 0 : first >= cells ? cells - 1 : first;
        last = last < 0 ? 0 : last >= cells ? cells - 1 : last;
    }

    for (int32_t k = first; k <= last; k++) {
        const float at = origin + (float)k * size;

        Poly low, cell;

        low = *p;

        if (k > first)
            clipped(p, &low, axis, at, true);

        cell = low;

        if (k < last)
            clipped(&low, &cell, axis, at + size, false);

        moved(&cell, axis, (float)k * size);

        const uint32_t u = (uint32_t)k;
        stepped(c, &cell, step + 1, tiles && axis == S ? u : column, tiles && axis == T ? u : row);
    }
}

/* Whether v's texels along axis lie from `from` to from + size: in one period, a wrap's none to cut.
   Its corners' bound the triangle's, in perspective too. */
static bool within(const AccelVertex v[3], const uint32_t axis, const float from, const float size)
{
    for (uint32_t i = 0; i < 3; i++) {
        const float f = axis == S ? v[i].s : v[i].t;

        if (f < from || f > from + size)
            return false;
    }

    return true;
}

/* Float f's bits as an int in f's order, -0 as 0: compared off the FPU, as a P5's float compare
   takes 10 cycles. A NaN lies past every number. */
static int32_t ordered(const float f)
{
    uint32_t b;

    __builtin_memcpy(&b, &f, sizeof b);

    const int32_t sign = (int32_t)b >> 31;

    return (int32_t)((b & 0x7FFFFFFF) ^ (uint32_t)sign) - sign;
}

bool cut_inside(const AccelRect *const band, const AccelVertex *const v, const uint32_t n)
{
    if (!band->w)
        return true;

    const int32_t x0 = ordered((float)band->x), y0 = ordered((float)band->y);
    const int32_t x1 = ordered((float)(band->x + band->w));
    const int32_t y1 = ordered((float)(band->y + band->h));

    for (uint32_t i = 0; i < n; i++) {
        const int32_t x = ordered(v[i].x), y = ordered(v[i].y);

        if (x < x0 || x > x1 || y < y0 || y > y1)
            return false;
    }

    return true;
}

/* Triangle v's part within g's band, cut by x and y, on as triangles. */
static void banded(
    const CutGrid *const g,
    const AccelVertex v[3],
    CutPiece *const piece,
    void *const ctx
)
{
    const AccelRect *const b = &g->band;
    const float from[] = {(float)b->x, (float)b->y};
    const float to[] = {(float)(b->x + b->w), (float)(b->y + b->h)};
    Poly p = {{corner(&v[0]), corner(&v[1]), corner(&v[2])}, 3}, q;

    for (uint32_t axis = X; axis <= Y; axis++) {
        clipped(&p, &q, axis, from[axis - X], true);
        clipped(&q, &p, axis, to[axis - X], false);
    }

    /* its corners on the band's edges, a rounding past them is not cut again */
    CutGrid within = *g;

    within.band.w = 0;

    for (uint32_t i = 1; i + 1 < p.n; i++) {
        const AccelVertex t[3] = {vertex(&p.c[0]), vertex(&p.c[i]), vertex(&p.c[i + 1])};

        cut_triangle(&within, t, piece, ctx);
    }
}

void cut_triangle(
    const CutGrid *const g,
    const AccelVertex v[3],
    CutPiece *const piece,
    void *const ctx
)
{
    if (!cut_inside(&g->band, v, 3)) {
        banded(g, v, piece, ctx);
        return;
    }

    const bool wrap_s = g->wrap_s && !within(v, S, (float)g->wrap.x, (float)g->wrap.w);
    const bool wrap_t = g->wrap_t && !within(v, T, (float)g->wrap.y, (float)g->wrap.h);

    if (!wrap_s && !wrap_t && g->across == 1 && g->down == 1) {
        piece(ctx, 0, 0, v, 3);
        return;
    }

    CutGrid k = *g;

    k.wrap_s = wrap_s;
    k.wrap_t = wrap_t;

    const Cut c = {&k, piece, ctx};

    const Poly p = {{corner(&v[0]), corner(&v[1]), corner(&v[2])}, 3};

    stepped(&c, &p, 0, 0, 0);
}

/* The seams along one axis a span of texels a to b crosses, b under a when flipped, drawn at
   pixels pa to pb: each tile's piece, k its tile, from texels sa to sb at pixels xa to xb. Past
   the edge tiles, the card holds their edges. */
typedef struct {
    int32_t first, last;
    float a, b, pa, pb, size;
} Seams;

static Seams seams_of(const float a, const float b, const float pa, const float pb,
                      const uint16_t size, const uint16_t cells)
{
    const float lo = a < b ? a : b, hi = a < b ? b : a;
    int32_t first = floored(lo / size), last = -floored(-hi / size) - 1;

    first = first < 0 ? 0 : first >= cells ? cells - 1 : first;
    last = last < first ? first : last >= cells ? cells - 1 : last;
    return (Seams){first, last, a, b, pa, pb, size};
}

/* Tile k's piece: its texels from *s0 to *s1, at pixels *p0 to *p1, in the span's direction. */
static void seam_piece(const Seams *const m, const int32_t k, float *const s0, float *const s1,
                       float *const p0, float *const p1)
{
    const bool up = m->a <= m->b;
    const float lo = k > m->first ? (float)k * m->size : (up ? m->a : m->b);
    const float hi = k < m->last ? (float)(k + 1) * m->size : (up ? m->b : m->a);
    const float from = up ? lo : hi, to = up ? hi : lo;
    const float per = m->b != m->a ? (m->pb - m->pa) / (m->b - m->a) : 0;

    *s0 = from - (float)k * m->size;
    *s1 = to - (float)k * m->size;
    *p0 = m->b != m->a ? m->pa + (from - m->a) * per : m->pa;
    *p1 = m->b != m->a ? m->pa + (to - m->a) * per : m->pb;
}

bool cut_rect(const CutGrid *const g, const AccelVertex v[4], CutPiece *const piece, void *const ctx)
{
    if (g->wrap_s || g->wrap_t || !cut_inside(&g->band, v, 4))
        return false;

    float x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;

    for (uint32_t i = 0; i < 4; i++) {
        if (v[i].q != 1 || v[i].z != v[0].z || v[i].colour != v[0].colour)
            return false;

        x0 = v[i].x < x0 ? v[i].x : x0;
        x1 = v[i].x > x1 ? v[i].x : x1;
        y0 = v[i].y < y0 ? v[i].y : y0;
        y1 = v[i].y > y1 ? v[i].y : y1;
    }

    /* each corner one of the four, by its right and bottom bits */
    const AccelVertex *at[4] = {};

    for (uint32_t i = 0; i < 4; i++) {
        const bool right = v[i].x == x1, bottom = v[i].y == y1;

        if ((!right && v[i].x != x0) || (!bottom && v[i].y != y0) || at[right | bottom << 1])
            return false;

        at[right | bottom << 1] = &v[i];
    }

    /* s along x alone, t along y alone */
    if (at[0]->s != at[2]->s || at[1]->s != at[3]->s || at[0]->t != at[1]->t ||
        at[2]->t != at[3]->t)
        return false;

    const Seams across = seams_of(at[0]->s, at[1]->s, x0, x1, g->tile_w, g->across);
    const Seams down = seams_of(at[0]->t, at[2]->t, y0, y1, g->tile_h, g->down);
    /* the pieces turn as v does */
    const float turn = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);

    for (int32_t row = down.first; row <= down.last; row++)
        for (int32_t column = across.first; column <= across.last; column++) {
            float sa, sb, xa, xb, ta, tb, ya, yb;

            seam_piece(&across, column, &sa, &sb, &xa, &xb);
            seam_piece(&down, row, &ta, &tb, &ya, &yb);

            const AccelVertex c = v[0];
            AccelVertex q[4] = {c, c, c, c};

            q[0].x = q[3].x = xa, q[1].x = q[2].x = xb;
            q[0].y = q[1].y = ya, q[2].y = q[3].y = yb;
            q[0].s = q[3].s = sa, q[1].s = q[2].s = sb;
            q[0].t = q[1].t = ta, q[2].t = q[3].t = tb;

            const float own = (xb - xa) * (yb - ya);

            if ((own > 0) != (turn > 0)) {
                const AccelVertex k = q[1];
                q[1] = q[3];
                q[3] = k;
            }

            piece(ctx, (uint32_t)column, (uint32_t)row, q, 4);
        }

    return true;
}
