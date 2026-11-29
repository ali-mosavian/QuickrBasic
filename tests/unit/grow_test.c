/* Buffers that grow on demand: util/heap, and the session's past their first bytes. */
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "boot.h"
#include "mem/table.h"
#include "qr/qrt.h"
#include "plat/pmem.h"
#include "session.h"
#include "ui/linemap.h"
#include "unit.h"
#include "util/heap.h"

/* In place into the free bytes after it, its bytes kept; no room, kept; freed bytes taken again. */
TEST(heap_grows_in_place_moves_and_reuses)
{
    static alignas(max_align_t) uint8_t mem[4096];
    Heap h;
    heap_init(&h);
    heap_add(&h, mem, sizeof mem);
    uint8_t *const a = heap_bottom(&h, 100);
    CHECK(a > mem && a < mem + 64); /* the bottom, past its header */
    memset(a, 7, 100);
    CHECK(heap_resize(&h, a, 1000) == a); /* the rest is free */
    uint8_t *const b = heap_resize(&h, nullptr, 100);
    CHECK(b && b > a + 1000);
    CHECK(!heap_resize(&h, a, 4000));                /* no room anywhere */
    CHECK(a[0] == 7 && heap_resize(&h, a, 50) == a); /* kept, and smaller in place */
    heap_free(&h, b);
    CHECK(heap_resize(&h, a, 4000) == a); /* b's bytes free again */
}

/* A shadow block takes the arena's bytes a plain block of its size takes, zeroed however dirty
   they were, and keeps its own bytes out of the arena. Without the reservation an interpreter's
   buffer moved every DOS address after it and FRE with them. */
TEST(heap_shadow_reserves_what_a_plain_block_takes)
{
    static alignas(max_align_t) uint8_t plain_mem[8192], shadow_mem[8192], own_mem[8192];
    Heap plain, shadow, own;
    memset(shadow_mem, 0x55, sizeof shadow_mem); /* dirty: blocks freed before */
    heap_init(&plain);
    heap_init(&shadow);
    heap_init(&own);
    heap_add(&plain, plain_mem, sizeof plain_mem);
    heap_add(&shadow, shadow_mem, sizeof shadow_mem);
    heap_add(&own, own_mem, sizeof own_mem);

    uint8_t *const a = heap_resize(&plain, nullptr, 300);
    uint8_t *const b = heap_shadow_resize(&own, &shadow, nullptr, 300);
    CHECK(b >= own_mem && b < own_mem + sizeof own_mem); /* its bytes the interpreter's */
    memset(b, 0xAA, 300);
    const size_t at_a = (size_t)(a - plain_mem);
    for (size_t i = 0; i < 300; i++)
        CHECK(shadow_mem[at_a + i] == 0); /* the reservation: where a is, and zero */
    CHECK(heap_left(&plain, nullptr) == heap_left(&shadow, nullptr));

    uint8_t *const a2 = heap_resize(&plain, a, 2000), *const b2 = heap_shadow_resize(&own, &shadow, b, 2000);
    CHECK(b2[0] == 0xAA && b2[299] == 0xAA); /* kept */
    CHECK(heap_left(&plain, nullptr) == heap_left(&shadow, nullptr));
    CHECK((size_t)((uint8_t *)heap_resize(&plain, nullptr, 64) - plain_mem) ==
          (size_t)((uint8_t *)heap_resize(&shadow, nullptr, 64) - shadow_mem)); /* the next DOS block */
    heap_free(&plain, a2);
    heap_shadow_free(&own, &shadow, b2);
    CHECK(heap_left(&plain, nullptr) == heap_left(&shadow, nullptr));
}

/* Table t grown from ROWS to MORE rows, in place in a fresh pmem: are its second array's first
   rows kept? */
static bool table_spreads(Fault *const f)
{
    enum : uint32_t { ROWS = 8192, MORE = ROWS + ROWS / 2 };
    Allo al = {.fault = f};
    Table t = {.narr = 2, .size = {4, 4}, .max = MORE};

    if (!pmem_init())
        return false;

    void *const after = pmem_priv_resize(nullptr, ROWS * 8); /* blocks go downwards: t's under it */
    tabl_new(&al, &t, ROWS);
    pmem_priv_free(after);
    const Addr base = t.base;
    ((uint32_t *)at(t.at[1]))[0] = 11;
    ((uint32_t *)at(t.at[1]))[1] = 12;

    if (!tabl_room(&t, MORE) || t.base != base) /* in place: the heap's next bytes free */
        return false;

    for (uint32_t i = 0; i < MORE; i++)
        ((uint32_t *)at(t.at[0]))[i] = i;

    return ((uint32_t *)at(t.at[1]))[0] == 11 && ((uint32_t *)at(t.at[1]))[1] == 12;
}

/* A table grown in place spreads its arrays to the new size, as a moved one does. Its owner was
   told only of a move: the second array stayed where the first now ran, and 5000 variables'
   names crashed the compiler. In a child process: a fresh pmem, no other test's holes. */
TEST(table_grown_in_place_spreads_its_arrays)
{
    fflush(stdout);
    const pid_t pid = fork();

    if (!pid)
        _exit(table_spreads(&S->fault) ? 0 : 1);

    int status = 0;
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

/* Regions in the order added: a block goes to the first with room, at its top; the bottom's
   block grows into the room after it and no further, and says how much there is. */
TEST(heap_regions_low_and_high)
{
    static alignas(max_align_t) uint8_t first[600], second[8192];
    Heap h;
    heap_init(&h);
    heap_add(&h, first, sizeof first);
    heap_add(&h, second, sizeof second);
    uint8_t *const low = heap_bottom(&h, 1000); /* the largest room's bottom */
    CHECK(low > second && low < second + 64);
    uint8_t *const c = heap_resize(&h, nullptr, 500);
    CHECK(c > first && c + 500 <= first + sizeof first); /* the first region's */
    uint8_t *const d = heap_resize(&h, nullptr, 500);
    CHECK(
        d > low + 1000 && d + 500 <= second + sizeof second && d + 564 > second + sizeof second
    ); /* its top */
    const size_t room = heap_after(&h, low);
    CHECK(room > 6000 && room < 7000);
    CHECK(!heap_extend(&h, low, 1000 + room + 16));
    CHECK(heap_after(&h, low) == room);
    CHECK(heap_extend(&h, low, 1000 + room));
    CHECK(heap_after(&h, low) == 0);
    CHECK(!heap_resize(&h, nullptr, 500)); /* full */
}

/* The free bytes of every region, those under the limit alone; a block taken is not, its header
   neither. Each run of free blocks less a header, FRE(-1) fell 16 bytes as a hole came and went. */
TEST(heap_left_counts_every_region)
{
    enum : size_t { FIRST = 1024, SECOND = 4096 };

    static alignas(16) uint8_t mem[FIRST + SECOND];
    Heap h;
    heap_init(&h);
    heap_add(&h, mem, FIRST);
    heap_add(&h, mem + FIRST, SECOND);
    const size_t all = heap_left(&h, mem + sizeof mem);
    CHECK(all == FIRST + SECOND);
    CHECK(heap_left(&h, mem + FIRST) == FIRST);
    void *const p = heap_resize(&h, nullptr, 500);
    void *const q = heap_resize(&h, nullptr, 500);
    CHECK(heap_left(&h, mem + sizeof mem) == all - 2 * (512 + 16));
    heap_free(&h, p); /* a hole above q */
    CHECK(heap_left(&h, mem + sizeof mem) == all - (512 + 16));
    heap_free(&h, q);
    CHECK(heap_left(&h, mem + sizeof mem) == all);
}

/* A platform's free blocks: spans of fake_mem, taken first fit from their bottoms. */
typedef struct {
    uint8_t *at;
    size_t size;
    bool taken;
} Span;

static alignas(16) uint8_t fake_mem[64 << 10];
static Span spans[8];
static uint32_t nspans;

static size_t fake_largest(void)
{
    size_t most = 0;

    for (uint32_t i = 0; i < nspans; i++)
        if (!spans[i].taken && spans[i].size > most)
            most = spans[i].size;

    return most;
}

static void *fake_take(const size_t size, uint32_t *const handle)
{
    for (uint32_t i = 0; i < nspans; i++) {
        Span *const s = &spans[i];

        if (s->taken || s->size < size)
            continue;
        if (s->size > size)
            spans[nspans++] = (Span){s->at + size, s->size - size, false};

        *s = (Span){s->at, size, true};
        *handle = i;
        return s->at;
    }

    return nullptr;
}

static void fake_give(const uint32_t handle) { spans[handle].taken = false; }

/* Every block of the platform's at least least bytes is a region, the largest first; the kept
   block is given back, and the small one is left. */
TEST(heap_takes_every_block)
{
    enum : size_t { K = 1024 };
    static const HeapSource src = {fake_largest, fake_take, fake_give, 16 * K, 4 * K};
    spans[0] = (Span){fake_mem, 40 * K, false};
    spans[1] = (Span){fake_mem + 40 * K, 2 * K, true}; /* another program's */
    spans[2] = (Span){fake_mem + 42 * K, 20 * K, false};
    spans[3] = (Span){fake_mem + 62 * K, 2 * K, false};
    nspans = 4;
    Heap h;
    heap_init(&h);
    heap_take_all(&h, &src);
    CHECK(h.n == 2);
    CHECK(h.region[0].lo == fake_mem + 16 * K && h.region[0].hi == fake_mem + 40 * K);
    CHECK(h.region[1].lo == fake_mem + 42 * K && h.region[1].hi == fake_mem + 62 * K);
    CHECK(!spans[0].taken && spans[0].size == 16 * K); /* the kept block, given back */
    CHECK(!spans[3].taken);
}

/* The bottom's block in the first region: a block goes to the others while they have room. Taken
   from the first region's top, the IDE's blocks ate the BASIC heap's room at 2 MB, and FRE was
   74 KB with DPMI's block half free. */
TEST(heap_blocks_leave_the_bottoms_region)
{
    static alignas(max_align_t) uint8_t first[8192], second[600];
    Heap h;
    heap_init(&h);
    heap_add(&h, first, sizeof first);
    heap_add(&h, second, sizeof second);
    uint8_t *const low = heap_bottom(&h, 1000);
    CHECK(low > first && low < first + 64);
    const size_t room = heap_after(&h, low);
    uint8_t *const c = heap_resize(&h, nullptr, 500);
    CHECK(c > second && c + 500 <= second + sizeof second);
    CHECK(heap_after(&h, low) == room);
    uint8_t *const d = heap_resize(&h, nullptr, 500); /* the second is full: the first's top */
    CHECK(d > low + 1000 && d + 500 <= first + sizeof first);
}

void pmem_split(size_t low); /* plat/host/pmem.c's */

/* lines run in a session of its own, its heap two regions as DOS's: low bytes and the rest. Its
   output, want? In a child process: a fresh pmem. */
static bool two_regions_print(const char *const *const lines, const char *const want)
{
    enum : size_t { LOW = 16u << 20 };

    static Session child;
    static const FrontEnd fe = {.regions = lmap_init};

    fflush(stdout);
    const pid_t pid = fork();

    if (!pid) {
        pmem_split(LOW);
        boot(&child, &fe);
        const bool ok = unit_run(&child, lines) == ST_OK && child.cons.sblen == strlen(want) &&
                        !memcmp(child.cons.sbuf, want, child.cons.sblen);

        if (!ok)
            printf("%.*s|\n", (int)child.cons.sblen, (const char *)child.cons.sbuf);

        fflush(stdout);
        _exit(ok ? 0 : 1);
    }

    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* FRE(-1) counts every region's free bytes, FRE("") the strings' room. It counted the BASIC
   heap's region alone: on DOS at 4 MB the 190 KB freed under 1 MB raised it 32 KB. */
TEST(fre_counts_every_region)
{
    static const char *const lines[] = {
        "10 PRINT FRE(-1) > 66000000; FRE(\"\") < 51000000",
        nullptr,
    };

    CHECK(two_regions_print(lines, "-1 -1 \r"));
}

/* Arrays together past the BASIC heap's region fit: each is a block of its own, in any region.
   Packed in the heap's region alone, the fourth of 14 MB was Out of memory with 16 MB free in
   the other, as DOS's memory under 1 MB was BASIC's for none. */
TEST(arrays_fit_in_every_region)
{
    static const char *const lines[] = {
        "10 REDIM a#(1750000): REDIM b#(1750000): REDIM c#(1750000): REDIM d#(1750000)",
        "20 a#(0) = 1: d#(1750000) = 2: PRINT a#(0) + d#(1750000)",
        nullptr,
    };

    CHECK(two_regions_print(lines, " 3 \r"));
}

/* REDIM PRESERVE into another region keeps the elements, a STRING's too: 14 MB in the low one
   grown to 20 MB, which only the other has. */
TEST(redim_preserve_across_regions_keeps_elements)
{
    static const char *const lines[] = {
        "10 REDIM a#(1750000): a#(7) = 3: a#(1750000) = 5",
        "20 REDIM s$(1750000): s$(9) = \"ab\" + \"c\": REDIM PRESERVE s$(2500000)",
        "30 REDIM PRESERVE a#(2500000): PRINT a#(7); a#(1750000); a#(2500000); s$(9)",
        nullptr,
    };

    CHECK(two_regions_print(lines, " 3  5  0 abc\r"));
}

/* A record's arrays are blocks of their own, in either region, and ERASE gives them back. */
TEST(record_arrays_take_every_region)
{
    static const char *const lines[] = {
        "10 TYPE R",
        "20 n AS INTEGER",
        "30 a() AS DOUBLE",
        "40 END TYPE",
        "50 DIM r(3) AS R: f& = FRE(-1)",
        "60 FOR i = 0 TO 3: REDIM r(i).a(1750000): r(i).a(i) = i + 1: NEXT",
        "70 PRINT r(0).a(0); r(3).a(3); f& - FRE(-1) > 56000000",
        "80 ERASE r: PRINT f& - FRE(-1) < 1000",
        nullptr,
    };

    CHECK(two_regions_print(lines, " 1  4 -1 \r-1 \r"));
}

/* An array past pmem's free room takes the strings' heap's spare: 37.5 MB of strings grew it, and
   gone, a 36 MB array fits only in what they had. Room is left for an extension an earlier test
   loaded: at 42 MB and 40 MB, gfx's 1.2 MB made it Out of memory. */
TEST(strings_heap_gives_its_room_to_an_array)
{
    static const char *const lines[] = {
        "10 DIM a$(1250): FOR i = 1 TO 1250: a$(i) = STRING$(30000, 120): NEXT",
        "20 s$ = a$(5) + \"y\": ERASE a$: REDIM b#(4500000): b#(4500000) = 1",
        "30 PRINT b#(4500000); LEN(s$); RIGHT$(s$, 2)",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 1  30001 xy\r");
}

/* The largest array takes all the strings' heap's unused room. Keeping HEAP_FIRST for the strings,
   DOS's largest REDIM fell 60 KB below FRE(""). */
TEST(largest_array_takes_the_strings_room)
{
    static const char *const lines[] = {
        "10 f& = FRE(\"\"): REDIM a&(f& \\ 4 - 8192): a&(1) = 7: PRINT a&(1): ERASE a&",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 7 \r");
}

/* ERASE gives an array's block back: FRE(-1) as before it. */
TEST(erase_gives_an_arrays_block_back)
{
    static const char *const lines[] = {
        "10 f& = FRE(-1): REDIM a#(100000): g& = FRE(-1): ERASE a#",
        "20 PRINT f& - g& > 800000; FRE(-1) - f&",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, "-1  0 \r");
}

/* A field cell is given back once its call is over: 2000 calls take no more than one. */
TEST(field_cells_are_given_back)
{
    static const char *const lines[] = {
        "10 TYPE T",
        "20 g(4) AS LONG",
        "30 END TYPE",
        "40 DIM t AS T: s t.g(): f& = FRE(-1)",
        "50 FOR i = 1 TO 2000: s t.g(): NEXT: PRINT t.g(2); f& - FRE(-1)",
        "60 SUB s (x() AS LONG)",
        "70 x(2) = x(2) + 1",
        "80 END SUB",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 2001  0 \r");
}

/* Calls nest past the frames' first room: each frame kept as more grow. */
TEST(frames_grow_as_calls_nest)
{
    static const char *const lines[] = {
        "10 PRINT f&(700)",
        "20 FUNCTION f& (n%)",
        "30 IF n% > 0 THEN f& = n% + f&(n% - 1)",
        "40 END FUNCTION",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 245350 \r");
}

/* The frames' room and the data stack's segments a deep call grew stayed taken from the heap:
   each deep run left less for the next. The frames shrunk in place cut 3.9 MB off FRE. */
TEST(deep_calls_give_their_memory_back)
{
    static const char *const deep[] = {
        "10 PRINT f&(20000)",
        "20 FUNCTION f& (n&)",
        "30 IF n& > 0 THEN f& = 1 + f&(n& - 1)",
        "40 END FUNCTION",
        nullptr,
    };

    static const char *const next[] = {"10 PRINT 1", nullptr};

    CHECK(unit_run(S, next) == ST_OK);
    const uint32_t free = allo_free(&S->allo);
    CHECK(unit_run(S, deep) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 20000 \r");
    CHECK(unit_run(S, next) == ST_OK);
    CHECK(allo_free(&S->allo) == free);
}

/* The frames are the interpreter's: outside DOS memory, so no PEEK reads a host pointer or a host
   order word in them. They sat in the arena and held both. */
TEST(frames_are_outside_dos_memory)
{
    static const char *const calls[] = {
        "10 PRINT f&(50)",
        "20 FUNCTION f& (n&)",
        "30 IF n& > 0 THEN f& = 1 + f&(n& - 1)",
        "40 END FUNCTION",
        nullptr,
    };

    CHECK(unit_run(S, calls) == ST_OK);
    const uintptr_t lo = (uintptr_t)(S->vm.frames - 1), hi = (uintptr_t)S->vm.fend;
    CHECK(lo - (uintptr_t)mem_base >= mem_size && hi - (uintptr_t)mem_base > mem_size);
}

/* Strings past the BASIC heap's first bytes grow it in place, FRE its room less theirs. Fixed at
   HMIN, 256 KB of strings was Out of memory. */
TEST(strings_grow_the_heap)
{
    static const char *const lines[] = {
        "10 DIM a$(40)",
        "20 f& = FRE(\"\")",
        "30 FOR i% = 1 TO 40: a$(i%) = STRING$(30000, 120): NEXT",
        "40 PRINT LEN(a$(40)); f& - FRE(\"\") >= 1200000",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 30000 -1 \r");
    CHECK(S->allo.top - S->allo.bot > 1200000);
}

/* A dynamic array past the free bytes grows the heap, the strings slid up over the room. */
TEST(arrays_grow_the_heap)
{
    static const char *const lines[] = {
        "10 s$ = STRING$(100, 120) + \"\"",
        "20 REDIM a&(200000)",
        "30 a&(200000) = 7",
        "40 PRINT a&(200000); LEN(s$)",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 7  100 \r");
}

/* Each level of a string recursion holds a temporary: 3000 deep fit. With the temporaries tied to
   a 16 KB first stack segment, String formula too complex. */
TEST(deep_string_recursion_has_its_temporaries)
{
    static const char *const lines[] = {
        "10 PRINT LEN(g$(3000))",
        "20 FUNCTION g$ (n%)",
        "30 IF n% = 0 THEN g$ = \"\" ELSE g$ = \"x\" + g$(n% - 1)",
        "40 END FUNCTION",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 3000 \r");
}

TEST(endless_calls_end_out_of_stack_space)
{
    static const char *const lines[] = {
        "10 s 0",
        "20 SUB s (n%)",
        "30 s n% + 1",
        "40 END SUB",
        nullptr,
    };

    CHECK(unit_run(S, lines) == E_OS);
}

/* A line whose code is past the code buffer's first bytes: compiled again into a larger one, its
   CONST no Duplicate definition. */
TEST(a_long_lines_code_grows_its_buffer)
{
    static char line[16384];
    int n = snprintf(line, sizeof line, "10 CONST k = 2: a = 0");

    for (uint32_t i = 0; i < 1000; i++)
        n += snprintf(line + n, sizeof line - (size_t)n, ": a = a + 1");

    snprintf(line + n, sizeof line - (size_t)n, ": PRINT a * k");
    const char *const lines[] = {line, nullptr};

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 2000 \r");
    CHECK(S->comp.xcap > 0x1000);
}

/* A high line number: the label found. */
TEST(line_number_high)
{
    static const char *const lines[] = {"10 GOTO 63999", "20 PRINT 2", "63999 PRINT 1", nullptr};

    CHECK(unit_run_file(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 1 \r");
}

/* The editor's columns past their first ones: grown, the end.s column right. */
TEST(lexer_columns_grow)
{
    static uint8_t text[1024];
    uint32_t n = (uint32_t)snprintf((char *)text, sizeof text, "PRINT 1");

    for (uint32_t i = 0; i < 100; i++)
        n += (uint32_t)snprintf((char *)text + n, sizeof text - n, ": PRINT 1");

    S->lexr.cols = true;
    lexr_line(&S->lexr, text);
    S->lexr.cols = false;
    CHECK(S->lexr.ncol > (uint32_t)S->lexr.last);
    CHECK(lexr_colof(&S->lexr, (uint32_t)S->lexr.last) == n); /* the end, past the last 1 */
}

/* ENVIRON past the environment's first bytes: it grows, the value read back. */
TEST(environ_grows)
{
    static const char *const lines[] = {
        "10 ENVIRON \"QBGROW=\" + STRING$(200, \"e\")",
        "20 PRINT LEN(ENVIRON$(\"QBGROW\"))",
        "30 ENVIRON \"QBGROW=\"",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 200 \r");
    CHECK(S->syst.envcap > 200);
}

/* A program whose code outgrows the code cache, moved to grow: the link kept its end in the old
   cache, never fit and grew it until Out of memory, for 100 nested IFs. */
TEST(code_outgrows_a_moved_cache)
{
    enum { DEPTH = 100, NLINES = 2 * DEPTH + 3 };

    static char text[NLINES][24];
    const char *lines[NLINES + 1];
    uint32_t n = 0;

    snprintf(text[n++], sizeof text[0], "1 n = 0");

    for (uint32_t i = 0; i < DEPTH; i++)
        snprintf(text[n++], sizeof text[0], "%u IF n = 0 THEN", (unsigned)n + 1);

    snprintf(text[n++], sizeof text[0], "%u n = 7", (unsigned)n + 1);

    for (uint32_t i = 0; i < DEPTH; i++)
        snprintf(text[n++], sizeof text[0], "%u END IF", (unsigned)n + 1);

    snprintf(text[n++], sizeof text[0], "%u PRINT n", (unsigned)n + 1);

    for (uint32_t i = 0; i < NLINES; i++)
        lines[i] = text[i];

    lines[NLINES] = nullptr;

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 7 \r");
}

/* text lexed into a buffer of its own, from none, grown as it fills: its body to out; its length. */
static uint32_t lexed_from_none(Session *const S, const char *const text, uint8_t *const out)
{
    static uint8_t copy[2048];
    uint8_t *body = nullptr;
    uint32_t cap = 0;
    Lexr lx = S->lexr;
    lx.body = &body;
    lx.cap = &cap;
    strcpy((char *)copy, text);
    const uint32_t len = (uint32_t)(lexr_line(&lx, copy) - body);
    memcpy(out, body, len);
    pmem_dos_free(body - 1);
    return len;
}

/* A body grown at any byte as it is lexed, in a name, a number or a string: the bytes as lexed
   into a buffer with room. A whole number read past its first 9 digits across a growth was put
   back where the body had been. */
TEST(lexed_body_grows_at_any_byte)
{
    static char text[2048];
    static uint8_t copy[2048], grown[2048];

    for (uint32_t k = 0; k < 600; k++) {
        int n = snprintf(text, sizeof text, "PRINT \"%*s\"; %020d; %0200d; ", (int)k, "", 1, 0);
        memset(text + n, 'v', 250);
        n += 250;
        snprintf(text + n, sizeof text - (size_t)n, "; 1.25E+10: REM %*s", (int)k, "");
        const uint32_t len = lexed_from_none(S, text, grown);
        strcpy((char *)copy, text);
        comp_room(&S->comp, sizeof grown);
        const uint8_t *const end = lexr_line(&S->lexr, copy);
        CHECK(len == (uint32_t)(end - S->comp.cbuf) && !memcmp(grown, S->comp.cbuf, len));
    }
}

/* A typed line many times comp.cbuf's first bytes: its string literals whole from the grown
   buffer. comp.cbuf was LMAX + 64 bytes from the start, 94 KB. */
TEST(a_long_typed_line_grows_comp_cbuf)
{
    static char line[8192];
    int n = snprintf(line, sizeof line, "PRINT LEN(\"\"");

    for (uint32_t i = 0; i < 35; i++)
        n += snprintf(line + n, sizeof line - (size_t)n, " + \"%0200d\"", 0);

    snprintf(line + n, sizeof line - (size_t)n, ")");
    CHECK(unit_typed(S, line) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 7000 \r");
    CHECK(S->comp.ccap > 7000);
}

/* cons.sbuf's scratch past its first bytes: LSET's string built in it. It takes its room first;
   sbuf was SBMAX + 1 bytes from the start, 64 KB. */
TEST(sbuf_scratch_takes_its_room)
{
    static const char *const lines[] = {
        "10 a$ = STRING$(5000, \"-\"): LSET a$ = \"abc\"",
        "20 PRINT LEN(a$); LEFT$(a$, 4); RIGHT$(a$, 1); \"|\"",
        nullptr,
    };

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK_TEXT(S->cons.sbuf, S->cons.sblen, " 5000 abc  |\r");
}

/* A Quickr format's text, written to sbuf, within the room qrt_format_room asks for it. */
TEST(qrt_format_room_holds_the_text)
{
    static uint8_t out[8192];
    static const char *const specs[] = {">2000,.100f", "^+#5000x", ".100e", "08,d", "=+3000"};

    static const uint8_t left[] = "<3000";
    uint8_t *const text = pmem_dos_resize(nullptr, 3); /* an Addr's: the arena's */
    memcpy(text, "abc", 3);
    const Desc str = {.len = 3, .ptr = addr_of(text)};

    const Cell d = {.d = -1.5e300}, i = {.i = -123456789};

    CHECK(qrt_format(QRT_STRING, (Cell){}, str, left, 5, out) <= qrt_format_room(str, left, 5));

    pmem_dos_free(text);

    for (uint32_t k = 0; k < countof(specs); k++) {
        const uint8_t *const sp = (const uint8_t *)specs[k];
        const uint32_t n = (uint32_t)strlen(specs[k]);
        const uint32_t room = qrt_format_room((Desc){}, sp, n);

        CHECK(qrt_format(QRT_DOUBLE, d, (Desc){}, sp, n, out) <= room);

        CHECK(qrt_format(QRT_LONG, i, (Desc){}, sp, n, out) <= room);
    }
}

/* Output captured past sbuf's first bytes: all of it kept as sbuf grows, its 0 after it. */
TEST(sbuf_capture_grows)
{
    static const char *const lines[] = {"10 FOR i = 1 TO 1000: PRINT \"x\";: NEXT", nullptr};

    CHECK(unit_run(S, lines) == ST_OK);
    CHECK(S->cons.sblen == 1000 && S->cons.sbcap > 1000);
    CHECK(S->cons.sbuf[0] == 'x' && S->cons.sbuf[999] == 'x');
}
