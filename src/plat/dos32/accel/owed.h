/* The screen's next frame, after a show, by cells: what of it is still owed the shown frame's
 * pixels, carried only where a draw needs them.
 *
 * # How it works
 * The screen is OWED_CELL pixels square cells, each owed, drawn or to carry, an owed cell's
 * pixels written so far a bit each. A show owes every cell. Draws that together write every pixel
 * of a cell make it drawn, never carried; one that reads pixels of a cell not written marks it to
 * carry, before it is drawn. owed_carried hands the pixels to carry as rectangles, a run of a row
 * of cells or of a cell's row of pixels each, those written left out, and makes them drawn.
 */
#ifndef PLAT_DOS32_ACCEL_OWED_H
#define PLAT_DOS32_ACCEL_OWED_H
#include "plat/dos32/accel/driver.h"

enum { OWED_CELL = 8 };

typedef struct owed_t {
    uint8_t *cells;        /* across by down, a row across; then each row's owed or to carry; then
                              each cell's pixels written, a bit each */
    uint8_t *written;      /* those last: OWED_CELL bytes a cell, a row of its pixels each */
    uint16_t across, down; /* the screen's cells */
    uint16_t w, h;         /* the screen's pixels */
    uint32_t n;            /* the cells owed or to carry */
    uint32_t carry;        /* the cells to carry */
} owed_t;

/* The bytes cells takes for a w by h screen: the cells, then a count a row. */
uint32_t
owed_bytes(uint16_t w, uint16_t h);
/* o for a w by h screen, cells its owed_bytes, nothing owed. */
void
owed_open(owed_t *o, uint16_t w, uint16_t h, uint8_t *cells);
/* Every cell owed: the screen shown. */
void
owed_shown(owed_t *o);
/* No cell owed: the screen drawn over, or cleared. */
void
owed_none(owed_t *o);
/* r's pixels written, every one: the cells they fill drawn. */
void
owed_written(owed_t *o, AccelRect r);
/* r's pixels read: the owed cells it reaches with pixels not written marked to carry. */
void
owed_read(owed_t *o, AccelRect r);
/* Up to most rectangles of the pixels to carry into out, those written left out, those cells drawn
   once all are: the count, 0 none left. */
uint32_t
owed_carried(owed_t *o, AccelRect *out, uint32_t most);
#endif
