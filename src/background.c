#include "background.h"
#include <saturn/color.h>
#include <saturn/math2d.h>
#include <saturn/vdp2.h>
#include <saturn/vdp2_floor.h>
#include <saturn/vdp2_layers.h>
#include "arena_art.h"
#include "arena_dimensions.h"

/* RBG0 shows two maps. Set A is the turf, scaled line by line by a coefficient
   table; a line whose coefficient carries the B flag shows the city instead.
   Tables sit in bank A0, pattern names in A1 and the cells in bank B. */
enum {
    TABLES = 0x00000, TABLE_STRIDE = 0x800, COEFFICIENTS = 0x400,
    CITY_ONLY = 0x1000,
    CITY_NAMES = 0x20000, TURF_NAMES = 0x24000,
    CELLS = 0x40000, CELL_BYTES = 64,
    CITY_PALETTE = 1, TURF_PALETTE = 2,
    LINES = 224, SIZE = 512, PAGE = 64, PAGE_BYTES = 0x4000, ART_TOP = 80/8,
    PITCH_COLUMNS = 2, PITCH_ROWS = 3, PLAIN_PAGE = PITCH_COLUMNS*PITCH_ROWS,
    CITY_CELLS = sizeof(panorama)/CELL_BYTES, TURF_CELLS = sizeof(turf_cells)/CELL_BYTES,
    ART_BOTTOM = ART_TOP + CITY_CELLS/PAGE,
    ABOVE = CITY_CELLS + TURF_CELLS, BELOW = ABOVE + 1
};

static unsigned next_table;
static sat_fx16_t cosine = SAT_FX16_ONE, sine, heading;
static sat_vdp2_rotation_params_t turf;
static uint32_t coefficients[LINES];
static int turf_visible;

static sat_result_t write_names(uint32_t address, const uint32_t row[PAGE], unsigned y)
{
    /* Two-word names: palette number, then the cell address in 32-byte units. */
    uint16_t words[PAGE * 2];
    for (unsigned x = 0; x < PAGE; ++x) {
        words[x*2] = row[x] >> 16;
        words[x*2 + 1] = row[x];
    }
    return sat_vdp2_vram_write_words((address + y*sizeof(words)) / 2, words, PAGE * 2);
}

static uint32_t name(unsigned palette, unsigned cell)
{
    return (uint32_t)palette << 20 | (CELLS + cell*CELL_BYTES) / 32;
}

static sat_result_t upload_maps(void)
{
    sat_result_t result = sat_vdp2_vram_write_words(CELLS/2, panorama, sizeof(panorama)/2);
    if (result != SAT_OK) return result;
    result = sat_vdp2_vram_write_words(CELLS/2 + sizeof(panorama)/2, turf_cells, sizeof(turf_cells)/2);
    if (result != SAT_OK) return result;
    /* Flat cells extend the first and the last colour of the artwork. */
    uint16_t flat[CELL_BYTES];
    for (unsigned i = 0; i < CELL_BYTES; ++i)
        flat[i] = i < CELL_BYTES/2 ? panorama[0] : panorama[sizeof(panorama)/2 - 1];
    result = sat_vdp2_vram_write_words((CELLS + ABOVE*CELL_BYTES)/2, flat, CELL_BYTES);
    if (result != SAT_OK) return result;

    for (unsigned y = 0; y < PAGE; ++y) {
        uint32_t row[PAGE];
        for (unsigned x = 0; x < PAGE; ++x)
            row[x] = name(CITY_PALETTE, y < ART_TOP ? ABOVE : y >= ART_BOTTOM ? BELOW
                                        : (y - ART_TOP)*PAGE + x);
        result = write_names(CITY_NAMES, row, y);
        if (result != SAT_OK) return result;
        /* The last page is bare grass, for the space behind the goal lines. */
        for (unsigned page = 0; page <= PLAIN_PAGE; ++page) {
            const unsigned line = page == PLAIN_PAGE ? y : page/PITCH_COLUMNS*PAGE + y;
            const uint16_t *cell = &turf_names[line*PITCH_COLUMNS*PAGE];
            if (page < PLAIN_PAGE) cell += page%PITCH_COLUMNS*PAGE;
            for (unsigned x = 0; x < PAGE; ++x) {
                const unsigned code = cell[page == PLAIN_PAGE ? x%16 : x];
                /* The top two bits mirror the cell. */
                row[x] = name(TURF_PALETTE, CITY_CELLS + (code & 0x3fffu)) | (code & 0xc000u) << 16;
            }
            result = write_names(TURF_NAMES + page*PAGE_BYTES, row, y);
            if (result != SAT_OK) return result;
        }
    }
    return SAT_OK;
}

sat_result_t background_init(void)
{
    sat_result_t result = sat_vdp2_palette_upload(background_palette, 256, CITY_PALETTE*256);
    if (result != SAT_OK) return result;
    result = sat_vdp2_palette_upload(turf_palette, sizeof(turf_palette)/2, TURF_PALETTE*256);
    if (result != SAT_OK) return result;
    result = upload_maps();
    if (result != SAT_OK) return result;
    for (unsigned y = 0; y < LINES; ++y)
        coefficients[y] = sat_vdp2_rotation_coefficient_2word(0, SAT_VDP2_COEFFICIENT_USE_B);
    result = sat_vdp2_rotation_write_coefficients(CITY_ONLY, coefficients, LINES);
    if (result != SAT_OK) return result;

    sat_vdp2_rotation_config_t config;
    sat_vdp2_rotation_config_default(&config);
    config.color_mode = SAT_VDP2_COLOR_MODE_256;
    config.pattern_name_words = 2;
    config.transparent = 0;
    config.name_bank_mask = SAT_VDP2_BANK_A1;
    config.char_bank_mask = SAT_VDP2_BANK_B0 | SAT_VDP2_BANK_B1;
    config.parameter_mode = SAT_VDP2_ROTATION_PARAMETER_COEFFICIENT;
    config.coefficients_a.enabled = 1;
    config.map_b.plane_pages_x = config.map_b.plane_pages_y = 1;
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned page = i/4 < PITCH_ROWS ? i/4*PITCH_COLUMNS + i%PITCH_COLUMNS : PLAIN_PAGE;
        config.plane_address[i] = TURF_NAMES + page*PAGE_BYTES;
        config.map_b.plane_address[i] = CITY_NAMES;
    }
    config.table_address = TABLES;
    return sat_vdp2_rotation_configure(&config);
}

int background_place_turf(const sat_mat4_t *view, const sat_vec3_t *eye,
                          sat_fx16_t fov, sat_fx16_t near, sat_fx16_t far)
{
    /* The painted turf has no edge of its own: the ramps and the end walls
       hide it, up to the 18-unit lip where the glass begins. Inside a goal
       it could show through the seams. */
    turf_visible = 0;
    if (eye->y >= SAT_FX16(18) || sat_fx16_abs(eye->z) > ARENA_HALF_LENGTH) return 0;
    static const sat_vdp2_floor_t floor = {
        .width = SIZE*5/8, .height = LINES,
        /* 48 dots for each 11.75-unit mowing stripe. The pitch is 1024 x 1536
           dots, in a map of 2048 x 2048. */
        .density = SAT_FX16(48/11.75), .period = SAT_FX16(4*SIZE),
        .origin_x = SAT_FX16(PITCH_COLUMNS*SIZE/2), .origin_y = SAT_FX16(PITCH_ROWS*SIZE/2)
    };
    sat_mat4_t projection, view_projection;
    turf_visible =
        sat_mat4_perspective(&projection, fov, SAT_FX16(320.0/224), near, far) == SAT_OK &&
        sat_mat4_multiply(&view_projection, &projection, view) == SAT_OK &&
        sat_vdp2_floor_from_view(&floor, &view_projection, eye, near, far,
                                 &turf, coefficients) == SAT_OK;
    return turf_visible;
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
    const sat_fx16_t pitch = sat_fx16_mul(view->m[9], SAT_FX16(.5) * (int)focal);
    const sat_fx16_t offset = pitch + (SAT_FX16(40) - eye_height) * 6 / 5 + SAT_FX16(58);
    /* Where the camera looks, turning right. Pitched up or down, the top of the
       view tells it as well, so the heading holds on the way up a wall. */
    const sat_fx16_t climb = -view->m[9];
    const sat_fx16_t east = view->m[8] + sat_fx16_mul(view->m[4], climb);
    const sat_fx16_t north = -view->m[10] - sat_fx16_mul(view->m[6], climb);
    if (sat_fx16_abs(east) + sat_fx16_abs(north) > SAT_FX16_ONE / 32)
        /* Two pictures for each full turn, which is about what the lens shows. */
        heading = (sat_fx16_t)sat_atan2_16(east, north) * (2*SIZE);
    const sat_vdp2_rotation_params_t city = {
        .xst = SAT_FX16(-160), .yst = SAT_FX16(-112),
        .dyst = SAT_FX16_ONE, .dx = SAT_FX16_ONE,
        .matrix = {cosine, sine, 0, -sine, cosine, 0},
        .mx = SAT_FX16(330) + heading,
        .my = SAT_FX16(SIZE/2) + SAT_CLAMP(offset, -SAT_FX16(108), SAT_FX16(108)),
        .kx = SAT_FX16_ONE, .ky = SAT_FX16_ONE
    };
    /* The VDP1 swap commits the new table address at VBlank. */
    const uint32_t table = TABLES + next_table*TABLE_STRIDE;
    if (turf_visible) {
        turf.coefficient_address = table + COEFFICIENTS;
        const sat_result_t result = sat_vdp2_rotation_write_coefficients(table + COEFFICIENTS,
                                                                         coefficients, LINES);
        if (result != SAT_OK) return result;
    } else {
        turf = city;
        turf.coefficient_address = CITY_ONLY;
        turf.coefficient_step = SAT_FX16_ONE;
    }
    next_table ^= 1;
    return sat_vdp2_rotation_write_params(table, &turf, &city);
}
