#include "background.h"
#include <saturn/color.h>
#include <saturn/vdp2.h>
#include <saturn/vdp2_layers.h>
#include "arena_art.h"

enum {
    BITMAP = 0x40000, TABLE_A = 0x60000, TABLE_B = 0x60100, PALETTE_BANK = 1,
    SIZE = 512, ROW_WORDS = SIZE / 4, ART_TOP = 120, ART_HEIGHT = 160,
    ART_WORDS = 64
};

static uint32_t next_table = TABLE_B;
static sat_fx16_t cosine = SAT_FX16_ONE, sine;

static sat_result_t upload_panorama(void)
{
    uint16_t row[ROW_WORDS];
    for (unsigned y = 0; y < SIZE; ++y) {
        if (y < ART_TOP || y >= ART_TOP + ART_HEIGHT) {
            const uint16_t fill = y < ART_TOP ? 0x0000 : 0x6666;
            for (unsigned x = 0; x < ROW_WORDS; ++x) row[x] = fill;
        } else {
            const uint16_t *art = panorama[y - ART_TOP];
            for (unsigned x = 0; x < ART_WORDS; ++x)
                row[x] = row[x + ART_WORDS] = art[x];
        }
        sat_result_t result = sat_vdp2_vram_write_words(BITMAP/2 + y*ROW_WORDS, row, ROW_WORDS);
        if (result != SAT_OK) return result;
    }
    return SAT_OK;
}

sat_result_t background_init(void)
{
    sat_result_t result = sat_vdp2_palette_upload(background_palette, 16, PALETTE_BANK*256);
    if (result != SAT_OK) return result;
    result = upload_panorama();
    if (result != SAT_OK) return result;

    sat_vdp2_rotation_bitmap_config_t config;
    sat_vdp2_rotation_bitmap_config_default(&config);
    config.height_512 = 1;
    config.color_mode = SAT_VDP2_COLOR_MODE_16;
    config.transparent = 0;
    config.palette = PALETTE_BANK;
    config.bitmap_address = BITMAP;
    config.table_address = TABLE_A;
    return sat_vdp2_rotation_bitmap_configure(&config);
}

sat_result_t background_submit(const sat_mat4_t *view, sat_fx16_t eye_height, unsigned focal)
{
    /* World up projected onto the screen. Keep the last roll when looking
       straight up or down, where the horizon has no defined direction. */
    const sat_fx16_t right = view->m[1], up = view->m[5];
    const sat_vec3_t vertical = {right, up, 0};
    const sat_fx16_t length = sat_vec3_length(&vertical);
    if (length > SAT_FX16_ONE / 32) {
        cosine = sat_fx16_div(up, length);
        sine = sat_fx16_div(right, length);
    }
    /* Keep the stands below the skyline as the camera climbs the wall.
       Leave room for the screen diagonal at any roll angle. */
    const sat_fx16_t scale = SAT_FX16(.75);
    const sat_fx16_t pitch = sat_fx16_mul(view->m[9], scale * (int)focal);
    const sat_fx16_t offset = pitch + (SAT_FX16(40) - eye_height) * 6 / 5;
    const sat_vdp2_rotation_params_t params = {
        .xst = SAT_FX16(-160), .yst = SAT_FX16(-112),
        .dyst = SAT_FX16_ONE, .dx = SAT_FX16_ONE,
        .matrix = {cosine, sine, 0, -sine, cosine, 0},
        .mx = SAT_FX16(SIZE/2),
        .my = SAT_FX16(SIZE/2) + SAT_CLAMP(offset, -SAT_FX16(108), SAT_FX16(108)),
        .kx = scale, .ky = scale
    };
    /* The VDP1 swap commits the new table address at VBlank. */
    sat_result_t result = sat_vdp2_rotation_write_params(next_table, &params, &params);
    if (result == SAT_OK) next_table = next_table == TABLE_A ? TABLE_B : TABLE_A;
    return result;
}
