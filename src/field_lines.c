#include "field_lines.h"

#include <saturn/color.h>
#include <saturn/math3d.h>

#include "arena_dimensions.h"
#include "palette.h"

/* The markings are VDP1 polygons one small step above the turf, in the pass
   between the floor (0) and the cars and ball (2). */
enum {
    LINE_Y = 1311, /* SAT_FX16(.02) */
    CIRCLE_SEGMENTS = 32,
    SPOT_SEGMENTS = 8
};

enum { WHITE, BLUE, ORANGE, INKS };

typedef struct {
    sat_vec3_t vertices[FIELD_LINES_MAX * 4];
    uint16_t indices[FIELD_LINES_MAX * 4], paint[FIELD_LINES_MAX];
    sat_mesh_t mesh;
    sat_scene3d_instance_binding_t binding;
} Lines;
static Lines sets[FIELD_LINE_SETS], *lines;

/* The floor atlas is 256 x 192 pixels for each 182 x 188 half pitch. */
static sat_fx16_t px(int x)
{
    const sat_fx16_t flat = ARENA_HALF_WIDTH - ARENA_RADIUS;
    return -flat + (sat_fx16_t)((int64_t)x * 2 * flat / 256);
}

static sat_fx16_t pz(int y)
{
    return (sat_fx16_t)((int64_t)y * ARENA_HALF_LENGTH / 192);
}

static void add_quad(const sat_vec3_t *a, const sat_vec3_t *b,
                     const sat_vec3_t *c, const sat_vec3_t *d, uint16_t color)
{
    sat_mesh_t *mesh = &lines->mesh;
    if (mesh->face_count >= FIELD_LINES_MAX) return;
    const sat_vec3_t corners[4] = {*a, *b, *c, *d};
    for (unsigned i = 0; i < 4; ++i) {
        lines->indices[mesh->face_count*4 + i] = mesh->vertex_count;
        lines->vertices[mesh->vertex_count++] = corners[i];
    }
    lines->paint[mesh->face_count++] = color;
}

static void add_rect(sat_fx16_t x0, sat_fx16_t z0,
                     sat_fx16_t x1, sat_fx16_t z1, uint16_t color)
{
    if (x0 > x1) { sat_fx16_t t = x0; x0 = x1; x1 = t; }
    if (z0 > z1) { sat_fx16_t t = z0; z0 = z1; z1 = t; }
    const sat_vec3_t a = {x0, LINE_Y, z0};
    const sat_vec3_t b = {x1, LINE_Y, z0};
    const sat_vec3_t c = {x1, LINE_Y, z1};
    const sat_vec3_t d = {x0, LINE_Y, z1};
    add_quad(&a, &b, &c, &d, color);
}

static void add_ring(sat_fx16_t rx, sat_fx16_t rz, sat_fx16_t half_width,
                     int segments, uint16_t color)
{
    for (int i = 0; i < segments; ++i) {
        const sat_fx16_t a0 =
            (sat_fx16_t)((int64_t)i * 23592960 / segments);
        const sat_fx16_t a1 =
            (sat_fx16_t)((int64_t)(i + 1) * 23592960 / segments);
        const sat_fx16_t c0 = sat_cos_deg(a0), s0 = sat_sin_deg(a0);
        const sat_fx16_t c1 = sat_cos_deg(a1), s1 = sat_sin_deg(a1);
        const sat_fx16_t outer_x = rx + half_width;
        const sat_fx16_t outer_z = rz + half_width;
        const sat_fx16_t inner_x = rx - half_width;
        const sat_fx16_t inner_z = rz - half_width;
        const sat_vec3_t a = {sat_fx16_mul(c0, outer_x), LINE_Y,
                              sat_fx16_mul(s0, outer_z)};
        const sat_vec3_t b = {sat_fx16_mul(c1, outer_x), LINE_Y,
                              sat_fx16_mul(s1, outer_z)};
        const sat_vec3_t c = {sat_fx16_mul(c1, inner_x), LINE_Y,
                              sat_fx16_mul(s1, inner_z)};
        const sat_vec3_t d = {sat_fx16_mul(c0, inner_x), LINE_Y,
                              sat_fx16_mul(s0, inner_z)};
        add_quad(&a, &b, &c, &d, color);
    }
}

static void add_disc(sat_fx16_t rx, sat_fx16_t rz, int segments, uint16_t color)
{
    const sat_vec3_t center = {0, LINE_Y, 0};
    for (int i = 0; i < segments; ++i) {
        const sat_fx16_t a0 =
            (sat_fx16_t)((int64_t)i * 23592960 / segments);
        const sat_fx16_t a1 =
            (sat_fx16_t)((int64_t)(i + 1) * 23592960 / segments);
        const sat_vec3_t b = {sat_fx16_mul(sat_cos_deg(a0), rx), LINE_Y,
                              sat_fx16_mul(sat_sin_deg(a0), rz)};
        const sat_vec3_t c = {sat_fx16_mul(sat_cos_deg(a1), rx), LINE_Y,
                              sat_fx16_mul(sat_sin_deg(a1), rz)};
        add_quad(&center, &b, &c, &c, color);
    }
}

static void build_lines(FieldLines set)
{
    const uint16_t white = WHITE, blue = BLUE, orange = ORANGE;
    const sat_fx16_t side = px(1) - px(0);
    const sat_fx16_t pen_bottom = pz(145);
    const sat_fx16_t pen_left = px(66), pen_right = px(190);
    const sat_fx16_t box_bottom = pz(171);
    const sat_fx16_t box_left = px(82), box_right = px(174);

    const sat_fx16_t circle_rx = (sat_fx16_t)(33 * (int64_t)side);
    const sat_fx16_t circle_rz = (sat_fx16_t)(25 * (int64_t)pz(1));
    if (set == FAR_CIRCLE) {
        add_ring(circle_rx, circle_rz, SAT_FX16(.5), CIRCLE_SEGMENTS*3/4, white);
        return;
    }

    /* Halfway line: one texel row in each half atlas. */
    add_rect(px(0), -pz(1), px(256), pz(1), white);

    /* Centre circle and spot: each half atlas holds half of the ellipse. */
    if (set == ALL_LINES) {
        add_ring(circle_rx, circle_rz, SAT_FX16(.42), CIRCLE_SEGMENTS, white);
        add_disc((sat_fx16_t)((int64_t)7 * side / 2),
                 (sat_fx16_t)((int64_t)5 * pz(1) / 2), SPOT_SEGMENTS, white);
    }

    for (int half = 0; half < 2; ++half) {
        const int sign = half == 0 ? -1 : 1;
        const uint16_t team = half == 0 ? blue : orange;
        const sat_fx16_t end = pz(192);
        const sat_fx16_t pen_z = pz(144), box_z = pz(170);
        const sat_fx16_t goal_z = pz(190);

        /* Team-coloured touchlines and goal line. */
        add_rect(px(0), 0, px(0) + side, sign * end, team);
        add_rect(px(256) - side, 0, px(256), sign * end, team);
        add_rect(px(0), sign * goal_z, px(256), sign * end, team);

        /* White penalty box: three sides, the goal line closes it. */
        add_rect(pen_left, sign * pen_z,
                 pen_right + (px(191) - px(190)), sign * pen_bottom, white);
        add_rect(box_left, sign * box_z,
                 box_right + (px(175) - px(174)), sign * box_bottom, team);
        if (set == CROSS_LINES) continue;

        /* The sides run away from the camera and hold up in the turf image. */
        add_rect(pen_left, sign * pen_z,
                 pen_left + side, sign * end, white);
        add_rect(pen_right, sign * pen_z,
                 pen_right + (px(191) - px(190)), sign * end, white);

        /* Team-coloured goal area in front of the net. */
        add_rect(box_left, sign * box_z,
                 box_left + side, sign * end, team);
        add_rect(box_right, sign * box_z,
                 box_right + (px(175) - px(174)), sign * end, team);
    }
}

sat_result_t field_lines_init(sat_scene3d_instance_t *instance, FieldLines set)
{
    static sat_scene3d_material_t materials[INKS];
    static const uint16_t colors[INKS] = {
        SAT_RGB555(28, 31, 30), SAT_RGB555(5, 25, 31), SAT_RGB555(31, 14, 5)
    };
    uint16_t scratch[FIELD_LINES_MAX * 4];
    lines = &sets[set];
    lines->mesh = (sat_mesh_t){lines->vertices, lines->indices, FIELD_LINES_MAX * 4, 0, FIELD_LINES_MAX, 0};
    build_lines(set);
    for (unsigned i = 0; i < INKS; ++i)
        materials[i] = (sat_scene3d_material_t){
            .kind = SAT_SCENE3D_RGB, .rgb555 = palette_ink(colors[i]),
            .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE
        };
    /* Neighbouring segments of the circle share corners. */
    sat_result_t result = sat_mesh_weld_vertices(&lines->mesh, 1, scratch, FIELD_LINES_MAX * 4);
    if (result != SAT_OK) return result;
    result = sat_scene3d_instance_binding_init(&lines->binding, &lines->mesh, materials, INKS, lines->paint);
    if (result != SAT_OK) return result;
    *instance = (sat_scene3d_instance_t){
        .mesh = &lines->mesh, .materials = materials, .material_count = INKS,
        .face_materials = lines->paint, .pass = 1, .validated_binding = &lines->binding
    };
    return SAT_OK;
}
