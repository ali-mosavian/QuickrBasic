/* What every core module includes: the fixed-width types, the arena and its addresses, a data
 * stack cell.
 *
 * # How it works
 * Portable C23; the platform is behind plat/. Memory a BASIC program can see (variables, strings,
 * arrays, records, the POKE memory) and every structure that keeps an address of it lives in one
 * arena. An Addr is an offset in it, 32 bits on every host, so records keep the asm build's layout.
 * On DOS32 the arena's origin is the flat segment's 0: an Addr is the address, as VARPTR and PEEK
 * see it.
 */
#ifndef CORE_BASE_H
#define CORE_BASE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Memory a BASIC program can see (variables, strings, arrays, records, the POKE memory) and every
   structure that keeps an address of it lives in one arena. An Addr is an offset in it, 32 bits on
   every host, so records keep the asm build's layout. On DOS32 the arena's origin is the flat
   segment's 0: an Addr is the address, as VARPTR and PEEK see it. */
typedef uint32_t Addr;

#if !__has_builtin(__builtin_assume) /* gcc */
#define __builtin_assume(x) ((x) ? (void)0 : __builtin_unreachable())
#endif

/* The type whose member p points to. */
#define container_of(p, type, member) ((type *)((uint8_t *)(p) - offsetof(type, member)))

/* A BASIC session's state (session.h). */
typedef struct Session Session;

#if ARENA_AT_ZERO /* the platform's arena starts at address 0 (DOS32's flat segment) */
static inline uint8_t *at(const Addr a) { return (uint8_t *)(uintptr_t)a; }
static inline Addr addr_of(const void *const p) { return (Addr)(uintptr_t)p; }
#else
extern uint8_t *mem_base; /* Addr 0; set once by pmem_init (plat/pmem.h) */
extern size_t mem_size;   /* its bytes */

static inline uint8_t *at(const Addr a) { return mem_base + a; }
static inline Addr addr_of(const void *const p)
{
    const uintptr_t a = (uintptr_t)p - (uintptr_t)mem_base;
#ifdef MEM_CHECK /* the test build: an interpreter's buffer (pmem_priv_*) has no Addr */
    if (a >= mem_size)
        __builtin_trap();
#endif
    return (Addr)a;
}
#endif

/* Words at any address, little-endian as DOS memory, images and p-code hold them, on every host:
   le16 and le32 swap on a big-endian one and are nothing on a little-endian one. */
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
static inline uint16_t le16(const uint16_t v) { return __builtin_bswap16(v); }
static inline uint32_t le32(const uint32_t v) { return __builtin_bswap32(v); }
static inline uint64_t le64(const uint64_t v) { return __builtin_bswap64(v); }
#else
static inline uint16_t le16(const uint16_t v) { return v; }
static inline uint32_t le32(const uint32_t v) { return v; }
static inline uint64_t le64(const uint64_t v) { return v; }
#endif

/* A record laid out byte for byte as the asm's struc: no padding. */
#define PACKED [[gnu::packed]]

/* A word of DOS memory, little-endian at any address. The packed struct reads it in one load typed
   as the word, as the asm's records did: memcpy's bytes alias every object, which cost the stores
   around each read. Only le_get16/32 and le_mk16/32 touch the member (tools/dosmem_test.py). */
typedef struct PACKED {
    uint16_t le;
} Le16;
typedef struct PACKED {
    uint32_t le;
} Le32;
static inline uint16_t le_get16(const Le16 *const v) { return le16(v->le); }
static inline uint32_t le_get32(const Le32 *const v) { return le32(v->le); }
static inline Le16 le_mk16(const uint16_t v) { return (Le16){le16(v)}; }
static inline Le32 le_mk32(const uint32_t v) { return (Le32){le32(v)}; }
static inline uint16_t load16(const void *const p) { return le_get16(p); }
static inline uint32_t load32(const void *const p) { return le_get32(p); }
static inline void store16(void *const p, const uint16_t v) { *(Le16 *)p = le_mk16(v); }
static inline void store32(void *const p, const uint32_t v) { *(Le32 *)p = le_mk32(v); }
/* n host words into LE words: one memcpy on a little-endian host. */
static inline void le_put32s(Le32 *const d, const uint32_t *const s, const uint32_t n)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    for (uint32_t i = 0; i < n; i++)
        d[i] = le_mk32(s[i]);
#else
    __builtin_memcpy(d, s, n * sizeof *d);
#endif
}

static inline uint8_t rd8(const Addr a) { return *at(a); }
static inline uint16_t rd16(const Addr a) { return load16(at(a)); }
static inline uint32_t rd32(const Addr a) { return load32(at(a)); }
static inline void wr8(const Addr a, const uint8_t v) { *at(a) = v; }
static inline void wr16(const Addr a, const uint16_t v) { store16(at(a), v); }
static inline void wr32(const Addr a, const uint32_t v) { store32(at(a), v); }

static inline uint8_t upcase(const uint8_t c) { return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c; }
/* The 0-ended a and b the same, case aside. */
static inline bool same_caseless(const char *const a, const char *const b)
{
    for (uint32_t i = 0;; i++) {
        if (upcase((uint8_t)a[i]) != upcase((uint8_t)b[i]))
            return false;
        if (!a[i])
            return true;
    }
}
static inline uint8_t downcase(const uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}
static inline bool is_letter(const uint8_t c) { return (uint8_t)(upcase(c) - 'A') < 26; }
static inline bool is_digit(const uint8_t c) { return (uint8_t)(c - '0') < 10; }
static inline bool is_blank(const uint8_t c) { return c == ' ' || c == '\t'; }
/* A name's character past its first letter, '.' apart: a letter, a digit or '_' (ours). */
static inline bool is_word_char(const uint8_t c) { return is_letter(c) || is_digit(c) || c == '_'; }
/* A name's character past its first letter. */
static inline bool is_name_char(const uint8_t c) { return is_word_char(c) || c == '.'; }

/* The bytes b in [p, p+n), four at a time: byte by byte, symb_size spent 3% of a link. */
static inline uint32_t count_byte(const uint8_t *p, uint32_t n, const uint8_t b)
{
    uint32_t c = 0;

    for (; n >= 4; p += 4, n -= 4) {
        const uint32_t x = load32(p) ^ b * 0x01010101u; /* a 0 byte where b was */
        const uint32_t z = ~((x & 0x7F7F7F7Fu) + 0x7F7F7F7Fu | x | 0x7F7F7F7Fu); /* its bit 7 */
        c += (z >> 7) * 0x01010101u >> 24;
    }

    for (; n; n--)
        c += *p++ == b;

    return c;
}

/* A cell's value: an INT, a FLOAT, or an Addr (a string's Desc) in its low dword; a DOUBLE or a
   LONG fills it. The low dword is raw's low half on any host. */
#define CELL_LOW                                                                                   \
    int32_t i;                                                                                     \
    uint32_t u;                                                                                    \
    float f;                                                                                       \
    Addr a
typedef union {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    struct {
        uint32_t high;
        union {
            CELL_LOW;
        };
    };
#else /* as before: no struct around them */
    CELL_LOW;
#endif
    double d;
    int64_t l;
    uint64_t raw;
} Cell;
#undef CELL_LOW

/* A cell in DOS memory (the data stack, a variable's): its 8 bytes little-endian, as the 386 holds
   them, read and written through cell_* alone. */
typedef struct {
    uint8_t le[8];
} DCell;

static inline uint32_t cell_u(const DCell *const c) { return load32(c->le); }
static inline int32_t cell_i(const DCell *const c) { return (int32_t)load32(c->le); }
static inline Addr cell_a(const DCell *const c) { return (Addr)load32(c->le); }
static inline uint64_t cell_raw(const DCell *const c)
{
    uint64_t v;
    __builtin_memcpy(&v, c->le, sizeof v);
    return le64(v);
}
static inline float cell_f(const DCell *const c) { return (Cell){.u = load32(c->le)}.f; }
static inline double cell_d(const DCell *const c) { return (Cell){.raw = cell_raw(c)}.d; }
static inline int64_t cell_l(const DCell *const c) { return (int64_t)cell_raw(c); }
static inline Cell cell_get(const DCell *const c) { return (Cell){.raw = cell_raw(c)}; }
static inline void cell_set_u(DCell *const c, const uint32_t v) { store32(c->le, v); }
static inline void cell_set_i(DCell *const c, const int32_t v) { store32(c->le, (uint32_t)v); }
static inline void cell_set_a(DCell *const c, const Addr v) { store32(c->le, (uint32_t)v); }
static inline void cell_set_f(DCell *const c, const float v) { store32(c->le, (Cell){.f = v}.u); }
static inline void cell_set_raw(DCell *const c, const uint64_t v)
{
    const uint64_t x = le64(v);
    __builtin_memcpy(c->le, &x, sizeof x);
}
static inline void cell_set_d(DCell *const c, const double v)
{
    cell_set_raw(c, (Cell){.d = v}.raw);
}
static inline void cell_set_l(DCell *const c, const int64_t v) { cell_set_raw(c, (uint64_t)v); }
static inline void cell_put(DCell *const c, const Cell v) { cell_set_raw(c, v.raw); }
static_assert(sizeof(Cell) == 8);

/* The 8 bytes at p as a Cell, and back: little-endian, as a DCell. */
static inline Cell load_cell(const void *const p) { return cell_get((const DCell *)p); }
static inline void store_cell(void *const p, const Cell c) { cell_put((DCell *)p, c); }

#define countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
