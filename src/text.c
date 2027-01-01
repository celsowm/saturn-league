#include "text.h"
#include "disc.h"
#include "palette.h"
#include <saturn/color.h>

typedef struct { char letter; uint8_t width, advance; uint16_t offset; } GlyphSource;
#include "game_fonts.h"

typedef struct {
    sat_vdp1_texture_t texture;
    uint8_t advance;
} Glyph;

enum { LETTERS = 128 };
typedef struct {
    Glyph glyphs[TITLE_GLYPHS + SMALL_GLYPHS];
    uint8_t index[LETTERS];                 /* 0 for a letter it does not have */
    uint8_t space;
} Font;
static Font fonts[TEXT_FONTS];
static uint16_t styles[TEXT_STYLES];
/* Only needed until the letters are in VDP1 memory. */
static uint8_t bank[FONT_BANK_BYTES] __attribute__((section(".wram_l"), aligned(4)));

static void load_font(Font *font, const GlyphSource *source, unsigned count, unsigned tall,
                      unsigned space)
{
    SAT_PANIC_IF_ERROR(count <= sizeof(font->glyphs)/sizeof(font->glyphs[0]) ? SAT_OK : SAT_ERR_CAPACITY);
    font->space = space;
    for (unsigned i = 0; i < count; ++i) {
        SAT_PANIC_IF_ERROR(sat_tex_upload_lut4_pixels(&font->glyphs[i].texture, &bank[source[i].offset],
                                                      source[i].width, tall, styles[TEXT_WHITE]));
        font->glyphs[i].advance = source[i].advance;
        font->index[(unsigned)source[i].letter] = i + 1;
    }
}

void text_init(void)
{
    /* Light, face, shade, depth and edge. */
    static const uint8_t colors[TEXT_STYLES][5][3] = {
        [TEXT_WHITE]  = {{31,31,31},{29,30,31},{23,25,30},{8,11,21},{1,1,3}},
        [TEXT_GOLD]   = {{31,30,21},{31,27,8},{31,21,5},{26,9,3},{3,1,1}},
        [TEXT_GREEN]  = {{27,31,27},{18,31,21},{11,28,16},{3,16,9},{0,3,2}},
        [TEXT_BLUE]   = {{29,31,31},{13,28,31},{5,22,30},{2,10,21},{0,1,4}},
        [TEXT_ORANGE] = {{31,29,25},{31,20,10},{31,14,5},{20,5,2},{4,1,0}}
    };
    for (unsigned style = 0; style < TEXT_STYLES; ++style) {
        uint16_t table[16] = {0};
        for (unsigned mix = 0; mix < TEXT_MIXES; ++mix) {
            unsigned sum[3] = {2,2,2};
            for (unsigned part = 0; part < 5; ++part)
                for (unsigned c = 0; c < 3; ++c) sum[c] += text_mixes[mix][part]*colors[style][part][c];
            table[mix + 1] = palette_ink(SAT_RGB555(sum[0]/4,sum[1]/4,sum[2]/4));
        }
        SAT_PANIC_IF_ERROR(sat_vdp1_upload_lut(table,&styles[style]));
    }
    SAT_PANIC_IF_ERROR(disc_load("FONTS.BIN",bank,sizeof bank) ? SAT_OK : SAT_ERR_IO);
    load_font(&fonts[TEXT_SMALL],small_glyphs,SMALL_GLYPHS,SMALL_TALL,16);
    load_font(&fonts[TEXT_NUMBER],number_glyphs,NUMBER_GLYPHS,NUMBER_TALL,16);
    load_font(&fonts[TEXT_TITLE],title_glyphs,TITLE_GLYPHS,TITLE_TALL,24);
    load_font(&fonts[TEXT_COUNT],count_glyphs,COUNT_GLYPHS,COUNT_TALL,32);
}

static const Glyph *find(const Font *font, char letter)
{
    const unsigned index = font->index[(unsigned)letter % LETTERS];
    return index ? &font->glyphs[index - 1] : 0;
}

void text_draw(TextFont which, TextStyle style, const char *text, int center, int top)
{
    const Font *font = &fonts[which];
    int width = 0;
    for (const char *c = text; *c; ++c) {
        const Glyph *glyph = find(font,*c);
        width += glyph ? glyph->advance : font->space;
    }
    for (int x = center - width/2; *text; ++text) {
        const Glyph *glyph = find(font,*text);
        if (glyph) {
            const sat_vdp1_texture_t *image = &glyph->texture;
            SAT_PANIC_IF_ERROR(sat_draw_sprite_scaled_screen(image,x + image->width/2,top + image->height/2,
                                                             image->width,image->height,styles[style]));
        }
        x += glyph ? glyph->advance : font->space;
    }
}
