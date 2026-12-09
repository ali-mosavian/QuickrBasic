/* The style at 8 bits: light, tint, SOLID, a palette row, BLEND and ADD, by the indices
   drawn. Row 0 is set so each mix has one nearest index:
   0 black, 1 &H404040, 2 &H808080, 3 white, 4 red, 5 &H800000, 6 blue, 7 &H800080, 8 magenta;
   the rest green. */
#include "test.h"

static const uint32_t COLOURS[] = {
    0x000000,
    0x404040,
    0x808080,
    0xFFFFFF,
    0xFF0000,
    0x800000,
    0x0000FF,
    0x800080,
    0xFF00FF,
};

/* An 8 by 4 canvas of colour 1 in row 0 above, and a 3 by 1 sheet: 0, 3, 3. */
static int32_t canvas(Session *const S)
{
    CANVAS(8, 4);
    int32_t row[256];

    for (uint32_t i = 0; i < 256; i++)
        row[i] = i < sizeof COLOURS / sizeof *COLOURS ? (int32_t)COLOURS[i] : 0x00FF00;

    QxArray a = gfx_array(row, 256, 4);
    CHECK(!CALL("display.set_palette", I(0), ARRAY(&a)).error);

    const int32_t s = CALL("surface.new", I(3), I(1)).result.i;
    uint8_t texels[] = {0, 3, 3};

    QxArray b = gfx_array(texels, 3, 1);
    CALL("surface.write", I(s), I(0), I(0), I(3), I(1), ARRAY(&b));
    return s;
}

/* Light 31 halves white to &H7D7D7D, nearest &H808080; red to &H7D0000, nearest &H800000. Tint
   multiplies; SOLID draws the tint's colour; the key stays undrawn. */
TEST(gfx_style_light_tint_and_solid)
{
    const int32_t s = canvas(S);
    CHECK(!CALL("draw.set_light", I(31)).error);
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CALL("draw.rect", I(SURF_SCREEN), F(3), F(0), F(3), F(0), I(4), I(GFX_DRAW_FILL));
    ROW(0, "12251111");

    CALL("draw.reset");
    CHECK(!CALL("draw.set_tint", I(0x0000FF)).error);
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(1), I(s), I(0));
    CALL("draw.sprite", I(SURF_SCREEN), F(4), F(1), I(s), I(GFX_DRAW_SOLID | GFX_DRAW_OPAQUE));
    ROW(1, "16616661");

    CHECK(CALL("draw.set_light", I(64)).error == 5);
    CHECK(CALL("draw.set_tint", I(0x1000000)).error == 5);
    CHECK(CALL("draw.set_alpha", I(-1)).error == 5);
    CHECK(CALL("draw.set_palette_row", I(16)).error == 5);
}

/* draw.set_palette_row 2 draws index 3 as row 2's colour 3, red; the canvas's own row is untouched. */
TEST(gfx_style_palette_row_draws_through_a_row)
{
    const int32_t s = canvas(S);
    int32_t row[256] = {[3] = 0xFF0000};

    QxArray a = gfx_array(row, 256, 4);
    CALL("display.set_palette", I(2), ARRAY(&a));
    CHECK(!CALL("draw.set_palette_row", I(2)).error);
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CALL("draw.set_palette_row", I(0));
    CALL("draw.sprite", I(SURF_SCREEN), F(4), F(0), I(s), I(0));
    ROW(0, "14411331");
}

/* Red over blue at alpha 32: (129, 0, 125), nearest &H800080; ADD at 63, magenta; alpha 0 leaves
   what is there. A quad's two triangles blend their shared edge once: twice would be nearer red. */
TEST(gfx_style_blend_and_add)
{
    canvas(S);
    CALL("draw.clear", I(SURF_SCREEN), I(6));
    CALL("draw.set_alpha", I(32));
    CHECK(!CALL(
               "draw.rect",
               I(SURF_SCREEN),
               F(0),
               F(0),
               F(1),
               F(0),
               I(4),
               I(GFX_DRAW_FILL | GFX_DRAW_BLEND)
    )
               .error);
    CALL("draw.set_alpha", I(63));
    CALL(
        "draw.rect",
        I(SURF_SCREEN),
        F(2),
        F(0),
        F(3),
        F(0),
        I(4),
        I(GFX_DRAW_FILL | GFX_DRAW_ADD)
    );
    CALL("draw.set_alpha", I(0));
    CALL(
        "draw.rect",
        I(SURF_SCREEN),
        F(4),
        F(0),
        F(5),
        F(0),
        I(4),
        I(GFX_DRAW_FILL | GFX_DRAW_BLEND)
    );
    ROW(0, "77886666");

    const int32_t s = CALL("surface.new", I(3), I(2)).result.i;
    gfx_draw_vec2 corners[] = {{-0.5f, 0.5f}, {7.5f, 0.5f}, {7.5f, 3.5f}, {-0.5f, 3.5f}};

    QxArray a = gfx_array(corners, 4, sizeof *corners);
    CALL("draw.set_alpha", I(32));
    CALL("draw.set_tint", I(0xFF0000));
    const int32_t flags = GFX_DRAW_SOLID | GFX_DRAW_OPAQUE | GFX_DRAW_BLEND;
    CHECK(!CALL("draw.quad", I(SURF_SCREEN), ARRAY(&a), I(0), I(s), I(flags)).error);
    ROW(1, "77777777");
    ROW(2, "77777777");
    ROW(3, "77777777");
}

/* A quad's diagonal from (4.73, -0.17) to (0.32, 1.72) crosses row 1 at 2.00000024 walked from
   its top, 2 from its bottom: each triangle walking its own way once blended pixel (2, 1) twice,
   red over red-and-blue. Walked from the top by both, it is drawn once. */
TEST(gfx_shared_edges_blend_once)
{
    const int32_t s = canvas(S);
    CALL("draw.clear", I(SURF_SCREEN), I(6));
    gfx_draw_vec2 corners[] = {{4.73f, -0.17f}, {7.5f, 3.5f}, {0.32f, 1.72f}, {-0.5f, -0.5f}};

    QxArray a = gfx_array(corners, 4, sizeof *corners);
    CALL("draw.set_alpha", I(32));
    CALL("draw.set_tint", I(0xFF0000));
    const int32_t flags = GFX_DRAW_SOLID | GFX_DRAW_OPAQUE | GFX_DRAW_BLEND;
    CHECK(!CALL("draw.quad", I(SURF_SCREEN), ARRAY(&a), I(0), I(s), I(flags)).error);
    CHECK(PX(2, 1) == 7);

    for (int32_t y = 0; y < 4; y++)
        for (int32_t x = 0; x < 8; x++)
            CHECK(PX(x, y) == 6 || PX(x, y) == 7);
}

/* Remap table t set to each index itself but from's to's: false, raised. */
static bool remap(Session *const S, const int32_t t, const uint8_t from, const uint8_t to)
{
    uint8_t table[256];

    for (uint32_t i = 0; i < 256; i++)
        table[i] = (uint8_t)i;

    table[from] = to;
    QxArray a = gfx_array(table, 256, 1);
    return !CALL("display.set_remap", I(t), ARRAY(&a)).error;
}

/* Index 3 remapped to 200 draws 200, exactly: row 0's nearest to its green is 9. */
TEST(gfx_remap_is_exact_at_8_bits)
{
    const int32_t s = canvas(S);
    CHECK(remap(S, 1, 3, 200));
    CHECK(!CALL("draw.set_remap", I(1)).error);
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CHECK(PX(0, 0) == 1 && PX(1, 0) == 200 && PX(2, 0) == 200);
}

/* On a 32-bit canvas index 3 remapped to 4 draws row 0's colour 4. */
TEST(gfx_remap_draws_a_direct_canvas_the_remapped_colour)
{
    int32_t row[256] = {[3] = 0xFFFFFF, [4] = 0xFF0000};

    uint8_t texels[] = {0, 3};

    QxArray a = gfx_array(row, 256, 4), b = gfx_array(texels, 2, 1);
    gfx_fresh(S);
    const int32_t s = CALL("surface.new", I(2), I(1)).result.i;
    CALL("surface.write", I(s), I(0), I(0), I(2), I(1), ARRAY(&b));
    CHECK(!CALL("display.open", I(4), I(1), I(32), I(0)).error);
    CALL("display.set_palette", I(0), ARRAY(&a));
    CHECK(remap(S, 1, 3, 4));
    CALL("draw.set_remap", I(1));
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CHECK(PX(0, 0) == 0 && PX(1, 0) == 0xFF0000);
}

/* Keyed by the texel, not the table: 0 stays clear though the table sends it to 4, and 3 sent
   to 0 is drawn 0. OPAQUE draws 0 as the table's 4. */
TEST(gfx_remap_leaves_index_0_clear)
{
    const int32_t s = canvas(S);
    uint8_t table[256];

    for (uint32_t i = 0; i < 256; i++)
        table[i] = (uint8_t)i;

    table[0] = 4;
    table[3] = 0;
    QxArray a = gfx_array(table, 256, 1);
    CALL("display.set_remap", I(1), ARRAY(&a));
    CALL("draw.set_remap", I(1));
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CALL("draw.sprite", I(SURF_SCREEN), F(4), F(0), I(s), I(GFX_DRAW_OPAQUE));
    ROW(0, "10014001");
}

/* 3 goes to 4, red, then the light: at 31 &H7D0000, nearest 5. Lit first it would be 2, kept by
   the table. The table set again, to magenta: &H7D007D, nearest 7. Then the row: row 2's colour
   4, blue, 6. */
TEST(gfx_remap_goes_before_the_light_and_the_row)
{
    const int32_t s = canvas(S);
    int32_t row[256] = {[4] = 0x0000FF};

    QxArray a = gfx_array(row, 256, 4);
    CALL("display.set_palette", I(2), ARRAY(&a));
    CHECK(remap(S, 1, 3, 4));
    CALL("draw.set_remap", I(1));
    CALL("draw.set_light", I(31));
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CHECK(remap(S, 1, 3, 8));
    CALL("draw.sprite", I(SURF_SCREEN), F(4), F(0), I(s), I(0));
    ROW(0, "15511771");

    CHECK(remap(S, 1, 3, 4));
    CALL("draw.set_light", I(63));
    CALL("draw.set_palette_row", I(2));
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(1), I(s), I(0));
    ROW(1, "16611111");
}

/* None at first and after draw.reset; a call logs its table; a table never set, and table 0, are
   each index itself; a set one reads back as set. Shapes ignore it. */
TEST(gfx_remap_is_none_by_default)
{
    const int32_t s = canvas(S);
    uint8_t got[256];
    gfx_display_command c;

    QxArray a = gfx_array(got, 256, 1);
    CHECK(CALL("draw.get_remap").result.i == 0);
    CHECK(!CALL("display.get_remap", I(7), ARRAY(&a)).error && got[3] == 3 && got[255] == 255);

    CHECK(remap(S, 7, 3, 4));
    CALL("display.get_remap", I(7), ARRAY(&a));
    CHECK(got[3] == 4 && got[2] == 2);
    CALL("display.get_remap", I(0), ARRAY(&a));
    CHECK(got[3] == 3);

    CALL("draw.set_remap", I(7));
    CHECK(CALL("draw.get_remap").result.i == 7);
    CALL("draw.sprite", I(SURF_SCREEN), F(0), F(0), I(s), I(0));
    CALL("draw.rect", I(SURF_SCREEN), F(3), F(0), F(3), F(0), I(3), I(GFX_DRAW_FILL));
    CALL("display.get_drawn", I(2), REF(&c));
    CHECK(c.kind == GFX_DISPLAY_DREW_SPRITE && c.remap == 7);
    ROW(0, "14431111");

    CALL("draw.reset");
    CHECK(CALL("draw.get_remap").result.i == 0);
    CALL("draw.sprite", I(SURF_SCREEN), F(4), F(0), I(s), I(0));
    ROW(0, "14431331");
}

/* A table outside 0 to 255, table 0 set, fewer than 256 indices or not bytes: illegal. */
TEST(gfx_remap_refuses_what_is_no_table)
{
    canvas(S);
    uint8_t table[256] = {};

    int32_t longs[256] = {};

    QxArray all = gfx_array(table, 256, 1), short_ = gfx_array(table, 255, 1);
    QxArray wide = gfx_array(longs, 256, 4);
    CHECK(CALL("draw.set_remap", I(-1)).error == 5);
    CHECK(CALL("draw.set_remap", I(256)).error == 5);
    CHECK(!CALL("draw.set_remap", I(255)).error);
    CHECK(CALL("display.set_remap", I(0), ARRAY(&all)).error == 5);
    CHECK(CALL("display.set_remap", I(256), ARRAY(&all)).error == 5);
    CHECK(CALL("display.set_remap", I(1), ARRAY(&short_)).error == 5);
    CHECK(CALL("display.set_remap", I(1), ARRAY(&wide)).error == 5);
    CHECK(CALL("display.get_remap", I(-1), ARRAY(&all)).error == 5);
    CHECK(CALL("display.get_remap", I(256), ARRAY(&all)).error == 5);
    CHECK(CALL("display.get_remap", I(1), ARRAY(&short_)).error == 5);
}
