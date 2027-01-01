#include <saturn/saturn.h>
#include <saturn/scene.h>
#include <saturn/irq.h>
#include <saturn/parallel.h>
#include <saturn/fmt.h>
#include <saturn/color.h>
#include <saturn/vdp2_color_calc.h>
#include <saturn/vdp2_color_offset.h>
#include "audio.h"
#include "background.h"
#include "field_lines.h"
#include "palette.h"
#include "text.h"
#include "match.h"
#include "floor.h"
#include "sway.h"
#include "disc.h"
#include "music.h"
#include "raio.h"
#include "raio_lod.h"
#include "brasa.h"
#include "brasa_lod.h"
#include "stadium.h"

/* Pixels are half as wide as tall. The HUD and the camera work in square
   320 x 224 units. */
enum { WIDTH = 640, HEIGHT = 224, VIEW_WIDTH = 320, SCALE_X = WIDTH/VIEW_WIDTH, FACES = 1800 };
enum { MATERIALS = 64 };
/* Textures of the boards, in the order of stadium.obj. */
enum { SIDE_BLUE = 4, SIDE_ORANGE = 5, SIGN_ORANGE = 6, SIGN_BLUE = 14 };
enum { ARENA_FACES = STADIUM_FACE_COUNT + FLOOR_FACE_COUNT };
enum { HUD_COMMANDS = 128 };
enum { GEOMETRY_TIMEOUT = 60000, MAX_SIMULATION_STEPS = 8 };
typedef struct {
    sat_mesh_t mesh;
    sat_scene3d_instance_t instance;
    sat_scene3d_instance_binding_t binding;
    sat_scene3d_material_programs_t programs;
    sat_scene3d_material_program_t compiled[MATERIALS];
    sat_vdp1_texture_t textures[MATERIALS];
    sat_scene3d_material_t materials[MATERIALS];
} Model;
static Model stadium, floor_model, car, rival, reflection, distant_car, distant_rival;
static sat_vec3_t vertices[STADIUM_VERTEX_COUNT + FLOOR_VERTEX_COUNT +
                           RAIO_VERTEX_COUNT + BRASA_VERTEX_COUNT + 2*RAIO_LOD_VERTEX_COUNT +
                           BRASA_LOD_VERTEX_COUNT];
static uint16_t indices[FACES * 4];
static sat_scene3d_face_t faces[FACES];
static sat_scene3d_projected_face_t projected[FACES];
static uint32_t keys[FACES];
static uint16_t order[FACES], slots[FACES];
static sat_projected_vertex_t screen[STADIUM_VERTEX_COUNT];
static sat_vec3_t world[STADIUM_VERTEX_COUNT];
/* One scene for the whole screen. Two players share its buffers, half each: the
   second SH-2 starts on the lower view while the first one draws the upper. */
static sat_scene_t scenes[3], *scene;
/* The stadium with the floor panels, and without them. */
static sat_scene3d_prepare_batch_t arena_batches[2];
static int parallel_arena;
static sat_mat4_t car_matrix, ball_matrix;
static Sway sways[MAX_CARS];
enum { LEFT_WALL, RIGHT_WALL, CEILING };
static sat_mat4_t mirrors[3];
static Match match;
static sat_scene3d_instance_t football, distant_ball, markings[FIELD_LINE_SETS];
/* Of the first and of the second player. */
static int track_ball[2], rear_view[2];
static unsigned orbit;   /* Ticks of the camera of the main menu. */

/* The painter draws the passes in this order. */
enum { ARENA, MARKINGS, SHADOWS, OBJECTS };

enum { BALL_COLORS = 4, BALL_SHADES = 6 };

/* A palette framebuffer has no Gouraud shading, so each face takes one of a
   few fixed light levels. */
static void init_ball(sat_scene3d_instance_t *instance, sat_mesh_t *mesh,
                      uint16_t *paint, int segments, int rings)
{
    static const sat_aabb3_t bounds = {.half = {BALL_RADIUS,BALL_RADIUS,BALL_RADIUS}};
    static const uint16_t base_colors[BALL_COLORS] = {
        SAT_RGB555(30,31,31), SAT_RGB555(17,22,25),
        SAT_RGB555(3,7,13), SAT_RGB555(31,20,3)
    };
    static sat_scene3d_material_t colors[BALL_COLORS * BALL_SHADES];
    const sat_vec3_t origin = {0};
    SAT_PANIC_IF_ERROR(sat_mesh_build_sphere(mesh, &origin, BALL_RADIUS, segments, rings));
    SAT_PANIC_IF_ERROR(sat_mesh_weld_vertices(mesh,1,order,FACES));
    sat_vec3_t light = {SAT_FX16(-.35), SAT_FX16(.8), SAT_FX16(.48)};
    sat_vec3_normalize(&light, &light);
    for (int i = 0; i < mesh->face_count; ++i) {
        const int ring = i / segments, segment = i % segments;
        unsigned color = ring < rings/2 ? 0 : 1;
        if ((ring + segment/2) % 3 == 0) color = 2;
        if (segment % (segments/2) == 0 && (ring == rings/2-1 || ring == rings/2)) color = 3;
        /* On a sphere the middle of a face is also its normal. */
        sat_vec3_t normal = {0};
        for (int corner = 0; corner < 4; ++corner)
            sat_vec3_add(&normal, &normal, &mesh->vertices[mesh->indices[i*4 + corner]]);
        sat_vec3_normalize(&normal, &normal);
        const sat_fx16_t lit = (sat_vec3_dot(&normal, &light) + SAT_FX16_ONE) / 2;
        paint[i] = color*BALL_SHADES + SAT_CLAMP(lit*BALL_SHADES / SAT_FX16_ONE, 0, BALL_SHADES - 1);
    }
    for (unsigned i = 0; i < BALL_COLORS * BALL_SHADES; ++i) {
        const sat_fx16_t level = SAT_FX16(.55) + i % BALL_SHADES * SAT_FX16(.45) / (BALL_SHADES - 1);
        colors[i] = (sat_scene3d_material_t){
            .kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
            .rgb555 = palette_ink(sat_shade_rgb555(base_colors[i / BALL_SHADES], level))
        };
    }
    *instance = (sat_scene3d_instance_t){
        .mesh = mesh, .materials = colors, .material_count = BALL_COLORS * BALL_SHADES,
        .face_materials = paint, .world = &ball_matrix, .pass = OBJECTS,
        .cull_backfaces = SAT_SCENE3D_CULL_SCREEN, .bounds = &bounds
    };
}

static void init_football(void)
{
    static sat_mesh_t near_mesh, far_mesh;
    static sat_vec3_t near_vertices[12*9], far_vertices[8*5];
    static uint16_t near_indices[4*96], far_indices[4*32], near_paint[96], far_paint[32];
    SAT_PANIC_IF_ERROR(sat_mesh_init(&near_mesh,near_vertices,12*9,near_indices,96));
    SAT_PANIC_IF_ERROR(sat_mesh_init(&far_mesh,far_vertices,8*5,far_indices,32));
    init_ball(&football,&near_mesh,near_paint,12,8);
    init_ball(&distant_ball,&far_mesh,far_paint,8,4);
}

static void draw_box(int x, int y, int width, int height, uint16_t ink)
{
    SAT_PANIC_IF_ERROR(sat_draw_rect_screen(x*SCALE_X,y,width*SCALE_X,height,ink));
}

static void draw_label(const char *text, int center, int y, TextStyle style)
{
    text_draw(TEXT_SMALL,style,text,center*SCALE_X,y);
}

static void draw_number(unsigned value, int center, int y)
{
    char text[SAT_FMT_U32_MAX];
    uint16_t length;
    SAT_PANIC_IF_ERROR(sat_fmt_u32(value,text,sizeof(text),&length));
    text_draw(TEXT_NUMBER,TEXT_WHITE,text,center*SCALE_X,y);
}

enum { EDGE, PANEL, EMPTY, LOW, MIDDLE, FULL, TEAM_ORANGE, TEAM_BLUE, HUD_INKS };
static uint16_t hud_inks[HUD_INKS];

/* A dark plate with a one-line border and a coloured tab on its left. */
static void draw_plate(int x, int y, int width, int height, uint16_t tab)
{
    draw_box(x,y,width,height,hud_inks[EDGE]);
    draw_box(x+1,y+1,width-2,height-2,hud_inks[PANEL]);
    draw_box(x,y,3,height,tab);
}

static void draw_fuel(int x, int top, const Drive *driver, uint16_t tab)
{
    enum { SEGMENTS = 10, PITCH = 7 };
    draw_plate(x,top,SEGMENTS*PITCH + 10,20,tab);
    const unsigned percent = (unsigned)driver->fuel*100/MAX_FUEL;
    const char amount[] = {
        percent > 99 ? '1' : ' ', percent > 9 ? '0' + percent/10%10 : ' ', '0' + percent%10, '%', 0
    };
    draw_label("BOOST",x+24,top+2,TEXT_WHITE);
    draw_label(amount,x+63,top+2,TEXT_GOLD);
    /* One box per colour run keeps the gauge at a few commands: the gaps are
       drawn over the runs. */
    const int lit = (driver->fuel*SEGMENTS + MAX_FUEL - 1)/MAX_FUEL;
    const int ends[3] = {3,6,SEGMENTS};
    draw_box(x+6,top+12,SEGMENTS*PITCH,5,hud_inks[EMPTY]);
    for (int run = 0, start = 0; run < 3 && start < lit; start = ends[run++])
        draw_box(x+6 + start*PITCH,top+12,(SAT_MIN(lit,ends[run]) - start)*PITCH,5,hud_inks[LOW+run]);
    for (int i = 1; i <= lit; ++i)
        draw_box(x+5 + i*PITCH,top+12,1,5,hud_inks[PANEL]);
}

/* The main menu runs over a match between bots. */
typedef enum { MAIN_MENU, PLAYING, PAUSED } Screen;
enum { MAIN_TIME = MODE_COUNT, MAIN_ROWS };
enum { PAUSE_CONTINUE, PAUSE_RESTART, PAUSE_QUIT, PAUSE_ROWS };
static const uint8_t match_minutes[] = {1,2,3,5};
static struct {
    Screen screen;
    int main_row, pause_row;
    unsigned time;      /* Index into match_minutes. */
} menu;

/* Two players on two controllers get a view each, one above the other. */
static int split_screen(void)
{
    return match.mode == LOCAL && menu.screen != MAIN_MENU;
}

static void draw_clock(int center, int y)
{
    /* Whole seconds left, so that the clock only shows zero at the end. */
    const unsigned seconds = match.overtime ? match.clock/60 : (match.clock + 59)/60;
    const unsigned minutes = SAT_MIN(seconds/60,9u);
    const char text[] = {'+', '0' + minutes, ':', '0' + seconds%60/10, '0' + seconds%10, 0};
    const int hurry = match.overtime || seconds <= 10;
    text_draw(TEXT_NUMBER,hurry ? TEXT_GOLD : TEXT_WHITE,match.overtime ? text : text + 1,center*SCALE_X,y);
}

/* A band across the screen with a title and an optional line below it. It sits
   between the car and the far goal, where the ball bursts. */
static void draw_banner_at(int top, const char *title, const char *line, TextStyle style, uint16_t ink)
{
    enum { TALL = 52 };
    draw_box(0,top,VIEW_WIDTH,TALL,hud_inks[PANEL]);
    draw_box(0,top,VIEW_WIDTH,2,ink);
    draw_box(0,top + TALL - 2,VIEW_WIDTH,2,ink);
    text_draw(TEXT_TITLE,style,title,WIDTH/2,top+4);
    draw_label(line,VIEW_WIDTH/2,top+40,TEXT_WHITE);
}

static void draw_banner(const char *title, const char *line, TextStyle style, uint16_t ink)
{
    draw_banner_at(84,title,line,style,ink);
}

static void draw_rows(const char *const rows[], int count, int chosen, int left, int top)
{
    enum { ROW = 15 };
    draw_box(left,top-3 + chosen*ROW,VIEW_WIDTH - 2*left,13,hud_inks[EMPTY]);
    for (int i = 0; i < count; ++i)
        draw_label(rows[i],VIEW_WIDTH/2,top + i*ROW,i == chosen ? TEXT_GOLD : TEXT_WHITE);
}

static void draw_pause_menu(void)
{
    const int over = match.phase == OVER;
    const char *const rows[PAUSE_ROWS] = {"CONTINUE",over ? "REMATCH" : "RESTART","MAIN MENU"};
    /* A finished match has nothing to continue. */
    const int first = over ? PAUSE_RESTART : PAUSE_CONTINUE;
    enum { LEFT = 86, TOP = 58 };
    draw_plate(LEFT,TOP,VIEW_WIDTH - 2*LEFT,47 + 15*(PAUSE_ROWS - first),hud_inks[TEAM_BLUE]);
    text_draw(TEXT_TITLE,TEXT_WHITE,over ? "MENU" : "PAUSE",WIDTH/2,TOP+4);
    draw_rows(rows + first,PAUSE_ROWS - first,menu.pause_row - first,LEFT+8,TOP+42);
}

static void draw_main_menu(void)
{
    static const char *const hints[MAIN_ROWS] = {
        [CPU] = "YOU AGAINST THE CPU", [LOCAL] = "TWO CONTROLLERS ON ONE SCREEN",
        [TEAMS] = "YOU AND A MATE AGAINST TWO CARS", [PRACTICE] = "NO CLOCK AND ENDLESS BOOST",
        [MAIN_TIME] = "LENGTH OF A MATCH"
    };
    char time[] = "TIME < 0 MIN >";
    time[7] = '0' + match_minutes[menu.time];
    const char *const rows[MAIN_ROWS] = {
        [CPU] = "1 VS 1", [LOCAL] = "2 PLAYERS", [TEAMS] = "2 VS 2", [PRACTICE] = "PRACTICE", [MAIN_TIME] = time
    };
    enum { LEFT = 84, TOP = 92 };
    text_draw(TEXT_TITLE,TEXT_BLUE,"SATURN",WIDTH/2,16);
    text_draw(TEXT_TITLE,TEXT_ORANGE,"LEAGUE",WIDTH/2,50);
    draw_plate(LEFT,TOP,VIEW_WIDTH - 2*LEFT,84,hud_inks[TEAM_BLUE]);
    draw_rows(rows,MAIN_ROWS,menu.main_row,LEFT+8,TOP+9);
    draw_box(0,200,VIEW_WIDTH,13,hud_inks[PANEL]);
    draw_label(hints[menu.main_row],VIEW_WIDTH/2,203,TEXT_WHITE);
}

/* The colours of whoever is ahead: above zero for the blue side. */
static void draw_side_banner(int side, const char *title, const char *line)
{
    /* Under the scoreboard after a goal: the blast is in the middle. */
    draw_banner_at(match.phase == GOAL && !split_screen() ? 32 : 84,title,line,side > 0 ? TEXT_BLUE : TEXT_ORANGE,
                   hud_inks[side > 0 ? TEAM_BLUE : TEAM_ORANGE]);
}

static void draw_messages(void)
{
    if (menu.screen == PAUSED) {
        draw_pause_menu();
        return;
    }
    switch (match.phase) {
    case COUNTDOWN: {
        const char digit[] = {'0' + (match.timer + 59)/60, 0};
        if (match.overtime) draw_banner("OVERTIME","NEXT GOAL WINS",TEXT_GOLD,hud_inks[LOW]);
        text_draw(TEXT_COUNT,TEXT_GOLD,digit,WIDTH/2,match.overtime ? 32 : 66);
        break;
    }
    case PLAY:
        if (match.timer) text_draw(TEXT_COUNT,TEXT_GREEN,"GO!",WIDTH/2,66);
        break;
    case GOAL:
        if (match.mode == TEAMS)
            draw_side_banner(match.scorer,"GOAL!",match.scorer > 0 ? "YOUR TEAM SCORED" : "CPU TEAM SCORED");
        else draw_side_banner(match.scorer,"GOAL!",
                         match.mode == LOCAL ? (match.scorer > 0 ? "PLAYER 1 SCORED" : "PLAYER 2 SCORED")
                                             : (match.scorer > 0 ? "YOU SCORED" : "CPU SCORED"));
        break;
    case OVER: {
        const int leader = match_leader(&match);
        draw_side_banner(leader,match.mode == LOCAL ? (leader > 0 ? "P1 WINS" : "P2 WINS")
                                                    : (leader > 0 ? "YOU WIN" : "CPU WINS"),
                         "PRESS START");
        break;
    }
    }
}

/* One small scoreboard on the line between the views, clear of both cars and
   both goals. */
static void draw_split_hud(void)
{
    enum { CLOCK = 29, SCORE = 25, WIDE = 2*(CLOCK + SCORE), LEFT = 6, CENTER = LEFT + WIDE/2, TALL = 22,
           TOP = (HEIGHT - TALL)/2, GAUGE = 200 };
    const uint16_t orange = hud_inks[TEAM_ORANGE], blue = hud_inks[TEAM_BLUE];
    draw_box(0,HEIGHT/2 - 1,VIEW_WIDTH,2,hud_inks[PANEL]);
    draw_box(LEFT,TOP,SCORE,TALL,blue);
    draw_box(LEFT + SCORE,TOP,2*CLOCK,TALL,hud_inks[PANEL]);
    draw_box(LEFT + WIDE - SCORE,TOP,SCORE,TALL,orange);
    draw_number(match.ball.blue,LEFT + SCORE/2,TOP+1);
    draw_number(match.ball.orange,LEFT + WIDE - SCORE/2,TOP+1);
    draw_clock(CENTER,TOP+1);
    draw_fuel(230,GAUGE - HEIGHT/2 - 1,&match.cars[BLUE],blue);
    draw_fuel(230,GAUGE,&match.cars[ORANGE],orange);
}

static void draw_hud(void)
{
    if (!hud_inks[EDGE]) {
        static const uint16_t colors[HUD_INKS] = {
            SAT_RGB555(11,16,23), SAT_RGB555(2,4,9), SAT_RGB555(6,8,13),
            SAT_RGB555(31,12,4), SAT_RGB555(31,24,6), SAT_RGB555(12,29,27),
            SAT_RGB555(31,12,2), SAT_RGB555(3,21,31)
        };
        for (unsigned i = 0; i < HUD_INKS; ++i) hud_inks[i] = palette_ink(colors[i]);
    }
    if (menu.screen == MAIN_MENU) {
        draw_main_menu();
        return;
    }
    const uint16_t orange = hud_inks[TEAM_ORANGE], blue = hud_inks[TEAM_BLUE];
    if (split_screen()) {
        draw_split_hud();
        draw_messages();
        return;
    }
    /* Name, score, clock, score, name. */
    enum { MIDDLE_X = VIEW_WIDTH/2, TOP = 4, TALL = 24, CLOCK = 31, SCORE = 27, HALF = CLOCK + SCORE + 33 };
    draw_box(MIDDLE_X - HALF,TOP,2*HALF,TALL,hud_inks[EDGE]);
    draw_box(MIDDLE_X - HALF + 1,TOP+2,2*HALF - 2,TALL-3,hud_inks[PANEL]);
    draw_box(MIDDLE_X - HALF,TOP,HALF,2,orange);
    draw_box(MIDDLE_X,TOP,HALF,2,blue);
    draw_box(MIDDLE_X - CLOCK - SCORE,TOP+2,SCORE,TALL-3,orange);
    draw_box(MIDDLE_X + CLOCK,TOP+2,SCORE,TALL-3,blue);
    draw_number(match.ball.orange,MIDDLE_X - CLOCK - SCORE/2,TOP+3);
    draw_number(match.ball.blue,MIDDLE_X + CLOCK + SCORE/2 + 1,TOP+3);
    draw_label(match.mode == LOCAL ? "P2" : match.mode == PRACTICE ? "-" : "CPU",
               MIDDLE_X - HALF + 17,TOP+9,TEXT_ORANGE);
    draw_label(match.mode == LOCAL ? "P1" : "YOU",MIDDLE_X + HALF - 16,TOP+9,TEXT_BLUE);
    if (match.mode == PRACTICE) draw_label("FREE",MIDDLE_X,TOP+9,TEXT_WHITE);
    else draw_clock(MIDDLE_X,TOP+3);
    enum { GAUGE = 200 };
    if (match.partner) draw_fuel(10,GAUGE,&match.cars[BLUE_MATE],blue);
    draw_fuel(230,GAUGE,&match.cars[BLUE],blue);
    draw_messages();
}

/* The most common opaque colour of a texture region. The average would turn
   turf crossed by a white line pale instead of green. */
static uint16_t dominant_color(const sat_model_texture_asset_t *source,
                               unsigned x, unsigned y, unsigned width, unsigned height)
{
    uint16_t count[256] = {0};
    for (unsigned row = y; row < y + height; ++row)
        for (unsigned col = x; col < x + width; ++col)
            ++count[source->pixels[row * source->width + col]];
    unsigned best = 0;
    for (unsigned i = 1; i < 256; ++i)
        if (count[i] > count[best] && (shared_palette[i] & 0x7fffu))
            best = i;
    return 0x8000u | best;
}

/* VDP1 cannot clip a distorted sprite. A panel crossing the near plane is
   split into a grid, and only the cells actually cut become solid polygons in
   their own colour. Panels too small to split still get a solid fallback;
   without one the painter drops the whole panel. */
enum { GRID = 4 };
static const uint16_t no_fill[GRID * GRID];
static sat_indexed_tiled_quad3_t turf[FLOOR_TEXTURE_COUNT], turf_split[FLOOR_TEXTURE_COUNT];
static sat_indexed_tiled_quad3_t walls[STADIUM_TEXTURE_COUNT], wall_split[STADIUM_TEXTURE_COUNT];
/* The same walls in 2 x 2 cells, for when they are far to the side. */
static sat_indexed_tiled_quad3_t wall_halves[STADIUM_TEXTURE_COUNT];

static void split_texture(sat_indexed_tiled_quad3_t *region, const sat_vdp1_texture_t *full,
                          const sat_model_texture_asset_t *source, unsigned grid)
{
    static sat_vdp1_texture_t cells[(FLOOR_TEXTURE_COUNT + STADIUM_TEXTURE_COUNT) * GRID*GRID + STADIUM_TEXTURE_COUNT * 4];
    static uint16_t colors[sizeof(cells) / sizeof(*cells)];
    static uint8_t scratch[64 * 32];
    static unsigned used;
    const unsigned width = source->width / grid, height = source->height / grid;
    *region = (sat_indexed_tiled_quad3_t){
        .full = full, .grid = grid, .cells = &cells[used], .cell_rgb555 = &colors[used]
    };
    SAT_PANIC_IF_ERROR(sat_upload_indexed8_grid(
        source->pixels, source->width, source->height, source->width,
        full->palette, grid, &cells[used], scratch, sizeof(scratch), NULL, NULL));
    for (unsigned k = 0; k < grid * grid; ++k)
        colors[used++] = dominant_color(source, k % grid * width, k / grid * height,
                                        width, height);
}

static void prepare_arena_material(Model *model, unsigned i,
                                   const sat_model_texture_asset_t *source)
{
    const sat_vdp1_texture_t *full = &model->textures[i];
    sat_scene3d_material_t *material = &model->materials[i];
    unsigned pixel = 1;
    while (pixel < source->pixel_count && source->pixels[pixel] == source->pixels[0])
        ++pixel;
    if (pixel == source->pixel_count) {
        material->kind = SAT_SCENE3D_INDEXED_SOLID;
    } else if (model == &floor_model) {
        split_texture(&turf[i], full, source, GRID);
        turf_split[i] = turf[i];
        material->kind = SAT_SCENE3D_INDEXED_TILED;
        material->tiled = &turf[i];
    } else if (source->width % (8 * GRID) == 0 && source->height % GRID == 0) {
        split_texture(&walls[i], full, source, GRID);
        split_texture(&wall_halves[i], full, source, 2);
        wall_halves[i].cell_rgb555 = no_fill;
        wall_split[i] = walls[i];
        material->kind = SAT_SCENE3D_INDEXED_TILED;
        material->tiled = &walls[i];
    } else {
        material->rgb555 = dominant_color(source, 0, 0, source->width, source->height);
    }
}

/* The painter still splits a cut panel that ends up off screen. Give it the
   smallest valid grid, with no solid fills. Its cells borrow the start of the
   full texture because none of them can be seen. */
static void hide_panel(sat_indexed_tiled_quad3_t *region, sat_vdp1_texture_t cells[4])
{
    for (unsigned i = 0; i < 4; ++i) {
        cells[i] = *region->full;
        cells[i].width /= 2;
        cells[i].height /= 2;
    }
    region->grid = 2;
    region->cells = cells;
    region->cell_rgb555 = no_fill;
}

/* Whether a wall panel between two ground points reaches the view and has to be
   split, because it touches the eye plane or ends too far off the screen. The margins cover its height seen by a camera that
   looks slightly up or down. */
static int cut_panel_shows(const sat_vec3_t *eye, const sat_vec3_t *forward, const sat_mat4_t *view,
                           sat_fx16_t tan_x, sat_fx16_t x0, sat_fx16_t z0, sat_fx16_t x1, sat_fx16_t z1)
{
    const sat_fx16_t x[2] = {x0 - eye->x, x1 - eye->x}, z[2] = {z0 - eye->z, z1 - eye->z};
    sat_fx16_t ahead[2], across[2];
    for (int i = 0; i < 2; ++i) {
        ahead[i] = sat_fx16_mul(x[i],forward->x) + sat_fx16_mul(z[i],forward->z);
        across[i] = sat_fx16_mul(x[i],view->m[0]) + sat_fx16_mul(z[i],view->m[2]);
    }
    const int far = ahead[1] > ahead[0];
    if (ahead[far] < -SAT_FX16(10)) return 0;
    if (ahead[!far] > SAT_FX16(30) &&
        sat_fx16_abs(across[!far]) < sat_fx16_mul(ahead[!far],tan_x)) return 0;
    /* Going forward along the panel its bearing only gets closer to the axis. */
    return (across[0] > 0) != (across[1] > 0) ||
           sat_fx16_abs(across[far]) < sat_fx16_mul(ahead[far] + SAT_FX16(10),tan_x) + SAT_FX16(4);
}

/* Clipping a cut cell to a solid costs far more than drawing a whole one, and
   most cut cells lie outside the view. A cell without a colour is skipped, so
   only the ones that can reach the screen keep theirs. */
static void select_arena_detail(const sat_vec3_t *eye, const sat_vec3_t *forward,
                                const sat_mat4_t *view, int focal, int height, int floor_panels)
{
    enum { PLANES = 5, CUT_PANELS = 6 };
    static uint16_t visible[FLOOR_TEXTURE_COUNT][GRID * GRID];
    static sat_vdp1_texture_t turf_stub[FLOOR_TEXTURE_COUNT][4], wall_stub[CUT_PANELS][4];
    /* Half the diagonal of a turf cell. */
    const sat_fx16_t radius = SAT_FX16(8.3);
    const sat_fx16_t tan_x = SAT_FX16(VIEW_WIDTH/2) / focal, tan_y = height/2*SAT_FX16_ONE / focal;
    /* Outward normals of the side planes, left unnormalized, and of the eye
       plane. slack bounds their length. */
    const sat_fx16_t slack[PLANES] = {
        SAT_FX16_ONE + tan_x, SAT_FX16_ONE + tan_x,
        SAT_FX16_ONE + tan_y, SAT_FX16_ONE + tan_y, SAT_FX16_ONE
    };
    sat_vec3_t outward[PLANES];
    for (unsigned p = 0; p < 4; ++p) {
        const sat_fx16_t *axis = &view->m[p < 2 ? 0 : 4];
        const int sign = p & 1 ? -1 : 1;
        const sat_fx16_t tangent = p < 2 ? tan_x : tan_y;
        outward[p] = (sat_vec3_t){
            sign*axis[0] - sat_fx16_mul(forward->x,tangent),
            sign*axis[1] - sat_fx16_mul(forward->y,tangent),
            sign*axis[2] - sat_fx16_mul(forward->z,tangent)
        };
    }
    sat_vec3_scale(&outward[4], forward, -SAT_FX16_ONE);

    for (unsigned face = 0; floor_panels && face < FLOOR_FACE_COUNT; ++face) {
        const uint16_t *corner = &floor_model.mesh.indices[face * 4];
        const sat_vec3_t *a = &floor_model.mesh.vertices[corner[0]];
        const sat_vec3_t *b = &floor_model.mesh.vertices[corner[2]];
        const unsigned i = floor_asset.face_texture_indices[face];
        turf[i] = turf_split[i];

        /* Only a panel straddling the eye plane is ever split. */
        sat_vec3_t middle = {(a->x+b->x)/2 - eye->x, (a->y+b->y)/2 - eye->y, (a->z+b->z)/2 - eye->z};
        if (sat_fx16_abs(sat_vec3_dot(&middle,forward)) > SAT_FX16(34)) continue;
        const uint16_t *colors = turf[i].cell_rgb555;
        sat_vec3_t across, down, start;
        sat_vec3_sub(&across, &floor_model.mesh.vertices[corner[1]], a);
        sat_vec3_sub(&down, &floor_model.mesh.vertices[corner[3]], a);
        sat_vec3_sub(&start, a, eye);
        sat_fx16_t row_start[PLANES], col_step[PLANES], row_step[PLANES];
        for (unsigned p = 0; p < PLANES; ++p) {
            col_step[p] = sat_vec3_dot(&across,&outward[p]) / GRID;
            row_step[p] = sat_vec3_dot(&down,&outward[p]) / GRID;
            row_start[p] = sat_vec3_dot(&start,&outward[p]) + (col_step[p] + row_step[p])/2
                           - sat_fx16_mul(radius,slack[p]);
        }
        int shown = 0;
        for (int row = 0, k = 0; row < GRID; ++row) {
            sat_fx16_t side[PLANES];
            for (unsigned p = 0; p < PLANES; ++p) {
                side[p] = row_start[p];
                row_start[p] += row_step[p];
            }
            for (int col = 0; col < GRID; ++col, ++k) {
                int outside = 0;
                for (unsigned p = 0; p < PLANES; ++p) {
                    outside |= side[p] > 0;
                    side[p] += col_step[p];
                }
                visible[i][k] = outside ? 0 : colors[k];
                shown |= !outside;
            }
        }
        turf[i].cell_rgb555 = visible[i];
        if (!shown) hide_panel(&turf[i], turf_stub[i]);
    }

    /* The wall panels that need splitting are mostly beside the camera, out of
       view. Panels share one texture per team, so a texture keeps its cells when
       any of its cut panels shows. The material order comes from stadium.obj. */
    enum { RAMP, SIDE, END };
    static const struct { uint8_t texture, place; int8_t team; } cut[CUT_PANELS] = {
        {0,RAMP,1}, {1,RAMP,-1}, {SIDE_BLUE,SIDE,1}, {SIDE_ORANGE,SIDE,-1}, {SIGN_BLUE,END,1}, {SIGN_ORANGE,END,-1}
    };
    const int level = view->m[5] > SAT_FX16(.9);
    /* A cell that cannot be drawn whole shows only when its wall is closer than
       about the length of the cell. Farther away large cells without solid
       fills look the same and cost a quarter as much. */
    const sat_fx16_t reach = SAT_FX16_ONE + sat_fx16_mul(tan_x,tan_x)/2;
    const sat_fx16_t side_gap = ARENA_HALF_WIDTH - sat_fx16_abs(eye->x);
    const int close[] = {
        [RAMP] = side_gap - ARENA_RADIUS < 30*reach, [SIDE] = side_gap < 53*reach,
        [END] = ARENA_HALF_LENGTH - sat_fx16_abs(eye->z) < 44*reach
    };
    for (unsigned k = 0; k < CUT_PANELS; ++k) {
        const unsigned i = cut[k].texture;
        const int z_sign = -cut[k].team;
        int shown = !level;
        for (int side = -1; side <= 1 && !shown; side += 2) {
            if (cut[k].place == END) {
                shown = cut_panel_shows(eye,forward,view,tan_x, side*GOAL_HALF_WIDTH,z_sign*ARENA_HALF_LENGTH,
                                        side*ARENA_HALF_WIDTH,z_sign*ARENA_HALF_LENGTH);
                continue;
            }
            const int panels = cut[k].place == RAMP ? 4 : 2;
            const sat_fx16_t x = side*(cut[k].place == RAMP ? ARENA_HALF_WIDTH - ARENA_RADIUS : ARENA_HALF_WIDTH);
            const sat_fx16_t length = z_sign*ARENA_HALF_LENGTH/panels;
            for (int n = 0; n < panels && !shown; ++n)
                shown = cut_panel_shows(eye,forward,view,tan_x, x,n*length,x,(n+1)*length);
        }
        walls[i] = wall_split[i];
        if (!shown) hide_panel(&walls[i], wall_stub[k]);
        else if (level && !close[cut[k].place]) walls[i] = wall_halves[i];
    }
}

/* Rewrite a texture in shared palette codes. The result lasts until the next
   call. The reflection is dimmed toward the colour of the glass. */
static void recolor_texture(sat_model_texture_asset_t *out, const sat_model_asset_t *asset,
                            unsigned index, int dim)
{
    static uint8_t pixels[8192];
    uint8_t codes[256] = {0};
    const sat_model_texture_asset_t *source = &asset->textures[index];
    const uint16_t *palette = asset->palettes_rgb555 + 256 * source->palette_slot;
    SAT_PANIC_IF_ERROR(source->pixel_count <= sizeof(pixels) ? SAT_OK : SAT_ERR_CAPACITY);
    for (unsigned i = 0; i < source->pixel_count; ++i) {
        const uint8_t texel = source->pixels[i];
        if (!codes[texel]) {
            uint16_t color = palette[texel];
            if (dim) color = ((color & 0x7bdeu) >> 1) + ((SAT_RGB555(4,6,12) & 0x7bdeu) >> 1);
            codes[texel] = palette_code(color);
        }
        pixels[i] = codes[texel];
    }
    *out = *source;
    out->pixels = pixels;
}

static void load_model(Model *model, const sat_model_asset_t *asset, uint16_t pass)
{
    static unsigned vertex_start, face_start;
    SAT_PANIC_IF_ERROR(sat_model_validate(asset));
    SAT_PANIC_IF_ERROR(asset->texture_count <= MATERIALS ? SAT_OK : SAT_ERR_CAPACITY);
    SAT_PANIC_IF_ERROR(sat_mesh_init(&model->mesh, vertices + vertex_start, asset->vertex_count,
                                     indices + face_start * 4, asset->face_count));
    vertex_start += asset->vertex_count;
    face_start += asset->face_count;
    SAT_PANIC_IF_ERROR(sat_model_copy_to_mesh(asset, &model->mesh));
    if (model == &reflection) {
        /* The reflection reverses handedness. Fix the winding before binding. */
        for (unsigned i = 0; i < asset->face_count * 4u; i += 4) {
            model->mesh.indices[i + 1] = asset->indices[i + 3];
            model->mesh.indices[i + 3] = asset->indices[i + 1];
        }
    }
    for (unsigned i=0; i<asset->texture_count; ++i) {
        sat_model_texture_asset_t texture;
        recolor_texture(&texture, asset, i, model == &reflection);
        SAT_PANIC_IF_ERROR(sat_tex_upload_indexed8_pixels(&model->textures[i], texture.pixels,
                                                          texture.width, texture.height, 0));
        model->materials[i].kind = SAT_SCENE3D_INDEXED_TEXTURED;
        model->materials[i].texture = &model->textures[i];
        model->materials[i].color_calc_slot = SAT_INDEXED_SOLID_OPAQUE;
        model->materials[i].sprite_flags = SAT_SPRITE_FLAG_OPAQUE |
            (model == &reflection ? SAT_SPRITE_FLAG_MESH : 0);
        if (model == &stadium || model == &floor_model)
            prepare_arena_material(model, i, &texture);
    }
    if (model == &stadium || model == &floor_model) {
        /* Adjacent panels share positions but have independent textures. */
        /* The tolerance is exclusive, so one fixed-point unit matches exactly. */
        SAT_PANIC_IF_ERROR(sat_mesh_weld_vertices(&model->mesh,1,order,FACES));
    }
    model->instance = (sat_scene3d_instance_t){
        .mesh = &model->mesh, .materials = model->materials,
        .material_count = asset->texture_count, .face_materials = asset->face_texture_indices,
        .pass = pass, .cull_backfaces = SAT_SCENE3D_CULL_SCREEN
    };
    SAT_PANIC_IF_ERROR(sat_scene3d_instance_binding_init(&model->binding,&model->mesh,
                       model->materials,asset->texture_count,asset->face_texture_indices));
    SAT_PANIC_IF_ERROR(sat_scene3d_material_programs_init(&model->programs,model->materials,
                       asset->texture_count,model->compiled,MATERIALS));
    model->binding.programs = &model->programs;
    model->instance.validated_binding = &model->binding;
}

static void draw_model(Model *model)
{
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(scene, &model->instance,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
}

static void draw_markings(FieldLines set)
{
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(scene,&markings[set],
                         SAT_SCENE3D_SLOT_INHERIT,screen,world));
}

static void init_arena_batch(void)
{
    static uint32_t arena_keys[ARENA_FACES];
    static sat_projected_vertex_t stadium_screen[STADIUM_VERTEX_COUNT];
    static sat_projected_vertex_t floor_screen[FLOOR_VERTEX_COUNT];
    static const sat_scene3d_prepare_item_t items[] = {
        {&stadium.instance,stadium_screen,NULL,SAT_SCENE3D_SLOT_INHERIT,0,NULL},
        {&floor_model.instance,floor_screen,NULL,SAT_SCENE3D_SLOT_INHERIT,0,NULL}
    };
    const sat_parallel_config_t config = {SAT_PARALLEL_AUTO,NULL,0,0,GEOMETRY_TIMEOUT};
    if (sat_scene3d_prepare_parallel_register() != SAT_OK ||
        sat_parallel_init(&config) != SAT_OK || !sat_parallel_slave_available()) return;
    for (unsigned i = 0; i < 3; ++i)
        SAT_PANIC_IF_ERROR(sat_scene3d_faces_use_projected_indices(&scenes[i].faces,
                             slots + (i == LOWER_HALF ? FACES/2 : 0),i == WHOLE_SCREEN ? FACES : FACES/2));
    for (unsigned i = 0; i < 2; ++i) {
        SAT_PANIC_IF_ERROR(sat_scene3d_prepare_batch_init(&arena_batches[i],items,
                           2 - i,faces,arena_keys,ARENA_FACES));
        arena_batches[i].dispatch = SAT_SCENE3D_PREPARE_DISPATCH_RUNTIME;
    }
    parallel_arena = 1;
}

/* Heights of the hubs of the two car models (tools/make_cars.py). */
#define RAIO_HUB SAT_FX16(.399444)
#define BRASA_HUB SAT_FX16(.427975)

static void animate_wheels(Model *model, const Drive *driver, const sat_vec3_t *original, sat_fx16_t hub_y)
{
    /* The exported wheel hubs are at +/- .84, hub_y, +/- .94 in model space. */
    sat_fx16_t spin_sin[4], spin_cos[4], steer_sin[4], steer_cos[4];
    sat_fx16_t compression = 0;
    int contacts = 0;
    for (int i=0; i<4; ++i) {
        const Wheel *wheel = &driver->wheels[i];
        sat_fx16_t angle = sat_fx16_mul(wheel->spin, SAT_FX16(57.29578));
        spin_sin[i] = sat_sin_deg(angle);
        spin_cos[i] = sat_cos_deg(angle);
        steer_sin[i] = sat_sin_deg(wheel->steering);
        steer_cos[i] = sat_cos_deg(wheel->steering);
        if (wheel->contact) {
            compression += wheel->compression;
            ++contacts;
        }
    }
    if (contacts) compression /= contacts;
    const Sway *sway = &sways[driver - match.cars];
    for (unsigned i=0; i<model->mesh.vertex_count; ++i) {
        const sat_vec3_t source = original[i];
        if (sat_fx16_abs(source.x) < SAT_FX16(.67) ||
            sat_fx16_abs(sat_fx16_abs(source.z) - SAT_FX16(.94)) > hub_y + SAT_FX16(.02) ||
            source.y > 2*hub_y + SAT_FX16(.02)) {
            /* The body: it rides on the springs. */
            model->mesh.vertices[i] = (sat_vec3_t){source.x, source.y + sway_rise(sway,source.x,source.z), source.z};
            continue;
        }
        unsigned index = (source.x > 0) + 2*(source.z < 0);
        const Wheel *wheel = &driver->wheels[index];
        sat_fx16_t hub_x = source.x > 0 ? SAT_FX16(.84) : SAT_FX16(-.84);
        sat_fx16_t hub_z = source.z > 0 ? SAT_FX16(.94) : SAT_FX16(-.94);
        sat_fx16_t c = spin_cos[index], s = spin_sin[index];
        sat_fx16_t y = source.y - hub_y, z = source.z - hub_z;
        sat_fx16_t rolled_z = sat_fx16_mul(z,c) + sat_fx16_mul(y,s);
        sat_fx16_t x = source.x - hub_x;
        c = steer_cos[index];
        s = steer_sin[index];
        model->mesh.vertices[i] = (sat_vec3_t){
            hub_x + sat_fx16_mul(x,c) + sat_fx16_mul(rolled_z,s),
            hub_y + sat_fx16_mul(y,spin_cos[index]) - sat_fx16_mul(z,spin_sin[index])
                + wheel->compression - compression,
            hub_z + sat_fx16_mul(rolled_z,c) - sat_fx16_mul(x,s)
        };
    }
}

/* Mirror the world coordinate perpendicular to the glass. */
static void init_mirror(void)
{
    const sat_vec3_t side = {SAT_FX16_ONE, 0, 0};
    const sat_vec3_t up = {0, SAT_FX16_ONE, 0};
    const sat_vec3_t left = {-ARENA_HALF_WIDTH, 0, 0};
    const sat_vec3_t right = {ARENA_HALF_WIDTH, 0, 0};
    const sat_vec3_t roof = {0, ARENA_HEIGHT, 0};
    SAT_PANIC_IF_ERROR(sat_mat4_reflection(&mirrors[LEFT_WALL], &left, &side));
    SAT_PANIC_IF_ERROR(sat_mat4_reflection(&mirrors[RIGHT_WALL], &right, &side));
    SAT_PANIC_IF_ERROR(sat_mat4_reflection(&mirrors[CEILING], &roof, &up));
    load_model(&reflection,&raio_lod_asset,MARKINGS);
}

static void draw_reflection(void)
{
    const sat_vec3_t center = match.cars[BLUE].center;
    const sat_fx16_t side = sat_fx16_abs(center.x);
    const sat_fx16_t height = center.y;
    unsigned pane;
    sat_fx16_t gap, edge;
    if (height >= ARENA_HEIGHT - ARENA_RADIUS && side < ARENA_HALF_WIDTH - ARENA_RADIUS) {
        pane = CEILING;
        gap = ARENA_HEIGHT - height;
        edge = ARENA_HALF_WIDTH - ARENA_RADIUS - side;
    } else if (side >= ARENA_HALF_WIDTH - ARENA_RADIUS && height > ARENA_RADIUS && height < ARENA_HEIGHT - ARENA_RADIUS) {
        pane = center.x > 0 ? RIGHT_WALL : LEFT_WALL;
        gap = ARENA_HALF_WIDTH - side;
        edge = ARENA_HEIGHT/2 - ARENA_RADIUS - sat_fx16_abs(height - ARENA_HEIGHT/2);
    } else {
        return;
    }
    /* The mesh pattern cannot fade. Drop the image near the curved joins and
       away from the pane. */
    if (gap >= SAT_FX16(4) || edge < SAT_FX16(.5))
        return;
    sat_mat4_t reflected;
    SAT_PANIC_IF_ERROR(sat_mat4_multiply(&reflected, &mirrors[pane], &car_matrix));
    sat_scene3d_instance_t image = reflection.instance;
    image.world = &reflected;
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(scene, &image, SAT_SCENE3D_SLOT_INHERIT, screen, world));
}

/* A dithered octagon on the ground. The VDP1 cannot blend in this mode. */
static void draw_shadow(const sat_vec3_t *center, const sat_vec3_t *right, const sat_vec3_t *forward,
                        sat_fx16_t half_width, sat_fx16_t half_length)
{
    static sat_scene3d_material_t shade = {
        .kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
        .sprite_flags = SAT_SPRITE_FLAG_MESH
    };
    if (!shade.rgb555) shade.rgb555 = palette_ink(SAT_RGB555(1,4,4));
    /* Left and right corner of four rows, from front to back. */
    sat_vec3_t rows[4][2];
    for (int row = 0; row < 4; ++row) {
        const sat_fx16_t along = row == 0 ? half_length : row == 1 ? half_length*5/8
                               : row == 2 ? -half_length*5/8 : -half_length;
        const sat_fx16_t across = row == 0 || row == 3 ? half_width*5/8 : half_width;
        for (int side = 0; side < 2; ++side) {
            sat_vec3_t step;
            sat_vec3_scale(&step,forward,along);
            sat_vec3_add(&rows[row][side],center,&step);
            sat_vec3_scale(&step,right,side ? across : -across);
            sat_vec3_add(&rows[row][side],&rows[row][side],&step);
        }
    }
    for (int row = 0; row < 3; ++row) {
        const sat_quad3_t strip = {{rows[row][0],rows[row][1],rows[row+1][1],rows[row+1][0]}};
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&strip,&shade,SHADOWS));
    }
}

/* Shadows shrink with height and fall on the flat ground only: no shadow while
   the object is over a ramp, unless the car is driving on that surface. */
enum { SHADOW_LIFT = SAT_FX16(.04), SHADOW_CEILING = SAT_FX16(32) };
static int over_ground(const sat_vec3_t *point)
{
    return sat_fx16_abs(point->x) < ARENA_HALF_WIDTH - ARENA_RADIUS &&
           sat_fx16_abs(point->z) < ARENA_HALF_LENGTH && point->y < SHADOW_CEILING;
}

static sat_fx16_t shadow_scale(sat_fx16_t height)
{
    return SAT_FX16_ONE - sat_fx16_mul(SAT_MAX(height,0),SAT_FX16(.6/32));
}

static void draw_car_shadow(const Drive *driver)
{
    sat_vec3_t center = driver->position, forward = driver->forward, right, lift;
    sat_vec3_t up = driver->up;
    sat_fx16_t scale = SAT_FX16_ONE;
    if (driver->airborne) {
        if (!over_ground(&center)) return;
        scale = shadow_scale(center.y);
        center.y = 0;
        forward.y = 0;
        /* A car standing on its nose has no heading: use its roof instead. */
        if (sat_vec3_length(&forward) < SAT_FX16(.2)) forward = (sat_vec3_t){up.x,0,up.z};
        sat_vec3_normalize(&forward,&forward);
        up = (sat_vec3_t){0,SAT_FX16_ONE,0};
    }
    sat_vec3_cross(&right,&up,&forward);
    sat_vec3_scale(&lift,&up,SHADOW_LIFT);
    sat_vec3_add(&center,&center,&lift);
    draw_shadow(&center,&right,&forward,sat_fx16_mul(scale,SAT_FX16(1)),sat_fx16_mul(scale,SAT_FX16(1.75)));
}

static void draw_ball_shadow(void)
{
    if (!over_ground(&match.ball.position)) return;
    const sat_vec3_t center = {match.ball.position.x,SHADOW_LIFT,match.ball.position.z};
    const sat_vec3_t right = {SAT_FX16_ONE,0,0}, forward = {0,0,SAT_FX16_ONE};
    const sat_fx16_t radius = sat_fx16_mul(shadow_scale(match.ball.position.y - BALL_RADIUS),SAT_FX16(1.9));
    draw_shadow(&center,&right,&forward,radius,radius);
}

/* A plate on the ground and, while the pad is ready, a crystal above it that
   still reads from across the pitch. */
static void draw_pads(const sat_mat4_t *view)
{
    static sat_scene3d_material_t inks[3] = {
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE}
    };
    if (!inks[0].rgb555) {
        inks[0].rgb555 = palette_ink(SAT_RGB555(8,9,11));
        inks[1].rgb555 = palette_ink(SAT_RGB555(31,24,6));
        inks[2].rgb555 = palette_ink(SAT_RGB555(31,30,18));
    }
    const sat_fx16_t size = SAT_FX16(3), lift = SAT_FX16(.05);
    for (unsigned i = 0; i < PAD_COUNT; ++i) {
        const sat_vec3_t at = pad_places[i];
        const int ready = !match.pads[i];
        const sat_quad3_t plate = {{{at.x-size,lift,at.z},{at.x,lift,at.z+size},
                                    {at.x+size,lift,at.z},{at.x,lift,at.z-size}}};
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&plate,&inks[ready],MARKINGS));
        if (!ready) continue;
        /* Turned to the camera around the vertical axis, two tones. */
        const sat_fx16_t x = sat_fx16_mul(view->m[0],SAT_FX16(1.1)), z = sat_fx16_mul(view->m[2],SAT_FX16(1.1));
        const sat_fx16_t low = SAT_FX16(1.2), middle = SAT_FX16(2.9), high = SAT_FX16(4.6);
        for (int side = -1; side <= 1; side += 2) {
            const sat_quad3_t half = {{{at.x,high,at.z},{at.x + side*x,middle,at.z + side*z},
                                       {at.x,low,at.z},{at.x,middle,at.z}}};
            SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&half,&inks[side > 0 ? 1 : 2],OBJECTS));
        }
    }
}

/* The ball bursts where it went in. */
static void draw_burst(const sat_mat4_t *view)
{
    enum { SPARKS = 12, LASTS = 70 };
    static sat_scene3d_material_t inks[3] = {
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE}
    };
    const int age = GOAL_TICKS - match.timer;
    if (age >= LASTS) return;
    if (!inks[0].rgb555) {
        inks[0].rgb555 = palette_ink(SAT_RGB555(31,12,2));
        inks[1].rgb555 = palette_ink(SAT_RGB555(31,30,18));
        inks[2].rgb555 = palette_ink(SAT_RGB555(3,21,31));
    }
    const sat_vec3_t right = {view->m[0],view->m[1],view->m[2]}, up = {view->m[4],view->m[5],view->m[6]};
    const sat_fx16_t size = SAT_FX16(2.4)*(LASTS - age)/LASTS;
    /* Fast at first, then drifting. */
    const sat_fx16_t far = SAT_FX16(20)*age/LASTS*(2*LASTS - age)/LASTS;
    for (int i = 0; i < SPARKS; ++i) {
        const sat_fx16_t angle = SAT_FX16(360)/SPARKS*i;
        const sat_fx16_t reach = i % 2 ? far : far*5/8;
        sat_vec3_t at = match.ball.position, step;
        sat_vec3_scale(&step,&right,sat_fx16_mul(reach,sat_cos_deg(angle)));
        sat_vec3_add(&at,&at,&step);
        sat_vec3_scale(&step,&up,sat_fx16_mul(reach,sat_sin_deg(angle)));
        sat_vec3_add(&at,&at,&step);
        sat_vec3_t across, rise;
        sat_vec3_scale(&across,&right,size);
        sat_vec3_scale(&rise,&up,size);
        sat_quad3_t spark;
        sat_vec3_sub(&spark.v[0],&at,&across);
        sat_vec3_add(&spark.v[1],&at,&rise);
        sat_vec3_add(&spark.v[2],&at,&across);
        sat_vec3_sub(&spark.v[3],&at,&rise);
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&spark,&inks[i % 3 ? match.scorer + 1 : 1],OBJECTS));
    }
}

static void draw_boost(const Drive *driver)
{
    if (!driver->boosting) return;
    static sat_scene3d_material_t flame = {
        .kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE
    };
    if (!flame.rgb555) flame.rgb555 = palette_ink(SAT_RGB555(31,17,2));
    sat_vec3_t right, tail, delta;
    sat_vec3_cross(&right, &driver->up, &driver->forward);
    sat_vec3_scale(&delta, &driver->forward, -SAT_FX16(1.44));
    sat_vec3_add(&tail, &driver->center, &delta);
    sat_vec3_scale(&delta, &driver->up, -SAT_FX16(.13));
    sat_vec3_add(&tail, &tail, &delta);
    for (int side = -1; side <= 1; side += 2) {
        sat_quad3_t plume;
        sat_vec3_scale(&delta, &right, side*SAT_FX16(.26));
        sat_vec3_add(&plume.v[0], &tail, &delta);
        sat_vec3_scale(&delta, &right, side*SAT_FX16(.18));
        sat_vec3_add(&plume.v[1], &plume.v[0], &delta);
        sat_vec3_scale(&delta, &driver->forward, -SAT_FX16(1.6) - (driver->fuel%4)*SAT_FX16(.12));
        sat_vec3_add(&plume.v[2], &plume.v[0], &delta);
        sat_vec3_scale(&delta, &right, side*SAT_FX16(.06));
        sat_vec3_add(&plume.v[3], &plume.v[2], &delta);
        sat_vec3_scale(&delta, &right, side*SAT_FX16(.06));
        sat_vec3_add(&plume.v[2], &plume.v[3], &delta);
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&plume,&flame,OBJECTS));
    }
}

static void pose_car(const Drive *driver, sat_mat4_t *matrix)
{
    sat_vec3_t right;
    sat_vec3_cross(&right, &driver->up, &driver->forward);
    sat_vec3_scale(&right, &right, SAT_FX16(.715));
    *matrix = (sat_mat4_t){{right.x,driver->up.x,driver->forward.x,driver->position.x,
                              right.y,driver->up.y,driver->forward.y,driver->position.y,
                              right.z,driver->up.z,driver->forward.z,driver->position.z,
                              0,0,0,SAT_FX16_ONE}};
}

/* The body leans a few degrees in turns. Keep the horizon level through that,
   which also keeps the turf on the VDP2, and take up the slope of the ramp
   gradually so the view never jumps. */
static void level_camera(sat_vec3_t *up)
{
    const sat_fx16_t level = SAT_FX16(.991), tilted = SAT_FX16(.965); /* 7.7 and 15 degrees */
    if (up->y <= tilted) return;
    const sat_fx16_t share = up->y >= level ? 0 :
        sat_fx16_div(level - up->y, level - tilted);
    up->x = sat_fx16_mul(up->x, share);
    up->z = sat_fx16_mul(up->z, share);
    sat_vec3_normalize(up, up);
}

/* What touches the camera would only fill the picture. */
static int at_camera(const sat_vec3_t *offset, sat_fx16_t reach)
{
    return sat_fx16_abs(offset->x) < reach && sat_fx16_abs(offset->y) < reach &&
           sat_fx16_abs(offset->z) < reach && sat_vec3_length(offset) < reach;
}

/* A box and a cabin, for a car of a few pixels. */
static void draw_far_car(const sat_mat4_t *pose, const sat_vec3_t *offset, int blue)
{
    enum { HULL, SIDE, GLASS, INKS };
    static sat_scene3d_material_t inks[2][INKS];
    if (!inks[0][0].rgb555) {
        static const uint16_t colors[2][INKS] = {
            {SAT_RGB555(27,7,3), SAT_RGB555(15,3,3), SAT_RGB555(3,4,7)},
            {SAT_RGB555(3,14,29), SAT_RGB555(2,7,17), SAT_RGB555(3,4,7)}
        };
        for (unsigned i = 0; i < 2*INKS; ++i)
            inks[i/INKS][i%INKS] = (sat_scene3d_material_t){
                .kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
                .rgb555 = palette_ink(colors[i/INKS][i%INKS])
            };
    }
    /* Right, up and forward half sizes, then the corners of each face as signs. */
    static const int8_t sides[5][4][3] = {
        {{-1,1,1},{1,1,1},{1,1,-1},{-1,1,-1}},
        {{-1,1,-1},{1,1,-1},{1,-1,-1},{-1,-1,-1}}, {{1,1,1},{-1,1,1},{-1,-1,1},{1,-1,1}},
        {{1,1,-1},{1,1,1},{1,-1,1},{1,-1,-1}}, {{-1,1,1},{-1,1,-1},{-1,-1,-1},{-1,-1,1}}
    };
    static const int8_t axis_of[5] = {1,2,2,0,0}, sign_of[5] = {1,-1,1,1,-1};
    static const sat_fx16_t sizes[2][3] = {
        {SAT_FX16(1.4),SAT_FX16(.34),SAT_FX16(1.5)}, {SAT_FX16(.95),SAT_FX16(.25),SAT_FX16(.7)}
    };
    static const sat_fx16_t heights[2] = {SAT_FX16(.6),SAT_FX16(1.15)};
    sat_affine3_t place;
    SAT_PANIC_IF_ERROR(sat_affine3_from_mat4(&place,pose));
    for (unsigned box = 0; box < 2; ++box) for (unsigned face = 0; face < 5; ++face) {
        const int8_t axis = axis_of[face];
        const sat_vec3_t normal = {pose->m[axis],pose->m[axis+4],pose->m[axis+8]};
        if (sat_vec3_dot(&normal,offset)*sign_of[face] >= 0) continue;
        sat_quad3_t quad;
        for (unsigned corner = 0; corner < 4; ++corner) {
            const int8_t *sign = sides[face][corner];
            const sat_vec3_t local = {sign[0]*sizes[box][0],heights[box] + sign[1]*sizes[box][1],sign[2]*sizes[box][2]};
            (void)sat_affine3_transform_point(&quad.v[corner],&place,&local);
        }
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(scene,&quad,
                             &inks[blue][box && face ? GLASS : face ? SIDE : HULL],OBJECTS));
    }
}

/* Cars of a side share their models: a submitted instance is projected at once.
   Two thresholds per step keep the detail from flickering at the border. */
static void draw_other_car(unsigned index, const sat_vec3_t *eye, const sat_mat4_t *view, sat_fx16_t tan_x)
{
    enum { NEAR, MIDDLE, FAR };
    static const sat_aabb3_t bounds = {
        .center = {0,SAT_FX16(.7),0}, .half = {SAT_FX16(1.25),SAT_FX16(1),SAT_FX16(1.65)}
    };
    static uint8_t details[MAX_CARS];
    const Drive *driver = &match.cars[index];
    const int blue = index % 2 == 0;
    sat_vec3_t offset;
    sat_vec3_sub(&offset,&driver->center,eye);
    const sat_vec3_t right = {view->m[0],view->m[1],view->m[2]};
    const sat_fx16_t ahead = sat_vec3_dot(&offset,&scene->faces.forward);
    /* Room for the flames too. */
    if (ahead < -SAT_FX16(4) || at_camera(&offset,SAT_FX16(3)) ||
        sat_fx16_abs(sat_vec3_dot(&offset,&right)) > sat_fx16_mul(ahead + SAT_FX16(4),tan_x) + SAT_FX16(5)) return;
    const sat_fx16_t middle = split_screen() ? SAT_FX16(8) : match.car_count > 2 ? SAT_FX16(16) : SAT_FX16(28);
    const sat_fx16_t far = split_screen() ? SAT_FX16(48) : SAT_FX16(70);
    const sat_fx16_t slack = SAT_FX16(4);
    const unsigned detail = ahead > far - (details[index] == FAR ? slack : 0) ? FAR
                          : ahead > middle - (details[index] >= MIDDLE ? slack : 0) ? MIDDLE : NEAR;
    details[index] = detail;
    sat_mat4_t matrix;
    pose_car(driver,&matrix);
    if (detail == FAR) {
        draw_far_car(&matrix,&offset,blue);
    } else {
        Model *model = blue ? (detail ? &distant_car : &car) : detail ? &distant_rival : &rival;
        if (detail == NEAR)
            animate_wheels(model,driver,blue ? raio_vertices : brasa_vertices,
                           blue ? RAIO_HUB : BRASA_HUB);
        sat_scene3d_instance_t instance = model->instance;
        instance.world = &matrix;
        instance.bounds = &bounds;
        SAT_PANIC_IF_ERROR(sat_scene_submit_instance(scene,&instance,SAT_SCENE3D_SLOT_INHERIT,screen,world));
    }
    draw_boost(driver);
    draw_car_shadow(driver);
}

/* The camera behind a player's car. Returns the field of view. */
static sat_fx16_t follow_car(unsigned me, sat_vec3_t *eye, sat_vec3_t *target, sat_vec3_t *up)
{
    const Drive *own = &match.cars[me];
    Drive view_car = *own;
    if (own->airborne && sat_vec3_length(&own->launch_up)) {
        /* The second impulse consumes the jump window, but the camera keeps
           its launch plane until the wheels touch a surface again. */
        view_car.up = own->launch_up;
        sat_vec3_t vertical;
        sat_vec3_scale(&vertical,&view_car.up,sat_vec3_dot(&own->forward,&view_car.up));
        sat_vec3_sub(&view_car.forward,&own->forward,&vertical);
        if (sat_vec3_length(&view_car.forward) > SAT_FX16(.1))
            sat_vec3_normalize(&view_car.forward,&view_car.forward);
        else
            view_car.forward = own->launch_forward;
    }
    level_camera(&view_car.up);
    /* Thrown by the goal: the camera does not tumble with the car. */
    if (match.phase == GOAL && own->airborne && sat_vec3_length(&own->launch_up))
        view_car.forward = own->launch_forward;
    if (rear_view[me]) {
        sat_vec3_scale(&view_car.forward, &own->forward, -SAT_FX16_ONE);
    } else if (track_ball[me]) {
        sat_vec3_t facing, vertical;
        sat_vec3_sub(&facing, &match.ball.position, &own->center);
        sat_vec3_scale(&vertical,&view_car.up,sat_vec3_dot(&facing,&view_car.up));
        sat_vec3_sub(&facing,&facing,&vertical);
        if (sat_vec3_length(&facing) > SAT_FX16(.5))
            sat_vec3_normalize(&view_car.forward,&facing);
    }
    drive_camera_points(&view_car, eye, target);
    sat_vec3_t ball_offset;
    sat_vec3_sub(&ball_offset, &match.ball.position, &own->center);
    const sat_fx16_t ahead = sat_vec3_dot(&ball_offset, &own->forward);
    if (!rear_view[me] && (track_ball[me] || (own->up.y > SAT_FX16(.9) && ahead > 0 && ahead < SAT_FX16(120)))) {
        sat_fx16_t lift = sat_vec3_dot(&ball_offset, &own->up) - SAT_FX16(4);
        if (lift > 0) {
            /* Looking up any further pushes the car under the bottom bar. */
            sat_vec3_t shift;
            sat_vec3_scale(&shift,&view_car.up,SAT_MIN(SAT_FX16(1.25),lift/4));
            sat_vec3_add(target,target,&shift);
        }
    }
    *up = view_car.up;
    /* Half the height needs a wider lens to keep the car and the ball in it. */
    if (split_screen()) return SAT_FX16(40) + SAT_MIN(SAT_FX16(8), sat_fx16_abs(own->speed)*5);
    return SAT_FX16(64) + SAT_MIN(SAT_FX16(29), sat_fx16_abs(own->speed)*15);
}

/* Around the pitch for the main menu, low enough for the turf of the VDP2. */
static sat_fx16_t circle_pitch(sat_vec3_t *eye, sat_vec3_t *target, sat_vec3_t *up)
{
    const sat_fx16_t angle = orbit*(SAT_FX16_ONE/12);
    *eye = (sat_vec3_t){72*sat_sin_deg(angle),SAT_FX16(13),-120*sat_cos_deg(angle)};
    *target = (sat_vec3_t){0,SAT_FX16(9),0};
    *up = (sat_vec3_t){0,SAT_FX16_ONE,0};
    return SAT_FX16(64);
}

typedef struct {
    ViewPart part;
    sat_mat4_t matrix;
    sat_vec3_t eye;
    int focal, height, floor_panels;
    sat_scene3d_prepare_batch_t *arena;
    sat_parallel_handle_t handle;
} View;

static void cut_arena(const View *of)
{
    select_arena_detail(&of->eye,&scenes[of->part].faces.forward,&of->matrix,of->focal,of->height,of->floor_panels);
}

/* Place the camera of one player and start on the arena. */
static void begin_view(ViewPart part, View *out)
{
    const int demo = menu.screen == MAIN_MENU;
    const unsigned me = part == LOWER_HALF ? ORANGE : BLUE;
    const int height = part == WHOLE_SCREEN ? HEIGHT : HEIGHT/2;
    sat_mat4_t view;
    sat_camera3d_t camera;
    sat_vec3_t eye, target, up;
    const sat_fx16_t fov = demo ? circle_pitch(&eye,&target,&up) : follow_car(me,&eye,&target,&up);
    SAT_PANIC_IF_ERROR(sat_camera3d_init(&camera, &eye, &target, &up,
                       fov, SAT_FX16(VIEW_WIDTH)/height, SAT_FX16(.25), SAT_FX16(480)));
    SAT_PANIC_IF_ERROR(sat_mat4_look_at(&view,&eye,&target,&up));
    const sat_scene_view_t area = {0,part == LOWER_HALF ? HEIGHT/2 : 0,WIDTH,height};
    scene = &scenes[part];
    SAT_PANIC_IF_ERROR(part == WHOLE_SCREEN
        ? sat_scene_begin(scene,&camera,SAT_FX16(.25),WIDTH,HEIGHT,HUD_COMMANDS)
        : sat_scene_begin_view(scene,&camera,SAT_FX16(.25),&area,HUD_COMMANDS));
    const int focal = height/2*sat_cos_deg(fov/2)/sat_sin_deg(fov/2);
    const int floor_panels = !background_place_turf(part,&view,&eye,fov,SAT_FX16(.25),SAT_FX16(480));
    sat_scene3d_prepare_batch_t *arena_batch = &arena_batches[!floor_panels];
    *out = (View){part,view,eye,focal,height,floor_panels,arena_batch,0};
    /* The cuts matter when the scene is painted. The upper view still uses its
       own while this prepares the lower one. */
    if (part != LOWER_HALF) cut_arena(out);
    if (parallel_arena) {
        /* Each SH-2 owns a disjoint span of the same projected queue. */
        SAT_PANIC_IF_ERROR(sat_scene3d_faces_reserve_batch(&scene->faces,arena_batch));
        SAT_PANIC_IF_ERROR(sat_scene_prepare_batch_async(scene,arena_batch,&out->handle));
    } else {
        draw_model(&stadium);
        if (floor_panels) draw_model(&floor_model);
    }
}

/* Everything that moves, then the finished arena. */
static void draw_objects(const View *of)
{
    const ViewPart part = of->part;
    const int demo = menu.screen == MAIN_MENU, focal = of->focal, floor_panels = of->floor_panels;
    const unsigned me = part == LOWER_HALF ? ORANGE : BLUE;
    const Drive *own = &match.cars[me];
    const sat_vec3_t eye = of->eye;
    const sat_mat4_t view = of->matrix;
    scene = &scenes[part];
    pose_car(own, &car_matrix);
    /* The turf has its lines painted on. These keep the far ones from flickering,
       which a small view can do without. */
    if (floor_panels || part == WHOLE_SCREEN) draw_markings(floor_panels ? ALL_LINES : CROSS_LINES);
    /* Up close the painted circle is rounder than this one. */
    const sat_vec3_t to_center = {-eye.x,0,-eye.z};
    if (!floor_panels && part == WHOLE_SCREEN && sat_vec3_dot(&to_center,&scene->faces.forward) > SAT_FX16(28))
        draw_markings(FAR_CIRCLE);
    for (unsigned i = 0; i < match.car_count; ++i)
        if (demo || i != me) draw_other_car(i,&eye,&view,VIEW_WIDTH/2*SAT_FX16_ONE/focal);
    if (!demo) {
        if (part == WHOLE_SCREEN) draw_reflection();
        draw_car_shadow(own);
    }
    /* A scored ball is gone until the next kickoff. */
    const int scored = match.phase == GOAL || (match.phase == OVER && match.overtime);
    if (!scored) draw_ball_shadow();
    draw_pads(&view);
    if (match.phase == GOAL) draw_burst(&view);
    if (!demo) {
        /* After the mate, who borrows this model. */
        Model *model = &car;
        /* Half the size on a half: the simple cars will do. */
        if (part != WHOLE_SCREEN) model = me == BLUE ? &distant_car : &distant_rival;
        else animate_wheels(model,own,raio_vertices,RAIO_HUB);
        model->instance.world = &car_matrix;
        draw_model(model);
        draw_boost(own);
    }
    ball_matrix = match.ball.rotation;
    ball_matrix.m[3] = match.ball.position.x;
    ball_matrix.m[7] = match.ball.position.y;
    ball_matrix.m[11] = match.ball.position.z;
    sat_vec3_t ball_view;
    sat_vec3_sub(&ball_view,&match.ball.position,&eye);
    /* The coarse sphere shows its corners until the ball is about 14 pixels wide. */
    static int ball_distant[2];
    const sat_fx16_t detailed = part == WHOLE_SCREEN ? SAT_FX16(50) : SAT_FX16(20);
    ball_distant[me] = sat_vec3_dot(&ball_view,&scene->faces.forward) > detailed + (ball_distant[me] ? 0 : SAT_FX16(6));
    const sat_scene3d_instance_t *sphere = ball_distant[me] ? &distant_ball : &football;
    if (!scored && !at_camera(&ball_view,SAT_FX16(4)))
        SAT_PANIC_IF_ERROR(sat_scene_submit_instance(scene, sphere,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
    if (parallel_arena) {
        SAT_PANIC_IF_ERROR(sat_parallel_wait(of->handle,GEOMETRY_TIMEOUT));
        SAT_PANIC_IF_ERROR(sat_scene_merge_prepared_batch(scene,of->arena,of->handle));
        SAT_PANIC_IF_ERROR(sat_scene_prepare_batch_release(scene,of->arena,of->handle));
    }
}

static void paint_view(const View *of)
{
    /* Every texture stays resident for the entire match. */
    SAT_PANIC_IF_ERROR(sat_scene_flush_trusted(&scenes[of->part]));
}

static void draw(void)
{
    View view, lower;
    const int split = split_screen();
    begin_view(split ? UPPER_HALF : WHOLE_SCREEN,&view);
    draw_objects(&view);
    if (split) begin_view(LOWER_HALF,&lower);
    paint_view(&view);
    if (split) {
        cut_arena(&lower);
        draw_objects(&lower);
        paint_view(&lower);
    }
    draw_hud();
    /* Let the previous swap latch its RBG0 table before staging the next one. */
    SAT_PANIC_IF_ERROR(sat_vdp1_wait_swap_requested());
    SAT_PANIC_IF_ERROR(split ? background_submit_halves() : background_submit(&view.matrix,view.eye.y,view.focal));
}

static Controls read_controls(unsigned port, const sat_pad_state_t *pad)
{
    sat_analog_state_t analog;
    const int has_stick = sat_pad_analog(port,0,&analog) == SAT_OK;
    Controls controls = drive_input(pad->held,has_stick ? &analog : NULL);
    controls.jump = !!(pad->pressed & SAT_PAD_B);
    return controls;
}

static void start_match(MatchMode mode)
{
    const int partner = match.partner && mode == TEAMS;
    match_start(&match,mode);
    music_match(orbit);
    match.clock = match_minutes[menu.time]*MATCH_TICKS;
    match.partner = partner;
    menu.screen = PLAYING;
}

static void start_demo(void)
{
    match_start(&match,TEAMS);
    match.demo = 1;
    match.timer = 1;
}

static void open_main_menu(void)
{
    menu.screen = MAIN_MENU;
    music_menu();
    track_ball[0] = track_ball[1] = rear_view[0] = rear_view[1] = 0;
    start_demo();
}

static int move_row(int row, int first, int count, uint16_t pressed)
{
    const int step = !!(pressed & SAT_PAD_DOWN) - !!(pressed & SAT_PAD_UP);
    if (step) audio_camera();
    const int rows = count - first;
    return first + (row - first + step + rows) % rows;
}

static void use_main_menu(uint16_t pressed)
{
    const int confirm = !!(pressed & (SAT_PAD_A|SAT_PAD_B|SAT_PAD_C|SAT_PAD_START));
    menu.main_row = move_row(menu.main_row,0,MAIN_ROWS,pressed);
    if (menu.main_row != MAIN_TIME) {
        if (!confirm) return;
        audio_confirm();
        match.partner = 0;
        start_match((MatchMode)menu.main_row);
        return;
    }
    const int turn = !!(pressed & SAT_PAD_RIGHT) - !!(pressed & SAT_PAD_LEFT);
    if (!turn && !confirm) return;
    menu.time = (menu.time + sizeof(match_minutes) + (turn ? turn : 1)) % sizeof(match_minutes);
    audio_camera();
}

static void open_pause_menu(void)
{
    menu.screen = PAUSED;
    menu.pause_row = match.phase == OVER ? PAUSE_RESTART : PAUSE_CONTINUE;
}

static void use_pause_menu(uint16_t pressed)
{
    const int over = match.phase == OVER;
    menu.pause_row = move_row(menu.pause_row,over ? PAUSE_RESTART : PAUSE_CONTINUE,PAUSE_ROWS,pressed);
    if (!(pressed & (SAT_PAD_A|SAT_PAD_B|SAT_PAD_C|SAT_PAD_START))) return;
    audio_confirm();
    if (menu.pause_row == PAUSE_QUIT) open_main_menu();
    else if (menu.pause_row == PAUSE_RESTART) start_match(match.mode);
    else menu.screen = PLAYING;
}

int main(void)
{
    const sat_video_config_t video = {WIDTH,HEIGHT,SAT_VIDEO_AUTO,0};
    SAT_PANIC_IF_ERROR(sat_init(&video));
    /* Black until the first frames are up: the intro leaves its title picture in
       VRAM, which would show as noise while the game loads over it. */
    static const sat_vdp2_color_offset_t black = {-255,-255,-255};
    SAT_PANIC_IF_ERROR(sat_vdp2_color_offset_set(SAT_VDP2_COLOR_OFFSET_A,&black));
    SAT_PANIC_IF_ERROR(sat_vdp2_color_offset_enable(SAT_VDP2_LAYER_ALL,SAT_VDP2_COLOR_OFFSET_A));
    SAT_PANIC_IF_ERROR(sat_vdp1_set_frame_mode(SAT_VDP1_FRAME_ON_SUBMIT));
    SAT_PANIC_IF_ERROR(palette_init());
    text_init();
    SAT_PANIC_IF_ERROR(background_init());
    SAT_PANIC_IF_ERROR(sat_vdp1_set_swap_commits_vdp2(1));
    load_model(&stadium,&stadium_asset,ARENA);
    load_model(&floor_model,&floor_asset,ARENA);
    load_model(&car,&raio_asset,OBJECTS);
    load_model(&rival,&brasa_asset,OBJECTS);
    load_model(&distant_car,&raio_lod_asset,OBJECTS);
    load_model(&distant_rival,&brasa_lod_asset,OBJECTS);
    init_mirror();
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned first = i == LOWER_HALF ? FACES/2 : 0, count = i == WHOLE_SCREEN ? FACES : FACES/2;
        SAT_PANIC_IF_ERROR(sat_scene_init(&scenes[i],faces + first,keys + first,order + first,count));
        SAT_PANIC_IF_ERROR(sat_scene3d_faces_use_projected_storage(&scenes[i].faces,projected + first,count));
    }
    for (unsigned set = 0; set < FIELD_LINE_SETS; ++set)
        SAT_PANIC_IF_ERROR(field_lines_init(&markings[set],set));
    init_arena_batch();
    init_football();
    open_main_menu();
    audio_init();
    disc_play_music();
    sat_step_clock_t clock;
    sat_step_clock_init(&clock);
    int pending_jump[2] = {0};
    unsigned hidden_frames = 3;
    for (;;) {
        sat_pad_state_t pad = {0};
        if (!sat_irq_active()) SAT_PANIC_IF_ERROR(sat_wait_vblank());
        SAT_PANIC_IF_ERROR(sat_begin_frame());
        sat_pad_state_t second = {0};
        SAT_PANIC_IF_ERROR(sat_input_poll());
        SAT_PANIC_IF_ERROR(sat_pad_tap_state(0,0,&pad));
        SAT_PANIC_IF_ERROR(sat_pad_tap_state(1,0,&second));
        const uint16_t pressed = pad.pressed | second.pressed;
        const Screen before = menu.screen;
        if (menu.screen == MAIN_MENU) {
            use_main_menu(pressed);
        } else if (menu.screen == PAUSED) {
            use_pause_menu(pressed);
        } else if ((second.pressed & SAT_PAD_START) && match.mode == TEAMS && !match.partner && match.phase != OVER) {
            /* The second player takes over the mate without stopping the match. */
            match.partner = 1;
            audio_confirm();
        } else if (pressed & SAT_PAD_START) {
            open_pause_menu();
        } else {
            const int turned[2] = {!!(pad.pressed & SAT_PAD_Y), split_screen() && (second.pressed & SAT_PAD_Y)};
            for (unsigned i = 0; i < 2; ++i) track_ball[i] ^= turned[i];
            if (turned[0] | turned[1]) audio_camera();
        }
        /* The button that leaves a menu is not an order to the car. */
        if (menu.screen != before) pending_jump[0] = pending_jump[1] = 0;
        if (before != PLAYING) pad.pressed = second.pressed = 0;
        if (menu.screen == PLAYING) {
            const uint16_t held[2] = {pad.held, second.held};
            for (unsigned i = 0; i < 2; ++i)
                rear_view[i] = !track_ball[i] && !match.cars[i].airborne && (held[i] & SAT_PAD_X) &&
                               !(held[i] & SAT_PAD_START);
        }
        Controls first = read_controls(0,&pad);
        Controls other = read_controls(1,&second);
        /* A jump pressed while the cars wait must not fire at GO. */
        const int waiting = menu.screen != PLAYING || match.phase == COUNTDOWN;
        pending_jump[0] = !waiting && (pending_jump[0] | first.jump);
        pending_jump[1] = !waiting && (pending_jump[1] | other.jump);
        /* A busy view can span more than four fields. Keep the 60 Hz
           simulation in sync while bounding catch-up after a long stall. */
        unsigned ticks = sat_step_clock_steps(&clock,MAX_SIMULATION_STEPS);
        while (ticks-- && menu.screen != PAUSED) {
            if (menu.screen == MAIN_MENU) {
                ++orbit;
                if (match.phase == OVER) start_demo();
            }
            first.jump = pending_jump[0];
            other.jump = pending_jump[1];
            pending_jump[0] = pending_jump[1] = 0;
            match_tick(&match,&first,&other);
            for (unsigned i = 0; i < match.car_count; ++i) sway_tick(&sways[i],&match.cars[i]);
        }
        if (menu.screen != PLAYING) audio_pause();
        else audio_update(&match,first.drift);
        music_refresh();
        match.events = 0;
        draw();
        if (hidden_frames && !--hidden_frames)
            SAT_PANIC_IF_ERROR(sat_vdp2_color_offset_disable(SAT_VDP2_LAYER_ALL));
        SAT_PANIC_IF_ERROR(sat_end_frame());
    }
}
