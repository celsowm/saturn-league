#include <saturn/saturn.h>
#include <saturn/scene.h>
#include <saturn/hud.h>
#include <saturn/fmt.h>
#include <saturn/color.h>
#include <saturn/vdp2_color_calc.h>
#include "background.h"
#include "drive.h"
#include "bot.h"
#include "floor.h"
#include "glass.h"
#include "raio.h"
#include "brasa.h"
#include "stadium.h"

enum { WIDTH = 320, HEIGHT = 224, FACES = 1800 };
typedef struct {
    sat_mesh_t mesh;
    sat_scene3d_instance_t instance;
    sat_scene3d_instance_binding_t binding;
    sat_scene3d_material_programs_t programs;
    sat_scene3d_material_program_t compiled[32];
    sat_vdp1_texture_t textures[32];
    sat_scene3d_material_t materials[32];
} Model;
static Model stadium, floor_model, glass, car, rival;
static sat_vec3_t vertices[STADIUM_VERTEX_COUNT + FLOOR_VERTEX_COUNT + GLASS_VERTEX_COUNT + RAIO_VERTEX_COUNT + BRASA_VERTEX_COUNT];
static uint16_t indices[FACES * 4];
static sat_scene3d_face_t faces[FACES];
static sat_scene3d_projected_face_t projected[FACES];
static uint32_t keys[FACES];
static uint16_t order[FACES];
static sat_projected_vertex_t screen[STADIUM_VERTEX_COUNT];
static sat_vec3_t world[STADIUM_VERTEX_COUNT];
static sat_scene_t scene;
static sat_mat4_t car_matrix, rival_matrix, ball_matrix;
enum { LEFT_WALL, RIGHT_WALL, CEILING };
static sat_mat4_t mirrors[3];
static sat_mesh_t mirror_mesh;
static uint16_t mirror_indices[RAIO_FACE_COUNT * 4];
static Drive drive, opponent;
enum { CPU, LOCAL, PRACTICE };
static int mode = CPU;
static Ball ball;
static sat_hud_t hud;
static sat_ascii_font_t font;
static sat_scene3d_instance_t football, distant_rival;
static int track_ball, rear_view;

static void init_distant_rival(void)
{
    /* Only a few pixels wide at midfield. Keep the red body and cream
       roof visible without projecting the full wheel and trim meshes. */
    static sat_mesh_t mesh;
    static sat_vec3_t points[16];
    static uint16_t corners[48];
    static const uint16_t paint[] = {0,0,0,0,0,0,1,1,1,1,1,1};
    static const sat_scene3d_material_t colors[] = {
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
         .rgb555 = SAT_RGB555(31,5,2)},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
         .rgb555 = SAT_RGB555(31,29,21)}
    };
    const sat_vec3_t body = {0,SAT_FX16(.43),0};
    const sat_vec3_t cabin = {0,SAT_FX16(1),-SAT_FX16(.2)};
    SAT_PANIC_IF_ERROR(sat_mesh_init(&mesh,points,16,corners,12));
    SAT_PANIC_IF_ERROR(sat_mesh_build_box(&mesh,&body,SAT_FX16(1),SAT_FX16(.36),SAT_FX16(1.5)));
    sat_mesh_t roof;
    SAT_PANIC_IF_ERROR(sat_mesh_init(&roof,points+8,8,corners+24,6));
    SAT_PANIC_IF_ERROR(sat_mesh_build_box(&roof,&cabin,SAT_FX16(.68),SAT_FX16(.32),SAT_FX16(.65)));
    for (int i=24; i<48; ++i) corners[i] += 8;
    mesh.vertex_count = 16;
    mesh.face_count = 12;
    distant_rival = (sat_scene3d_instance_t){
        .mesh = &mesh, .materials = colors, .material_count = 2, .face_materials = paint,
        .world = &rival_matrix, .pass = 2, .cull_backfaces = SAT_SCENE3D_CULL_SCREEN
    };
}

static void init_ball(void)
{
    enum { SEGMENTS = 12, RINGS = 8, COUNT = SEGMENTS * RINGS };
    static sat_mesh_t mesh;
    static sat_vec3_t points[SEGMENTS * (RINGS + 1)];
    static uint16_t corners[4 * COUNT], paint[COUNT];
    static const sat_scene3d_material_t colors[] = {
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE, .rgb555 = SAT_RGB555(30,31,31)},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE, .rgb555 = SAT_RGB555(17,22,25)},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE, .rgb555 = SAT_RGB555(3,7,13)},
        {.kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE, .rgb555 = SAT_RGB555(31,20,3)}
    };
    const sat_vec3_t origin = {0};
    SAT_PANIC_IF_ERROR(sat_mesh_init(&mesh, points, SEGMENTS * (RINGS + 1), corners, COUNT));
    SAT_PANIC_IF_ERROR(sat_mesh_build_sphere(&mesh, &origin, BALL_RADIUS, SEGMENTS, RINGS));
    for (int i = 0; i < COUNT; ++i) {
        const int ring = i / SEGMENTS, segment = i % SEGMENTS;
        paint[i] = ring < 4 ? 0 : 1;
        if ((ring + segment/2) % 3 == 0) paint[i] = 2;
        if (segment % 6 == 0 && (ring == 3 || ring == 4)) paint[i] = 3;
    }
    football = (sat_scene3d_instance_t){
        .mesh = &mesh, .materials = colors, .material_count = 4, .face_materials = paint,
        .world = &ball_matrix, .pass = 2, .cull_backfaces = 1
    };
}

static void draw_hud(void)
{
    SAT_PANIC_IF_ERROR(sat_draw_rect_screen(132,5,56,14,SAT_RGB555(3,5,10)));
    SAT_PANIC_IF_ERROR(sat_draw_rect_screen(132,5,3,14,SAT_RGB555(31,12,2)));
    SAT_PANIC_IF_ERROR(sat_draw_rect_screen(185,5,3,14,SAT_RGB555(3,21,31)));
    char score[SAT_FMT_U32_MAX];
    SAT_PANIC_IF_ERROR(sat_fmt_u32(ball.orange,score,sizeof(score),NULL));
    SAT_PANIC_IF_ERROR(sat_hud_text_centered(&hud,score,145,8));
    SAT_PANIC_IF_ERROR(sat_hud_text(&hud,"-",156,8));
    SAT_PANIC_IF_ERROR(sat_fmt_u32(ball.blue,score,sizeof(score),NULL));
    SAT_PANIC_IF_ERROR(sat_hud_text_centered(&hud,score,175,8));
    if (mode != PRACTICE)
        SAT_PANIC_IF_ERROR(sat_hud_bar(&hud,11,207,64,6,opponent.fuel,MAX_FUEL,
                                       SAT_RGB555(3,5,10),SAT_RGB555(31,12,2)));
    SAT_PANIC_IF_ERROR(sat_hud_bar(&hud,245,207,64,6,drive.fuel,MAX_FUEL,
                                    SAT_RGB555(3,5,10),SAT_RGB555(3,21,31)));
}

/* A full panel is a single sprite. Only when it crosses the near plane or
   exceeds VDP1's coordinate range does the painter use its smaller cells. */
static void prepare_arena_materials(Model *model, const sat_model_asset_t *asset)
{
    enum { PANELS = FLOOR_TEXTURE_COUNT + STADIUM_TEXTURE_COUNT + GLASS_TEXTURE_COUNT };
    const unsigned grid = model == &stadium ? 4 : 8;
    static sat_indexed_tiled_quad3_t regions[PANELS];
    static sat_vdp1_texture_t cells[PANELS][64];
    static uint16_t colors[PANELS][64];
    static uint8_t scratch[32 * 32];
    unsigned base = model == &floor_model ? 0 : FLOOR_TEXTURE_COUNT;
    if (model == &glass) base += STADIUM_TEXTURE_COUNT;
    for (unsigned i = 0; i < asset->texture_count; ++i) {
        const sat_model_texture_asset_t *source = &asset->textures[i];
        sat_scene3d_material_t *material = &model->materials[i];
        /* Uniform panels can be clipped directly without losing detail. */
        unsigned pixel = 1;
        while (pixel < source->pixel_count && source->pixels[pixel] == source->pixels[0])
            ++pixel;
        if (pixel == source->pixel_count) {
            material->kind = SAT_SCENE3D_INDEXED_SOLID;
            continue;
        }
        if (source->width % (8 * grid) || source->height % grid) continue;
        const unsigned panel = base + i;
        const uint16_t *palette = asset->palettes_rgb555 + 256 * source->palette_slot;
        SAT_PANIC_IF_ERROR(sat_upload_indexed8_grid(
            source->pixels, source->width, source->height, source->width,
            model->textures[i].palette, grid, cells[panel], scratch, sizeof(scratch),
            palette, colors[panel]));
        regions[panel] = (sat_indexed_tiled_quad3_t){
            .full = &model->textures[i], .grid = grid,
            .cells = cells[panel], .cell_rgb555 = colors[panel]
        };
        material->kind = SAT_SCENE3D_INDEXED_TILED;
        material->tiled = &regions[panel];
    }
}

static void load_model(Model *model, const sat_model_asset_t *asset, uint16_t pass)
{
    static unsigned vertex_start, face_start;
    SAT_PANIC_IF_ERROR(sat_model_validate(asset));
    SAT_PANIC_IF_ERROR(sat_mesh_init(&model->mesh, vertices + vertex_start, asset->vertex_count,
                                     indices + face_start * 4, asset->face_count));
    vertex_start += asset->vertex_count;
    face_start += asset->face_count;
    SAT_PANIC_IF_ERROR(sat_model_copy_to_mesh(asset, &model->mesh));
    SAT_PANIC_IF_ERROR(sat_model_upload_textures(asset, model->textures, 32));
    for (unsigned i=0; i<asset->texture_count; ++i) {
        model->materials[i].kind = SAT_SCENE3D_INDEXED_TEXTURED;
        model->materials[i].texture = &model->textures[i];
        model->materials[i].color_calc_slot = SAT_INDEXED_SOLID_OPAQUE;
        model->materials[i].sprite_flags = model == &glass ? 0 : SAT_SPRITE_FLAG_OPAQUE;
    }
    if (model == &glass) {
        /* The two textures are ordered by first use, wall then canopy. */
        model->materials[0].color_calc_slot = 0;
        model->materials[1].color_calc_slot = 1;
    }
    if (model != &car && model != &rival)
        prepare_arena_materials(model, asset);
    model->instance = (sat_scene3d_instance_t){
        .mesh = &model->mesh, .materials = model->materials,
        .material_count = asset->texture_count, .face_materials = asset->face_texture_indices,
        .pass = pass, .cull_backfaces = SAT_SCENE3D_CULL_SCREEN
    };
    SAT_PANIC_IF_ERROR(sat_scene3d_instance_binding_init(&model->binding,&model->mesh,
                       model->materials,asset->texture_count,asset->face_texture_indices));
    SAT_PANIC_IF_ERROR(sat_scene3d_material_programs_init(&model->programs,model->materials,
                       asset->texture_count,model->compiled,32));
    model->binding.programs = &model->programs;
    model->instance.validated_binding = &model->binding;
}

static void draw_model(Model *model)
{
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, &model->instance,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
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

/* Mirror the world coordinate perpendicular to the glass. A reflection
   reverses handedness, so the reflected mesh uses the opposite winding. */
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
    mirror_mesh = car.mesh;
    mirror_mesh.indices = mirror_indices;
    for (unsigned i = 0; i < RAIO_FACE_COUNT * 4; i += 4) {
        mirror_indices[i] = raio_indices[i];
        mirror_indices[i + 1] = raio_indices[i + 3];
        mirror_indices[i + 2] = raio_indices[i + 2];
        mirror_indices[i + 3] = raio_indices[i + 1];
    }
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
    /* Fade at the curved joins and with distance from the pane. */
    int slot = 2 + gap / SAT_FX16(.8);
    if (edge < SAT_FX16(1.5))
        slot += (SAT_FX16(1.5) - edge) / SAT_FX16(.35);
    if (slot >= 7)
        return;
    sat_mat4_t reflected;
    SAT_PANIC_IF_ERROR(sat_mat4_multiply(&reflected, &mirrors[pane], &car_matrix));
    sat_scene3d_instance_t image = car.instance;
    image.mesh = &mirror_mesh;
    image.validated_binding = NULL;
    image.world = &reflected;
    image.pass = 1;
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, &image, slot, screen, world));
}

static void draw_boost(const Drive *driver)
{
    if (!driver->boosting) return;
    const sat_scene3d_material_t flame = {
        .kind = SAT_SCENE3D_RGB, .color_calc_slot = SAT_INDEXED_SOLID_OPAQUE,
        .rgb555 = SAT_RGB555(31,17,2)
    };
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
        SAT_PANIC_IF_ERROR(sat_scene_submit_quad(&scene,&plume,&flame,2));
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
            sat_vec3_t shift;
            sat_vec3_scale(&shift,&view_car.up,SAT_MIN(SAT_FX16(2.5),lift/4));
            sat_vec3_add(&target,&target,&shift);
        }
    }
    const sat_fx16_t fov = SAT_FX16(64) + SAT_MIN(SAT_FX16(29), sat_fx16_abs(drive.speed)*15);
    SAT_PANIC_IF_ERROR(sat_camera3d_init(&camera, &eye, &target, &view_car.up,
                       fov, SAT_FX16(320.0/224), SAT_FX16(.25), SAT_FX16(480)));
    SAT_PANIC_IF_ERROR(sat_mat4_look_at(&view,&eye,&target,&view_car.up));
    SAT_PANIC_IF_ERROR(background_submit(&view,eye.y,112*sat_cos_deg(fov/2)/sat_sin_deg(fov/2)));
    SAT_PANIC_IF_ERROR(sat_scene_begin(&scene,&camera,SAT_FX16(.25),WIDTH,HEIGHT,16));
    draw_model(&stadium);
    draw_model(&floor_model);
    draw_model(&glass);
    animate_wheels(&car,&drive,raio_vertices,SAT_FX16(.304338));
    if (mode != PRACTICE) {
        pose_car(&opponent, &rival_matrix);
        sat_vec3_t offset;
        sat_vec3_sub(&offset,&opponent.center,&eye);
        if (sat_vec3_length(&offset) > SAT_FX16(42)) {
            SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene,&distant_rival,
                               SAT_SCENE3D_SLOT_INHERIT,screen,world));
        } else {
            animate_wheels(&rival,&opponent,brasa_vertices,SAT_FX16(.375667));
            draw_model(&rival);
        }
        draw_boost(&opponent);
    }
    draw_reflection();
    draw_model(&car);
    draw_boost(&drive);
    ball_matrix = ball.rotation;
    ball_matrix.m[3] = ball.position.x;
    ball_matrix.m[7] = ball.position.y;
    ball_matrix.m[11] = ball.position.z;
    SAT_PANIC_IF_ERROR(sat_scene_submit_instance(&scene, &football,
                         SAT_SCENE3D_SLOT_INHERIT, screen, world));
    SAT_PANIC_IF_ERROR(sat_scene_flush(&scene));
    draw_hud();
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
    SAT_PANIC_IF_ERROR(sat_vdp1_set_frame_mode(SAT_VDP1_FRAME_ON_SUBMIT));
    SAT_PANIC_IF_ERROR(background_init());
    const sat_vdp2_sprite_color_calc_config_t glass_mix = {
        .enabled = 1, .normal_priority = 6, .ratio = {24, 27, 19, 22, 25, 28, 30, 31}
    };
    SAT_PANIC_IF_ERROR(sat_vdp2_sprite_color_calc_configure(&glass_mix));
    SAT_PANIC_IF_ERROR(sat_vdp1_set_swap_commits_vdp2(1));
    load_model(&stadium,&stadium_asset,0);
    load_model(&floor_model,&floor_asset,0);
    load_model(&glass,&glass_asset,1);
    load_model(&car,&raio_asset,2);
    car.instance.world = &car_matrix;
    load_model(&rival,&brasa_asset,2);
    rival.instance.world = &rival_matrix;
    init_mirror();
    SAT_PANIC_IF_ERROR(sat_scene_init(&scene,faces,keys,order,FACES));
    SAT_PANIC_IF_ERROR(sat_scene3d_faces_use_projected_storage(&scene.faces,projected,FACES));
    init_ball();
    init_distant_rival();
    SAT_PANIC_IF_ERROR(sat_hud_init_default(&hud,&font));
    kickoff(&drive,&ball);
    drive_spawn(&opponent,SAT_FX16(70),SAT_FX16(180));
    sat_step_clock_t clock;
    sat_step_clock_init(&clock);
    int pending_jump[2] = {0};
    for (;;) {
        sat_pad_state_t pad = {0};
        SAT_PANIC_IF_ERROR(sat_vdp1_wait_swap_requested());
        SAT_PANIC_IF_ERROR(sat_vdp2_sprite_color_calc_commit());
        SAT_PANIC_IF_ERROR(sat_begin_frame());
        sat_pad_state_t second = {0};
        SAT_PANIC_IF_ERROR(sat_input_poll());
        SAT_PANIC_IF_ERROR(sat_pad_tap_state(0,0,&pad));
        SAT_PANIC_IF_ERROR(sat_pad_tap_state(1,0,&second));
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
        }
        if (pad.pressed & SAT_PAD_Y) track_ball = !track_ball;
        rear_view = !track_ball && !drive.airborne && (pad.held & SAT_PAD_X) && !(pad.held & SAT_PAD_START);
        Controls first = read_controls(0,&pad);
        Controls other = read_controls(1,&second);
        pending_jump[0] |= first.jump;
        pending_jump[1] |= other.jump;
        unsigned ticks = sat_step_clock_steps(&clock,4);
        while (ticks--) {
            first.jump = pending_jump[0];
            other.jump = pending_jump[1];
            drive_apply(&drive,&first);
            if (mode == CPU) other = bot_input(&opponent,&ball,&drive);
            if (mode != PRACTICE) drive_apply(&opponent,&other);
            pending_jump[0] = pending_jump[1] = 0;
            ball_tick(&ball,&drive,mode != PRACTICE ? &opponent : NULL);
        }
        draw();
        SAT_PANIC_IF_ERROR(sat_end_frame());
    }
}
