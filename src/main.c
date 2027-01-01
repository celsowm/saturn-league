#include <saturn/saturn.h>
#include <saturn/scene.h>
#include <saturn/hud.h>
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
#include "drive.h"
#include "bot.h"
#include "floor.h"
#include "raio.h"
#include "raio_lod.h"
#include "brasa.h"
#include "brasa_lod.h"
#include "stadium.h"

/* Pixels are half as wide as tall. The HUD and the camera work in square
   320 x 224 units. */
enum { WIDTH = 640, HEIGHT = 224, VIEW_WIDTH = 320, SCALE_X = WIDTH/VIEW_WIDTH, FACES = 1800 };
enum { MATERIALS = 40 };
/* Textures of the boards, in the order of stadium.obj. */
enum { SIDE_BLUE = 4, SIDE_ORANGE = 5, SIGN_ORANGE = 6, SIGN_BLUE = 14 };
enum { ARENA_FACES = STADIUM_FACE_COUNT + FLOOR_FACE_COUNT };
enum { HUD_COMMANDS = 72 };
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
static Model stadium, floor_model, car, rival, reflection, distant_rival;
static sat_vec3_t vertices[STADIUM_VERTEX_COUNT + FLOOR_VERTEX_COUNT +
                           RAIO_VERTEX_COUNT + BRASA_VERTEX_COUNT + RAIO_LOD_VERTEX_COUNT +
                           BRASA_LOD_VERTEX_COUNT];
static uint16_t indices[FACES * 4];
static sat_scene3d_face_t faces[FACES];
static sat_scene3d_projected_face_t projected[FACES];
static uint32_t keys[FACES];
static uint16_t order[FACES];
static sat_projected_vertex_t screen[STADIUM_VERTEX_COUNT];
static sat_vec3_t world[STADIUM_VERTEX_COUNT];
static sat_scene_t scene;
/* The stadium with the floor panels, and without them. */
static sat_scene3d_prepare_batch_t arena_batches[2];
static int parallel_arena;
static sat_mat4_t car_matrix, rival_matrix, ball_matrix;
enum { LEFT_WALL, RIGHT_WALL, CEILING };
static sat_mat4_t mirrors[3];
static Drive drive, opponent;
static Bot bot;
enum { CPU, LOCAL, PRACTICE };
static int mode = CPU;
static Ball ball;
static sat_hud_t hud;
static sat_ascii_font_t font;
static sat_scene3d_instance_t football, distant_ball, markings[FIELD_LINE_SETS];
static int track_ball, rear_view;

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

static void draw_text(const char *text, int x, int y)
{
    /* Stretch the 8 x 8 glyphs, or they come out half as wide. A sprite's
       position is its centre. */
    for (; *text; ++text, x += 8)
        if (*text != ' ')
            SAT_PANIC_IF_ERROR(sat_draw_sprite_scaled_screen(&font.glyphs[*text - ' '],
                                                             (x+4)*SCALE_X,y+4,8*SCALE_X,8,0));
}

static void draw_number(unsigned value, int center, int y)
{
    char text[SAT_FMT_U32_MAX];
    uint16_t length;
    SAT_PANIC_IF_ERROR(sat_fmt_u32(value,text,sizeof(text),&length));
    draw_text(text,center - length*4,y);
}

static void draw_text_centered(const char *text, int center, int y)
{
    int length = 0;
    while (text[length]) ++length;
    draw_text(text,center - length*4,y);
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

static void draw_fuel(int x, const Drive *driver, uint16_t tab)
{
    enum { SEGMENTS = 10, PITCH = 7, TOP = 200 };
    draw_plate(x,TOP,SEGMENTS*PITCH + 10,20,tab);
    draw_text("BOOST",x+7,TOP+2);
    draw_number((unsigned)driver->fuel*100/MAX_FUEL,x+63,TOP+2);
    /* One box per colour run keeps the gauge at a few commands: the gaps are
       drawn over the runs. */
    const int lit = (driver->fuel*SEGMENTS + MAX_FUEL - 1)/MAX_FUEL;
    const int ends[3] = {3,6,SEGMENTS};
    draw_box(x+6,TOP+12,SEGMENTS*PITCH,5,hud_inks[EMPTY]);
    for (int run = 0, start = 0; run < 3 && start < lit; start = ends[run++])
        draw_box(x+6 + start*PITCH,TOP+12,(SAT_MIN(lit,ends[run]) - start)*PITCH,5,hud_inks[LOW+run]);
    for (int i = 1; i <= lit; ++i)
        draw_box(x+5 + i*PITCH,TOP+12,1,5,hud_inks[PANEL]);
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
    const uint16_t orange = hud_inks[TEAM_ORANGE], blue = hud_inks[TEAM_BLUE];
    enum { LEFT = 94, MIDDLE_X = VIEW_WIDTH/2, TOP = 5 };
    draw_box(LEFT,TOP,2*(MIDDLE_X - LEFT),18,hud_inks[EDGE]);
    draw_box(LEFT+1,TOP+3,2*(MIDDLE_X - LEFT) - 2,14,hud_inks[PANEL]);
    draw_box(LEFT,TOP,MIDDLE_X - LEFT,2,orange);
    draw_box(MIDDLE_X,TOP,MIDDLE_X - LEFT,2,blue);
    draw_box(MIDDLE_X-24,TOP+3,23,14,orange);
    draw_box(MIDDLE_X+1,TOP+3,23,14,blue);
    draw_number(ball.orange,MIDDLE_X-12,TOP+6);
    draw_number(ball.blue,MIDDLE_X+13,TOP+6);
    draw_text_centered(mode == LOCAL ? "P2" : mode == CPU ? "CPU" : "-",MIDDLE_X-45,TOP+6);
    draw_text_centered(mode == LOCAL ? "P1" : "YOU",MIDDLE_X+45,TOP+6);
    if (mode == LOCAL) draw_fuel(10,&opponent,orange);
    draw_fuel(230,&drive,blue);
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
                                const sat_mat4_t *view, int focal, int floor_panels)
{
    enum { PLANES = 5, CUT_PANELS = 6 };
    static uint16_t visible[FLOOR_TEXTURE_COUNT][GRID * GRID];
    static sat_vdp1_texture_t turf_stub[FLOOR_TEXTURE_COUNT][4], wall_stub[CUT_PANELS][4];
    /* Half the diagonal of a turf cell. */
    const sat_fx16_t radius = SAT_FX16(8.3);
    const sat_fx16_t tan_x = SAT_FX16(VIEW_WIDTH/2) / focal, tan_y = SAT_FX16(HEIGHT/2) / focal;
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
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, &model->instance,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
}

static void draw_markings(FieldLines set)
{
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene,&markings[set],
                         SAT_SCENE3D_SLOT_INHERIT,screen,world));
}

static void init_arena_batch(void)
{
    static uint16_t slots[FACES];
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
    SAT_PANIC_IF_ERROR(sat_scene3d_faces_use_projected_indices(&scene.faces,slots,FACES));
    for (unsigned i = 0; i < 2; ++i) {
        SAT_PANIC_IF_ERROR(sat_scene3d_prepare_batch_init(&arena_batches[i],items,
                           2 - i,faces,arena_keys,ARENA_FACES));
        arena_batches[i].dispatch = SAT_SCENE3D_PREPARE_DISPATCH_RUNTIME;
    }
    parallel_arena = 1;
}

static void animate_wheels(Model *model, const Drive *driver, const sat_vec3_t *original, sat_fx16_t hub_y)
{
    /* The exported wheel hubs are at +/- .84, .304, +/- .94 in model space. */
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
    for (unsigned i=0; i<model->mesh.vertex_count; ++i) {
        const sat_vec3_t source = original[i];
        if (sat_fx16_abs(source.x) < SAT_FX16(.67) ||
            sat_fx16_abs(source.z) < SAT_FX16(.62) ||
            sat_fx16_abs(source.z) > SAT_FX16(.94) + hub_y + SAT_FX16(.02) || source.y > 2*hub_y + SAT_FX16(.02))
            continue;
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
    const sat_vec3_t center = drive.center;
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
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, &image, SAT_SCENE3D_SLOT_INHERIT, screen, world));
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
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(&scene,&strip,&shade,SHADOWS));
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
    if (!over_ground(&ball.position)) return;
    const sat_vec3_t center = {ball.position.x,SHADOW_LIFT,ball.position.z};
    const sat_vec3_t right = {SAT_FX16_ONE,0,0}, forward = {0,0,SAT_FX16_ONE};
    const sat_fx16_t radius = sat_fx16_mul(shadow_scale(ball.position.y - BALL_RADIUS),SAT_FX16(1.9));
    draw_shadow(&center,&right,&forward,radius,radius);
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
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(&scene,&plume,&flame,OBJECTS));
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

static void draw(void)
{
    pose_car(&drive, &car_matrix);
    sat_mat4_t view;
    sat_camera3d_t camera;
    sat_vec3_t eye, target;
    Drive view_car = drive;
    if (drive.airborne && sat_vec3_length(&drive.launch_up)) {
        /* The second impulse consumes the jump window, but the camera keeps
           its launch plane until the wheels touch a surface again. */
        view_car.up = drive.launch_up;
        sat_vec3_t vertical;
        sat_vec3_scale(&vertical,&view_car.up,sat_vec3_dot(&drive.forward,&view_car.up));
        sat_vec3_sub(&view_car.forward,&drive.forward,&vertical);
        if (sat_vec3_length(&view_car.forward) > SAT_FX16(.1))
            sat_vec3_normalize(&view_car.forward,&view_car.forward);
        else
            view_car.forward = drive.launch_forward;
    }
    level_camera(&view_car.up);
    if (rear_view) {
        sat_vec3_scale(&view_car.forward, &drive.forward, -SAT_FX16_ONE);
    } else if (track_ball) {
        sat_vec3_t facing, vertical;
        sat_vec3_sub(&facing, &ball.position, &drive.center);
        sat_vec3_scale(&vertical,&view_car.up,sat_vec3_dot(&facing,&view_car.up));
        sat_vec3_sub(&facing,&facing,&vertical);
        if (sat_vec3_length(&facing) > SAT_FX16(.5))
            sat_vec3_normalize(&view_car.forward,&facing);
    }
    drive_camera_points(&view_car, &eye, &target);
    sat_vec3_t ball_offset;
    sat_vec3_sub(&ball_offset, &ball.position, &drive.center);
    const sat_fx16_t ahead = sat_vec3_dot(&ball_offset, &drive.forward);
    if (!rear_view && (track_ball || (drive.up.y > SAT_FX16(.9) && ahead > 0 && ahead < SAT_FX16(120)))) {
        sat_fx16_t lift = sat_vec3_dot(&ball_offset, &drive.up) - SAT_FX16(4);
        if (lift > 0) {
            /* Looking up any further pushes the car under the bottom bar. */
            sat_vec3_t shift;
            sat_vec3_scale(&shift,&view_car.up,SAT_MIN(SAT_FX16(1.25),lift/4));
            sat_vec3_add(&target,&target,&shift);
        }
    }
    const sat_fx16_t fov = SAT_FX16(64) + SAT_MIN(SAT_FX16(29), sat_fx16_abs(drive.speed)*15);
    SAT_PANIC_IF_ERROR(sat_camera3d_init(&camera, &eye, &target, &view_car.up,
                       fov, SAT_FX16(320.0/224), SAT_FX16(.25), SAT_FX16(480)));
    SAT_PANIC_IF_ERROR(sat_mat4_look_at(&view,&eye,&target,&view_car.up));
    SAT_PANIC_IF_ERROR(sat_scene_begin(&scene,&camera,SAT_FX16(.25),WIDTH,HEIGHT,HUD_COMMANDS));
    const int focal = 112*sat_cos_deg(fov/2)/sat_sin_deg(fov/2);
    const int floor_panels = !background_place_turf(&view,&eye,fov,SAT_FX16(.25),SAT_FX16(480));
    sat_scene3d_prepare_batch_t *arena_batch = &arena_batches[!floor_panels];
    select_arena_detail(&eye,&scene.faces.forward,&view,focal,floor_panels);
    sat_parallel_handle_t handle = 0;
    if (parallel_arena) {
        /* Each SH-2 owns a disjoint span of the same projected queue. */
        SAT_PANIC_IF_ERROR(sat_scene3d_faces_reserve_batch(&scene.faces,arena_batch));
        SAT_PANIC_IF_ERROR(sat_scene_prepare_batch_async(&scene,arena_batch,&handle));
    } else {
        draw_model(&stadium);
        if (floor_panels) draw_model(&floor_model);
    }
    draw_markings(floor_panels ? ALL_LINES : CROSS_LINES);
    /* Up close the painted circle is rounder than this one. */
    const sat_vec3_t to_center = {-eye.x,0,-eye.z};
    if (!floor_panels && sat_vec3_dot(&to_center,&scene.faces.forward) > SAT_FX16(28))
        draw_markings(FAR_CIRCLE);
    animate_wheels(&car,&drive,raio_vertices,SAT_FX16(.304338));
    if (mode != PRACTICE) {
        pose_car(&opponent, &rival_matrix);
        sat_vec3_t offset;
        sat_vec3_sub(&offset,&opponent.center,&eye);
        /* Separate thresholds keep the model from flickering at the border. */
        static int distant;
        distant = sat_vec3_dot(&offset,&scene.faces.forward) > (distant ? SAT_FX16(24) : SAT_FX16(28));
        if (distant) {
            draw_model(&distant_rival);
        } else {
            animate_wheels(&rival,&opponent,brasa_vertices,SAT_FX16(.375667));
            draw_model(&rival);
        }
        draw_boost(&opponent);
    }
    draw_reflection();
    draw_car_shadow(&drive);
    if (mode != PRACTICE) draw_car_shadow(&opponent);
    draw_ball_shadow();
    draw_model(&car);
    draw_boost(&drive);
    ball_matrix = ball.rotation;
    ball_matrix.m[3] = ball.position.x;
    ball_matrix.m[7] = ball.position.y;
    ball_matrix.m[11] = ball.position.z;
    sat_vec3_t ball_view;
    sat_vec3_sub(&ball_view,&ball.position,&eye);
    /* The coarse sphere shows its corners until the ball is about 14 pixels wide. */
    static int ball_distant;
    ball_distant = sat_vec3_dot(&ball_view,&scene.faces.forward) > (ball_distant ? SAT_FX16(50) : SAT_FX16(56));
    const sat_scene3d_instance_t *sphere = ball_distant ? &distant_ball : &football;
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, sphere,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
    if (parallel_arena) {
        SAT_PANIC_IF_ERROR(sat_parallel_wait(handle,GEOMETRY_TIMEOUT));
        SAT_PANIC_IF_ERROR(sat_scene_merge_prepared_batch(&scene,arena_batch,handle));
        SAT_PANIC_IF_ERROR(sat_scene_prepare_batch_release(&scene,arena_batch,handle));
    }
    /* Every texture stays resident for the entire match. */
    SAT_PANIC_IF_ERROR(sat_scene_flush_trusted(&scene));
    draw_hud();
    /* Let the previous swap latch its RBG0 table before staging the next one. */
    SAT_PANIC_IF_ERROR(sat_vdp1_wait_swap_requested());
    SAT_PANIC_IF_ERROR(background_submit(&view,eye.y,focal));
}

static Controls read_controls(unsigned port, const sat_pad_state_t *pad)
{
    sat_analog_state_t analog;
    const int has_stick = sat_pad_analog(port,0,&analog) == SAT_OK;
    Controls controls = drive_input(pad->held,has_stick ? &analog : NULL);
    controls.jump = !!(pad->pressed & SAT_PAD_B);
    return controls;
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
    SAT_PANIC_IF_ERROR(sat_ascii_font_init_8x8_indexed8(&font,SAT_COLOR_WHITE,SAT_COLOR_BLACK,0));
    SAT_PANIC_IF_ERROR(sat_hud_init(&hud,&font,0,8*SCALE_X));
    SAT_PANIC_IF_ERROR(palette_init());
    SAT_PANIC_IF_ERROR(background_init());
    SAT_PANIC_IF_ERROR(sat_vdp1_set_swap_commits_vdp2(1));
    load_model(&stadium,&stadium_asset,ARENA);
    load_model(&floor_model,&floor_asset,ARENA);
    load_model(&car,&raio_asset,OBJECTS);
    car.instance.world = &car_matrix;
    load_model(&rival,&brasa_asset,OBJECTS);
    rival.instance.world = &rival_matrix;
    static const sat_aabb3_t rival_bounds = {
        .center = {0,SAT_FX16(.7),0}, .half = {SAT_FX16(1.25),SAT_FX16(1),SAT_FX16(1.65)}
    };
    rival.instance.bounds = &rival_bounds;
    load_model(&distant_rival,&brasa_lod_asset,OBJECTS);
    distant_rival.instance.world = &rival_matrix;
    distant_rival.instance.bounds = &rival_bounds;
    init_mirror();
    SAT_PANIC_IF_ERROR(sat_scene_init(&scene,faces,keys,order,FACES));
    SAT_PANIC_IF_ERROR(sat_scene3d_faces_use_projected_storage(&scene.faces,projected,FACES));
    for (unsigned set = 0; set < FIELD_LINE_SETS; ++set)
        SAT_PANIC_IF_ERROR(field_lines_init(&markings[set],set));
    init_arena_batch();
    init_football();
    kickoff(&drive,&ball);
    drive_spawn(&opponent,SAT_FX16(70),SAT_FX16(180));
    audio_init();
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
        const int mode_before = mode;
        if (second.pressed & SAT_PAD_START) mode = mode == LOCAL ? CPU : LOCAL;
        if (pad.pressed & SAT_PAD_START) {
            if (mode == PRACTICE) mode = CPU;
            if (pad.held & SAT_PAD_X) mode = PRACTICE;
        }
        if ((pad.pressed | second.pressed) & SAT_PAD_START) {
            kickoff(&drive,&ball);
            drive_spawn(&opponent,SAT_FX16(70),SAT_FX16(180));
            if (mode == PRACTICE) drive_spawn(&drive,SAT_FX16(20),SAT_FX16(90));
            pending_jump[0] = pending_jump[1] = 0;
            bot = (Bot){0};
            audio_restart(mode != mode_before);
        }
        if (pad.pressed & SAT_PAD_Y) {
            track_ball = !track_ball;
            audio_camera();
        }
        rear_view = !track_ball && !drive.airborne && (pad.held & SAT_PAD_X) && !(pad.held & SAT_PAD_START);
        Controls first = read_controls(0,&pad);
        Controls other = read_controls(1,&second);
        pending_jump[0] |= first.jump;
        pending_jump[1] |= other.jump;
        /* A busy view can span more than four fields. Keep the 60 Hz
           simulation in sync while bounding catch-up after a long stall. */
        unsigned ticks = sat_step_clock_steps(&clock,MAX_SIMULATION_STEPS);
        while (ticks--) {
            first.jump = pending_jump[0];
            other.jump = pending_jump[1];
            drive_apply(&drive,&first);
            if (mode == CPU) other = bot_input(&bot,&opponent,&ball,&drive);
            if (mode != PRACTICE) drive_apply(&opponent,&other);
            pending_jump[0] = pending_jump[1] = 0;
            const unsigned goals = ball.orange + ball.blue;
            ball_tick(&ball,&drive,mode != PRACTICE ? &opponent : NULL);
            if (goals != ball.orange + ball.blue) bot = (Bot){0};
        }
        audio_update(&drive, mode != PRACTICE ? &opponent : NULL, &ball, first.drift);
        draw();
        if (hidden_frames && !--hidden_frames)
            SAT_PANIC_IF_ERROR(sat_vdp2_color_offset_disable(SAT_VDP2_LAYER_ALL));
        SAT_PANIC_IF_ERROR(sat_end_frame());
    }
}
