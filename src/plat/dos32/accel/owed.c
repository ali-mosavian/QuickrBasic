/* The screen's next frame owed the shown one's pixels, by cells (owed.h). */
#include "plat/dos32/accel/owed.h"
#include <stddef.h>
#include <string.h>

enum : uint8_t { DRAWN, OWED, CARRY };

static_assert(OWED_CELL == 8, "a row of a cell's pixels a bit each of a byte");

/* A span of cells, first to last but one: none, first not under last. */
typedef struct span_t {
    int32_t first, last;
} span_t;

/* A rectangle's pixels on the screen, x0 to x1 but one across, y0 to y1 but one down. */
typedef struct box_t {
    int32_t x0, y0, x1, y1;
} box_t;

/* Of a cell, the pixels a box holds: rows r0 to r1 but one, cols' columns. */
typedef struct part_t {
    int32_t r0, r1;
    uint8_t cols;
} part_t;

static uint16_t
cells_of(const uint16_t pixels)
{
    return (uint16_t) ((pixels + OWED_CELL - 1) / OWED_CELL);
}

static uint32_t
cells_in(const owed_t *const o)
{
    return (uint32_t) o->across * o->down;
}

/* Row y's cells owed or to carry. */
static uint8_t *
row_n(const owed_t *const o, const uint32_t y)
{
    return o->cells + cells_in(o) + y;
}

/* Columns a to b but one of a cell's row. */
static uint8_t
cols(const int32_t a, const int32_t b)
{
    return (uint8_t) (((1u << (b - a)) - 1u) << a);
}

/* r on the screen. */
static box_t
box_of(const owed_t *const o, const AccelRect r)
{
    return (box_t) {
        r.x > 0 ? r.x : 0,
        r.y > 0 ? r.y : 0,
        r.x + r.w < o->w ? r.x + r.w : o->w,
        r.y + r.h < o->h ? r.y + r.h : o->h,
    };
}

/* The cells pixels from a to b but one reach. */
static span_t
span_of(const int32_t a, const int32_t b)
{
    return a < b ? (span_t) { a / OWED_CELL, (b + OWED_CELL - 1) / OWED_CELL } : (span_t) { 0, 0 };
}

/* Of cell cx, cy, the pixels b holds. */
static part_t
part_of(const box_t b, const int32_t cx, const int32_t cy)
{
    const int32_t left = cx * OWED_CELL, top = cy * OWED_CELL;
    const int32_t c0 = b.x0 > left ? b.x0 - left : 0, r0 = b.y0 > top ? b.y0 - top : 0;
    const int32_t c1 = b.x1 < left + OWED_CELL ? b.x1 - left : OWED_CELL;
    const int32_t r1 = b.y1 < top + OWED_CELL ? b.y1 - top : OWED_CELL;

    return (part_t) { r0, r1, cols(c0, c1) };
}

/* Cell i's pixels written: OWED_CELL bytes, a row each. */
static uint8_t *
written_of(const owed_t *const o, const uint32_t i)
{
    return o->written + (size_t) i * OWED_CELL;
}

/* Whether any of cell i's pixels are written. */
static bool
any_written(const owed_t *const o, const uint32_t i)
{
    uint32_t half[2];

    memcpy(half, written_of(o, i), sizeof half);
    return half[0] | half[1];
}

/* Cell cx, cy's pixels on the screen, all of them: its rows', *rows of them. */
static uint8_t
on_screen(const owed_t *const o, const int32_t cx, const int32_t cy, int32_t *const rows)
{
    const int32_t across = o->w - cx * OWED_CELL, down = o->h - cy * OWED_CELL;

    *rows = down < OWED_CELL ? down : OWED_CELL;
    return cols(0, across < OWED_CELL ? across : OWED_CELL);
}

/* Whether cell i, cx, cy, has all its pixels on the screen written. */
static bool
filled(const owed_t *const o, const uint32_t i, const int32_t cx, const int32_t cy)
{
    int32_t        rows;
    const uint8_t  all = on_screen(o, cx, cy, &rows);
    const uint8_t *w   = written_of(o, i);

    for (int32_t r = 0; r < rows; r++)
        if ((w[r] & all) != all)
            return false;

    return true;
}

uint32_t
owed_bytes(const uint16_t w, const uint16_t h)
{
    const uint32_t cells = (uint32_t) cells_of(w) * cells_of(h);

    return cells + cells_of(h) + cells * OWED_CELL;
}

void
owed_open(owed_t *const o, const uint16_t w, const uint16_t h, uint8_t *const cells)
{
    const uint16_t across = cells_of(w), down = cells_of(h);

    *o = (owed_t) { cells, cells + (uint32_t) across * down + down, across, down, w, h, 0, 0 };
    memset(cells, 0, owed_bytes(w, h));
}

void
owed_shown(owed_t *const o)
{
    memset(o->cells, OWED, cells_in(o));
    memset(row_n(o, 0), (int) o->across, o->down);
    memset(o->written, 0, (size_t) cells_in(o) * OWED_CELL);
    o->n     = cells_in(o);
    o->carry = 0;
}

void
owed_none(owed_t *const o)
{
    if (o->n)
        memset(o->cells, 0, owed_bytes(o->w, o->h));

    o->n = o->carry = 0;
}

/* Cell i, of row y, drawn. */
static void
drawn(owed_t *const o, const uint32_t i, const uint32_t y)
{
    o->carry -= o->cells[i] == CARRY;
    o->cells[i] = DRAWN;
    o->n--;
    (*row_n(o, y))--;
}

/* Of row y's cells, those from x to x1 but one drawn, each written whole. */
static void
row_drawn(owed_t *const o, const uint32_t y, const int32_t x0, const int32_t x1)
{
    uint8_t *const row   = o->cells + (size_t) y * o->across;
    uint32_t       drawn = 0, carried = 0;

    for (int32_t x = x0; x < x1; x++) {
        drawn += row[x] != DRAWN;
        carried += row[x] == CARRY;
    }

    memset(row + x0, DRAWN, (size_t) (x1 - x0));
    o->n -= drawn;
    o->carry -= carried;
    *row_n(o, y) -= (uint8_t) drawn;
}

/* Cell x, y's pixels written: columns c0 to c1 but one of rows r0 to r1 but one. */
static void
cell_written(owed_t *const o, const int32_t x, const int32_t y, const int32_t c0, const int32_t c1,
             const int32_t r0, const int32_t r1)
{
    const uint32_t i = (uint32_t) y * o->across + (uint32_t) x;

    if (o->cells[i] == DRAWN)
        return;

    uint8_t *const w    = written_of(o, i);
    const uint8_t  some = cols(c0, c1);

    for (int32_t k = r0; k < r1; k++)
        w[k] |= some;

    if (filled(o, i, x, y))
        drawn(o, i, (uint32_t) y);
}

void
owed_written(owed_t *const o, const AccelRect r)
{
    const box_t  b      = box_of(o, r);
    const span_t across = span_of(b.x0, b.x1);
    const span_t down   = span_of(b.y0, b.y1);
    /* the columns of cells held whole across, to the screen's edge too */
    const int32_t xa = (b.x0 + OWED_CELL - 1) / OWED_CELL;
    const int32_t xb = b.x1 == o->w ? o->across : b.x1 / OWED_CELL;

    for (int32_t y = down.first; y < down.last && o->n; y++) {
        const int32_t top  = y * OWED_CELL;
        const int32_t r0   = b.y0 > top ? b.y0 - top : 0;
        const int32_t r1   = b.y1 < top + OWED_CELL ? b.y1 - top : OWED_CELL;
        const bool    tall = !r0 && (r1 == OWED_CELL || b.y1 == o->h);

        if (!*row_n(o, (uint32_t) y))
            continue;

        /* a large draw's cells are most of them whole: drawn a row's run at once */
        if (tall && xa < xb) {
            row_drawn(o, (uint32_t) y, xa, xb);

            for (int32_t x = across.first; x < xa; x++)
                cell_written(o, x, y, b.x0 - x * OWED_CELL, OWED_CELL, r0, r1);

            for (int32_t x = xb; x < across.last; x++)
                cell_written(o, x, y, 0, b.x1 - x * OWED_CELL, r0, r1);

            continue;
        }

        for (int32_t x = across.first; x < across.last; x++) {
            const int32_t left = x * OWED_CELL;
            const int32_t c0   = b.x0 > left ? b.x0 - left : 0;
            const int32_t c1   = b.x1 < left + OWED_CELL ? b.x1 - left : OWED_CELL;

            cell_written(o, x, y, c0, c1, r0, r1);
        }
    }
}

void
owed_read(owed_t *const o, const AccelRect r)
{
    const box_t  b      = box_of(o, r);
    const span_t across = span_of(b.x0, b.x1);
    const span_t down   = span_of(b.y0, b.y1);

    for (int32_t y = down.first; y < down.last && o->n; y++) {
        const uint32_t       row   = (uint32_t) y * o->across;
        const uint8_t *const count = row_n(o, (uint32_t) y);

        for (int32_t x = across.first; x < across.last && *count; x++) {
            const uint32_t i = row + (uint32_t) x;

            if (o->cells[i] != OWED)
                continue;

            const part_t         p = part_of(b, x, y);
            const uint8_t *const w = written_of(o, i);
            uint8_t              unwritten = 0;

            for (int32_t row = p.r0; row < p.r1; row++)
                unwritten |= p.cols & ~w[row];

            if (!unwritten)
                continue;

            o->cells[i] = CARRY;
            o->carry++;
        }
    }
}

/* Of cell cx, cy, drawn in part, up to most runs of a row of its pixels not written into out, those
   then written: the count. */
static uint32_t
pixels_carried(owed_t *const o, const int32_t cx, const int32_t cy, AccelRect *const out,
               const uint32_t most)
{
    const uint32_t i = (uint32_t) cy * o->across + (uint32_t) cx;
    uint8_t *const w = written_of(o, i);
    int32_t        rows;
    const uint8_t  all = on_screen(o, cx, cy, &rows);
    uint32_t       n   = 0;

    for (int32_t row = 0; row < rows && n < most; row++)
        for (uint32_t bits = all & (uint8_t) ~w[row]; bits && n < most;) {
            const int32_t a = __builtin_ctz(bits);
            int32_t       e = a;

            while (bits >> e & 1u)
                e++;

            out[n++] = (AccelRect) { cx * OWED_CELL + a, cy * OWED_CELL + row, e - a, 1 };
            w[row] |= cols(a, e);
            bits &= ~(uint32_t) cols(a, e);
        }

    if (filled(o, i, cx, cy))
        drawn(o, i, (uint32_t) cy);

    return n;
}

uint32_t
owed_carried(owed_t *const o, AccelRect *const out, const uint32_t most)
{
    uint32_t n = 0;

    for (uint32_t y = 0; y < o->down && n < most && o->carry; y++)
        for (uint32_t x = 0; x < o->across && n < most && *row_n(o, y);) {
            const uint32_t i = y * o->across + x;

            if (o->cells[i] != CARRY) {
                x++;
                continue;
            }

            if (any_written(o, i)) {
                n += pixels_carried(o, (int32_t) x, (int32_t) y, out + n, most - n);
                x += o->cells[i] == DRAWN;
                continue;
            }

            const uint32_t first = x;

            /* a run of cells none of whose pixels are written, one rectangle */
            for (uint32_t j = i; x < o->across && o->cells[j] == CARRY && !any_written(o, j); x++, j++)
                drawn(o, j, y);

            const int32_t left = (int32_t) (first * OWED_CELL), top = (int32_t) (y * OWED_CELL);
            const int32_t right  = (int32_t) (x * OWED_CELL) < o->w ? (int32_t) (x * OWED_CELL) : o->w;
            const int32_t bottom = top + OWED_CELL < o->h ? top + OWED_CELL : o->h;

            out[n++] = (AccelRect) { left, top, right - left, bottom - top };
        }

    return n;
}
