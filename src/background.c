#include "background.h"
#include <saturn/color.h>
#include <saturn/math2d.h>
#include <saturn/vdp2.h>
#include <saturn/vdp2_compose.h>
#include <saturn/vdp2_floor.h>
#include <saturn/vdp2_layers.h>
#include "arena_art.h"
#include "arena_dimensions.h"
#include "disc.h"

/* The city, read from the disc once and kept out of the way. */
static uint16_t panorama[PANORAMA_BYTES/2] __attribute__((section(".wram_l"), aligned(4)));

/* RBG0 shows two maps. Set A is the turf, scaled line by line by a coefficient
   table; a line whose coefficient carries the B flag shows the city instead.
   Tables sit in bank A0, pattern names in A1 and the cells in bank B. */
enum {
    TABLES = 0x00000, TABLE_STRIDE = 0x800, COEFFICIENTS = 0x400,
    CITY_ONLY = 0x1000, SKY = 0x1800,
    CITY_NAMES = 0x20000, TURF_NAMES = 0x24000,
    CELLS = 0x40000, CELL_BYTES = 64,
    CITY_PALETTE = 1, TURF_PALETTE = 2,
    LINES = 224, HALF = LINES/2, SIZE = 512, PAGE = 64, PAGE_BYTES = 0x4000, ART_TOP = 80/8,
    PITCH_COLUMNS = 2, PITCH_ROWS = 3, PLAIN_PAGE = PITCH_COLUMNS*PITCH_ROWS,
    CITY_CELLS = sizeof(panorama)/CELL_BYTES, TURF_CELLS = sizeof(turf_cells)/CELL_BYTES,
    ART_BOTTOM = ART_TOP + CITY_CELLS/PAGE,
    ABOVE = CITY_CELLS + TURF_CELLS, BELOW = ABOVE + 1
};

static unsigned next_table;
static sat_fx16_t cosine = SAT_FX16_ONE, sine, heading;
/* The turf of the whole screen or of the upper half, and of the lower half. */
static sat_vdp2_rotation_params_t turf[2];
static uint32_t coefficients[LINES];
static int turf_visible, halves;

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

/* The library writes VRAM by DMA, which cannot read the low work RAM where the
   city waits, so it goes through a small buffer. */
static sat_result_t upload_city(void)
{
    enum { CHUNK = 1024 };
    static uint16_t words[CHUNK] __attribute__((aligned(4)));
    for (unsigned done = 0; done < PANORAMA_BYTES/2; done += CHUNK) {
        const unsigned count = PANORAMA_BYTES/2 - done < CHUNK ? PANORAMA_BYTES/2 - done : CHUNK;
        for (unsigned i = 0; i < count; ++i) words[i] = panorama[done + i];
        const sat_result_t result = sat_vdp2_vram_write_words(CELLS/2 + done,words,count);
        if (result != SAT_OK) return result;
    }
    return SAT_OK;
}

static sat_result_t upload_maps(void)
{
    sat_result_t result = upload_city();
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

/* One view: turf or city on each line. Two views: a turf for each half, and
   the sky of the back screen where there is none. */
static sat_result_t configure(void)
{
    sat_vdp2_rotation_config_t config;
    sat_vdp2_rotation_config_default(&config);
    config.color_mode = SAT_VDP2_COLOR_MODE_256;
    config.pattern_name_words = 2;
    config.transparent = 0;
    config.name_bank_mask = SAT_VDP2_BANK_A1;
    config.char_bank_mask = SAT_VDP2_BANK_B0 | SAT_VDP2_BANK_B1;
    config.parameter_mode = halves ? SAT_VDP2_ROTATION_PARAMETER_WINDOW : SAT_VDP2_ROTATION_PARAMETER_COEFFICIENT;
    config.coefficients_a.enabled = 1;
    config.coefficients_b.enabled = halves;
    config.map_b.plane_pages_x = config.map_b.plane_pages_y = 1;
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned page = i/4 < PITCH_ROWS ? i/4*PITCH_COLUMNS + i%PITCH_COLUMNS : PLAIN_PAGE;
        config.plane_address[i] = TURF_NAMES + page*PAGE_BYTES;
        config.map_b.plane_address[i] = halves ? config.plane_address[i] : CITY_NAMES;
    }
    config.table_address = TABLES;
    return sat_vdp2_rotation_configure(&config);
}

static sat_result_t init_halves(void)
{
    uint16_t sky[LINES];
    for (unsigned y = 0; y < LINES; ++y) {
        const unsigned down = y%HALF*32/HALF;
        sky[y] = SAT_RGB555(4 + down*12/32, 7 + down*9/32, 13 + down*6/32);
    }
    sat_result_t result = sat_vdp2_back_screen_set_lines(SKY, sky, LINES);
    if (result != SAT_OK) return result;
    const sat_vdp2_window_rect_t lower = {0, HALF, 2*SIZE*5/8 - 1, LINES - 1};
    result = sat_vdp2_window_set_rect(0, &lower);
    if (result != SAT_OK) return result;
    return sat_vdp2_rotation_window_set(SAT_VDP2_WINDOW_AREA_INSIDE, SAT_VDP2_WINDOW_AREA_OFF, 0);
}

sat_result_t background_init(void)
{
    if (!disc_load("BACKDROP.BIN",panorama,sizeof panorama)) return SAT_ERR_IO;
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

    result = init_halves();
    return result == SAT_OK ? configure() : result;
}

int background_place_turf(ViewPart part, const sat_mat4_t *view, const sat_vec3_t *eye,
                          sat_fx16_t fov, sat_fx16_t near, sat_fx16_t far)
{
    /* The painted turf has no edge of its own: the ramps and the end walls
       hide it, up to the 18-unit lip where the glass begins. Inside a goal
       it could show through the seams. */
    const unsigned lower = part == LOWER_HALF, lines = part == WHOLE_SCREEN ? LINES : HALF;
    uint32_t *const scale = coefficients + lower*HALF;
    turf_visible = 0;
    if (part != WHOLE_SCREEN)
        for (unsigned y = 0; y < lines; ++y)
            scale[y] = sat_vdp2_rotation_coefficient_2word(0, SAT_VDP2_COEFFICIENT_HIDE);
    if (eye->y >= SAT_FX16(18) || sat_fx16_abs(eye->z) > ARENA_HALF_LENGTH) return 0;
    const sat_vdp2_floor_t floor = {
        .width = SIZE*5/8, .height = lines,
        /* 48 dots for each 11.75-unit mowing stripe. The pitch is 1024 x 1536
           dots, in a map of 2048 x 2048. */
        .density = SAT_FX16(48/11.75), .period = SAT_FX16(4*SIZE),
        .origin_x = SAT_FX16(PITCH_COLUMNS*SIZE/2), .origin_y = SAT_FX16(PITCH_ROWS*SIZE/2)
    };
    sat_mat4_t projection, view_projection;
    turf_visible =
        sat_mat4_perspective(&projection, fov, SAT_FX16(SIZE*5/8)/(int)lines, near, far) == SAT_OK &&
        sat_mat4_multiply(&view_projection, &projection, view) == SAT_OK &&
        sat_vdp2_floor_from_view(&floor, &view_projection, eye, near, far,
                                 &turf[lower], scale) == SAT_OK;
    if (turf_visible && lower) {
        /* The table counts from the top of the screen. */
        turf[1].xst -= HALF*turf[1].dxst;
        turf[1].yst -= HALF*turf[1].dyst;
    }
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
    if (halves) {
        halves = 0;
        const sat_result_t result = configure();
        if (result != SAT_OK) return result;
    }
    const uint32_t table = TABLES + next_table*TABLE_STRIDE;
    if (turf_visible) {
        turf[0].coefficient_address = table + COEFFICIENTS;
        const sat_result_t result = sat_vdp2_rotation_write_coefficients(table + COEFFICIENTS,
                                                                         coefficients, LINES);
        if (result != SAT_OK) return result;
    } else {
        turf[0] = city;
        turf[0].coefficient_address = CITY_ONLY;
        turf[0].coefficient_step = SAT_FX16_ONE;
    }
    next_table ^= 1;
    return sat_vdp2_rotation_write_params(table, &turf[0], &city);
}

sat_result_t background_submit_halves(void)
{
    if (!halves) {
        halves = 1;
        const sat_result_t result = configure();
        if (result != SAT_OK) return result;
    }
    const uint32_t table = TABLES + next_table*TABLE_STRIDE;
    const sat_result_t result = sat_vdp2_rotation_write_coefficients(table + COEFFICIENTS, coefficients, LINES);
    if (result != SAT_OK) return result;
    for (unsigned i = 0; i < 2; ++i) {
        turf[i].coefficient_address = table + COEFFICIENTS;
        turf[i].coefficient_step = SAT_FX16_ONE;
    }
    next_table ^= 1;
    return sat_vdp2_rotation_write_params(table, &turf[0], &turf[1]);
}
