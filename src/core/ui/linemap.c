/* The line map: each editor line's record in the program store.
 *
 * # How it works
 * A block of uint32_t: text line i's record's offset, uimn.text.all of them, rising. An include's
 * records (LF_INC) and the END before a module's (LF_TOP) are no line's.
 *
 * lmap_init takes the block from the heap (main, after the store's, before the symbols').
 * lmap_build rebuilds the map from the store; growing it empties the heap first (symb_clear).
 *
 * # asm structure (retired/asm32/ui/lmap.asm)
 * | asm | here | |
 * |---|---|---|
 * | lm_init, lm_build | lmap_init, lmap_build | MIRROR |
 * | lm_off | lmap_off | MIRROR |
 * | lm_of | lmap_of | MIRROR; D1 |
 * | HLMAP | HLMAP (mem/alloc.h) | MOVED |
 * | LMINIT | LMINIT (static) | MIRROR |
 *
 * - D1. A flag result is a bool, true the success; the line is returned through a pointer.
 */
#include "ui/linemap.h"
#include "session.h"
#include "io/repl.h"
#include "mem/alloc.h"
#include "mem/program.h"
#include "mem/symbols.h"

enum { LMINIT = 4096 * 4 }; /* the map's first bytes */

static Le32 *map(Session *const S) { return (Le32 *)at(allo_base(&S->allo, HLMAP)); }

void lmap_init(Session *const S) { allo_new(&S->allo, LMINIT, nullptr); }

void lmap_build(Session *const S)
{
    uimn.text.gen++; /* the text made again */
    uint32_t n = 0;

    for (uint32_t rec = PROGBASE; le_get32(&prog_line(&S->prog, rec)->len);

         rec += le_get32(&prog_line(&S->prog, rec)->len)) {
        if (prog_line(&S->prog, rec)->flags & (LF_INC | LF_TOP))
            continue;

        const uint32_t need = (n + 1) * sizeof(uint32_t);

        if (need > allo_cap(&S->allo, HLMAP)) {
            session_clear(S); /* it grows: the heap emptied first */
            if (!allo_grow(&S->allo, HLMAP, need))
                repl_error(S, E_OM);
        }

        map(S)[n++] = le_mk32(rec);
    }

    uimn.text.all = n;
}

uint32_t lmap_off(Session *const S, const uint32_t line)
{
    return line < uimn.text.all ? le_get32(&map(S)[line]) : S->prog.end;
}

bool lmap_of(Session *const S, const uint32_t of, uint32_t *const line)
{
    const Le32 *const m = map(S);
    const uint32_t rec = prog_origin(&S->prog, of);
    uint32_t lo = 0, hi = uimn.text.all; /* [lo, hi): the last <= rec in it */
    if (!hi || rec < le_get32(&m[0]))
        return false;
    while (lo + 1 < hi) {
        const uint32_t mid = (lo + hi) / 2;

        if (rec < le_get32(&m[mid]))
            hi = mid;
        else
            lo = mid;
    }

    *line = lo;
    return true;
}
