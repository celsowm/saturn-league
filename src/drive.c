#include "drive.h"
#include <saturn/obb3.h>

typedef struct {
    sat_fx16_t nx, ny, offset;
} Plane;

#include "arena_profile.h"

/* Q16.16, distances per 1/60 s tick, angular velocity in radians per tick. */
#define CENTER_HEIGHT SAT_FX16(.52)
#define WHEEL_RADIUS SAT_FX16(.32)
#define REST_LENGTH SAT_FX16(.20)
#define REACH SAT_FX16(.75)
#define GRAVITY SAT_FX16(.00356)

/* Inside the flat part, a suspension ray of length REACH cannot touch
   the curved walls. The floor and ceiling are the only candidates. */
static int on_flat_strip(const sat_vec3_t *point)
{
    return sat_fx16_abs(point->x) <= ARENA_HALF_WIDTH - ARENA_RADIUS - REACH;
}

static void add_scaled(sat_vec3_t *v, const sat_vec3_t *axis, sat_fx16_t amount)
{
    sat_vec3_t delta;
    sat_vec3_scale(&delta, axis, amount);
    sat_vec3_add(v, v, &delta);
}

static void model_origin(Drive *car)
{
    car->position = car->center;
    sat_fx16_t compression = 0;
    int count = 0;
    for (int i = 0; i < 4; ++i) {
        if (car->wheels[i].contact) {
            compression += car->wheels[i].compression;
            ++count;
        }
    }
    sat_fx16_t height = count ? CENTER_HEIGHT - compression/count : CENTER_HEIGHT;
    add_scaled(&car->position, &car->up, -height);
    car->speed = sat_vec3_dot(&car->velocity, &car->forward);
}

void drive_spawn(Drive *car, sat_fx16_t z, sat_fx16_t heading)
{
    *car = (Drive){.fuel = MAX_FUEL, .center = {0, CENTER_HEIGHT, z}, .up = {0, SAT_FX16_ONE, 0}};
    car->forward = (sat_vec3_t){sat_sin_deg(heading), 0, sat_cos_deg(heading)};
    model_origin(car);
}

void drive_shift(Drive *car, sat_fx16_t x)
{
    car->center.x += x;
    car->position.x += x;
}

static sat_fx16_t clearance(const Plane *plane, const sat_vec3_t *point)
{
    return sat_fx16_mul(plane->nx, point->x) + sat_fx16_mul(plane->ny, point->y) - plane->offset;
}

/* The inside is a convex intersection of half spaces. The first plane
   reached along -up is the wheel's contact, even at a ramp seam. */
static sat_fx16_t probe(const sat_vec3_t *anchor, const sat_vec3_t *up, Wheel *wheel)
{
    sat_fx16_t distance = REACH;
    wheel->contact = 0;
    const int flat = on_flat_strip(anchor);
    const unsigned count = sizeof(arena_profile)/sizeof(*arena_profile);
    for (unsigned i = 0; i < count; i += flat ? (count - 1) / 2 : 1) {
        const Plane *plane = &arena_profile[i];
        sat_fx16_t alignment = sat_fx16_mul(plane->nx, up->x) + sat_fx16_mul(plane->ny, up->y);
        if (alignment <= SAT_FX16(.05))
            continue;
        sat_fx16_t gap = clearance(plane, anchor);
        if (gap > sat_fx16_mul(distance, alignment))
            continue;
        distance = sat_fx16_div(gap, alignment);
        wheel->normal = (sat_vec3_t){plane->nx, plane->ny, 0};
        wheel->contact = 1;
    }
    wheel->compression = wheel->contact ? REST_LENGTH + WHEEL_RADIUS - distance : 0;
    return distance;
}

static void rotate(sat_vec3_t *axis, const sat_vec3_t *angular)
{
    sat_vec3_t delta;
    sat_vec3_cross(&delta, angular, axis);
    sat_vec3_add(axis, axis, &delta);
    sat_vec3_normalize(axis, axis);
}

static void tire(Drive *car, Wheel *wheel, sat_vec3_t lever, sat_vec3_t forward,
                 sat_fx16_t throttle, int drift,
                 sat_vec3_t *force, sat_vec3_t *torque)
{
    sat_vec3_t velocity, lateral;
    sat_vec3_cross(&velocity, &car->angular, &lever);
    sat_vec3_add(&velocity, &velocity, &car->velocity);
    sat_vec3_cross(&lateral, &wheel->normal, &forward);
    sat_vec3_normalize(&lateral, &lateral);
    sat_vec3_cross(&forward, &lateral, &wheel->normal);
    wheel->speed = sat_vec3_dot(&forward, &velocity);
    sat_fx16_t slip = sat_vec3_dot(&lateral, &velocity);
    sat_fx16_t normal_speed = sat_vec3_dot(&wheel->normal, &velocity);
    sat_fx16_t spring = sat_fx16_mul(wheel->compression, SAT_FX16(.14))
                       - sat_fx16_mul(normal_speed, SAT_FX16(.42));
    spring = SAT_CLAMP(spring, 0, SAT_FX16(.12));
    /* Four driven wheels, 2.03 world units per reference unit, 60 Hz. */
    sat_fx16_t motor = sat_fx16_mul(throttle, SAT_FX16(.00677));
    if ((throttle > 0 && wheel->speed < -SAT_FX16(.0034)) ||
        (throttle < 0 && wheel->speed > SAT_FX16(.0034)))
        motor += sat_fx16_mul(throttle, SAT_FX16(.01579));
    sat_fx16_t grip = drift ? SAT_FX16(.08) : SAT_FX16(.20);
    sat_fx16_t side = -sat_fx16_mul(slip, grip);
    sat_fx16_t limit = SAT_FX16(.027) + spring/3;
    side = SAT_CLAMP(side, -limit, limit);
    sat_vec3_t push = {0};
    add_scaled(&push, &wheel->normal, spring);
    add_scaled(&push, &forward, motor);
    add_scaled(&push, &lateral, side);
    sat_vec3_add(force, force, &push);
    sat_vec3_t moment;
    sat_vec3_cross(&moment, &lever, &push);
    sat_vec3_add(torque, torque, &moment);
}

static void chassis(Drive *car)
{
    /* Prevent the body crossing a surface during a jump or an inverted landing. */
    const int flat = on_flat_strip(&car->center);
    const unsigned count = sizeof(arena_profile)/sizeof(*arena_profile);
    for (unsigned i = 0; i < count; i += flat ? (count - 1) / 2 : 1) {
        const Plane *p = &arena_profile[i];
        sat_fx16_t gap = clearance(p, &car->center);
        if (gap >= SAT_FX16(.43))
            continue;
        sat_vec3_t normal = {p->nx,p->ny,0};
        add_scaled(&car->center, &normal, SAT_FX16(.43) - gap);
        sat_fx16_t velocity = sat_vec3_dot(&car->velocity, &normal);
        if (velocity < 0)
            add_scaled(&car->velocity, &normal, -velocity);
    }
    sat_fx16_t limit = ARENA_HALF_LENGTH - SAT_FX16(1.5);
    if (sat_fx16_abs(car->center.x) < GOAL_HALF_WIDTH - SAT_FX16(1.5) &&
        car->center.y < GOAL_HEIGHT - SAT_FX16(1.5))
        limit += SAT_FX16(23);
    if (sat_fx16_abs(car->center.z) > limit) {
        car->center.z = SAT_CLAMP(car->center.z, -limit, limit);
        car->velocity.z = 0;
    }
}

static sat_fx16_t stick_axis(int value)
{
    /* The Netick stick has a 19% dead zone. Rescale the usable range. */
    const int dead = 24;
    if (value > dead) return (value - dead) * SAT_FX16_ONE / (127 - dead);
    if (value < -dead) return (value + dead) * SAT_FX16_ONE / (128 - dead);
    return 0;
}

Controls drive_input(uint16_t held, const sat_analog_state_t *analog)
{
    Controls input = {
        .steer = (!!(held & SAT_PAD_RIGHT) - !!(held & SAT_PAD_LEFT)) * SAT_FX16_ONE,
        .pitch = (!!(held & SAT_PAD_UP) - !!(held & SAT_PAD_DOWN)) * SAT_FX16_ONE,
        .roll = (!!(held & SAT_PAD_Z) - !!(held & SAT_PAD_X)) * SAT_FX16_ONE,
        .jump = !!(held & SAT_PAD_B), .drift = !!(held & SAT_PAD_A),
        .boost = !!(held & SAT_PAD_C)
    };
    int gas = held & SAT_PAD_R ? 255 : 0;
    int brake = held & SAT_PAD_L ? 255 : 0;
    if (analog) {
        if (!input.steer) input.steer = stick_axis(analog->x - 128);
        if (!input.pitch) input.pitch = stick_axis(analog->y - 128) * -1;
        if (analog->has_triggers) {
            gas = analog->r;
            brake = analog->l;
        }
    }
    input.throttle = (gas - brake)*SAT_FX16_ONE/255;
    if (!gas && !brake && (!analog || !analog->has_triggers))
        input.throttle = input.pitch;
    return input;
}

void drive_apply(Drive *car, const Controls *input)
{
    const sat_fx16_t throttle = input->throttle;
    /* up × forward points toward screen left in the chase camera. */
    const sat_fx16_t steer = -input->steer;
    const int jump = input->jump;
    sat_vec3_t right, force = {0}, torque = {0}, support = {0};
    sat_vec3_cross(&right, &car->up, &car->forward);
    sat_fx16_t speed = sat_vec3_length(&car->velocity);
    sat_fx16_t steering = SAT_FX16(45) - SAT_MIN(SAT_FX16(41.7), speed*49);
    /* Both front wheels steer together. The rear axle points straight. */
    const sat_fx16_t angle = sat_fx16_mul(steering,steer);
    sat_vec3_t front = car->forward;
    if (angle) {
        sat_vec3_scale(&front,&car->forward,sat_cos_deg(angle));
        add_scaled(&front,&right,sat_sin_deg(angle));
    }
    int contacts = 0;
    for (int i = 0; i < 4; ++i) {
        Wheel *wheel = &car->wheels[i];
        wheel->steering = i < 2 ? angle : 0;
        sat_vec3_t lever = {0};
        add_scaled(&lever, &car->forward, i < 2 ? SAT_FX16(.94) : SAT_FX16(-.94));
        add_scaled(&lever, &right, i%2 ? SAT_FX16(.60) : SAT_FX16(-.60));
        sat_vec3_t anchor;
        sat_vec3_add(&anchor, &car->center, &lever);
        sat_fx16_t distance = probe(&anchor, &car->up, wheel);
        /* The suspension ray still touches the ground just after takeoff. */
        if (car->jump_window >= 57) wheel->contact = 0;
        if (!wheel->contact) {
            wheel->speed = 0;
            continue;
        }
        ++contacts;
        add_scaled(&lever, &car->up, -distance);
        tire(car, wheel, lever, i < 2 ? front : car->forward, throttle,
             input->drift && (car->speed >= 0 ? i >= 2 : i < 2), &force, &torque);
        sat_vec3_add(&support, &support, &wheel->normal);
        wheel->spin += sat_fx16_div(wheel->speed, WHEEL_RADIUS);
        if (wheel->spin > SAT_FX16(6.283185)) wheel->spin -= SAT_FX16(6.283185);
        if (wheel->spin < 0) wheel->spin += SAT_FX16(6.283185);
    }
    car->airborne = contacts == 0;
    car->velocity.y -= GRAVITY;
    if (contacts) {
        sat_vec3_normalize(&support, &support);
        sat_vec3_t align;
        sat_vec3_cross(&align, &car->up, &support);
        add_scaled(&car->angular, &align, SAT_FX16(.11));
        sat_fx16_t yaw_moment = sat_vec3_dot(&torque, &car->up);
        add_scaled(&car->angular, &torque, SAT_FX16(.16));
        add_scaled(&car->angular, &car->up, sat_fx16_mul(yaw_moment, SAT_FX16(.24)));
        add_scaled(&car->velocity, &force, SAT_FX16(.25));
        add_scaled(&car->velocity, &car->up, -SAT_FX16(.0079));
        car->jump_window = 0;
        car->launch_up = (sat_vec3_t){0};
        if (jump) {
            car->launch_up = car->up;
            car->launch_forward = car->forward;
            add_scaled(&car->velocity, &car->up, SAT_FX16(.169));
            car->jump_window = 60;
            car->pitch_ready = 0;
            car->airborne = 1;
        }
    } else {
        if (input->pitch <= SAT_FX16(.5)) car->pitch_ready = 1;
        if (car->jump_window && jump) {
            add_scaled(&car->velocity, &car->forward, sat_fx16_mul(input->pitch,SAT_FX16(.22)));
            add_scaled(&car->velocity, &right, sat_fx16_mul(steer,SAT_FX16(.22)));
            add_scaled(&car->velocity, &car->up, SAT_FX16(.044));
            add_scaled(&car->angular, &right, -sat_fx16_mul(input->pitch,SAT_FX16(.24)));
            add_scaled(&car->angular, &car->forward, -sat_fx16_mul(steer,SAT_FX16(.24)));
            car->jump_window = 0;
        }
        if (car->jump_window) --car->jump_window;
        /* Release the stick after takeoff before a held forward input pitches the nose. */
        if (car->pitch_ready)
            add_scaled(&car->angular, &right, -sat_fx16_mul(input->pitch,SAT_FX16(.006)));
        add_scaled(&car->angular, &car->up, sat_fx16_mul(steer,SAT_FX16(.006)));
        add_scaled(&car->angular, &car->forward, sat_fx16_mul(input->roll,SAT_FX16(.012)));
        if (!input->roll && !input->pitch && !steer) {
            sat_vec3_t world_up = {0,SAT_FX16_ONE,0}, align;
            sat_vec3_cross(&align, &car->up, &world_up);
            if (car->up.y < -SAT_FX16(.98)) align = right;
            add_scaled(&car->angular, &align, SAT_FX16(.023));
        }
    }
    car->boosting = input->boost && car->fuel > 0;
    if (car->boosting) {
        --car->fuel;
        add_scaled(&car->velocity, &car->forward, contacts ? SAT_FX16(.00372) : SAT_FX16(.0124));
    }
    sat_vec3_scale(&car->angular, &car->angular, contacts ? SAT_FX16(.74) : SAT_FX16(.91));
    sat_vec3_scale(&car->velocity, &car->velocity, SAT_FX16(.9917));
    sat_vec3_add(&car->center, &car->center, &car->velocity);
    rotate(&car->up, &car->angular);
    rotate(&car->forward, &car->angular);
    sat_vec3_cross(&right, &car->up, &car->forward);
    sat_vec3_cross(&car->forward, &right, &car->up);
    sat_vec3_normalize(&car->forward, &car->forward);
    chassis(car);
    model_origin(car);
}

void drive_controls(Drive *car, int throttle, int steer, int jump, int drift, int boost)
{
    const Controls input = {
        .throttle = SAT_CLAMP(throttle,-1,1) * SAT_FX16_ONE,
        .steer = SAT_CLAMP(steer,-1,1) * SAT_FX16_ONE,
        .jump = jump && !car->jump_held, .drift = drift, .boost = boost
    };
    car->jump_held = jump;
    drive_apply(car,&input);
}

void drive_step(Drive *car, int throttle, int steer, int jump, int drift)
{
    drive_controls(car, throttle, steer, jump, drift, 0);
}

void drive_tick(Drive *car, int throttle, int steer, int jump)
{
    drive_step(car, throttle, steer, jump, 0);
}

void drive_camera_points(const Drive *car, sat_vec3_t *eye, sat_vec3_t *target)
{
    *eye = car->center;
    *target = car->center;
    add_scaled(eye, &car->up, SAT_FX16(3.6));
    add_scaled(eye, &car->forward, SAT_FX16(-7));
    add_scaled(target, &car->forward, SAT_FX16(4.6));
    add_scaled(target, &car->up, SAT_FX16(.7));

    /* The chase offset can put the eye outside a bend even with all four
       wheels on the track. Slide it inside, leaving room for the near plane. */
    const sat_fx16_t margin = SAT_FX16(.6);
    for (unsigned i = 0; i < sizeof(arena_profile)/sizeof(*arena_profile); ++i) {
        const Plane *plane = &arena_profile[i];
        const sat_fx16_t gap = clearance(plane, eye);
        if (gap < margin) {
            const sat_vec3_t normal = {plane->nx, plane->ny, 0};
            add_scaled(eye, &normal, margin - gap);
        }
    }
    sat_fx16_t limit = ARENA_HALF_LENGTH - margin;
    if (sat_fx16_abs(eye->x) < GOAL_HALF_WIDTH - margin && eye->y < GOAL_HEIGHT - margin)
        limit += SAT_FX16(23);
    eye->z = SAT_CLAMP(eye->z, -limit, limit);
}

sat_result_t drive_camera(const Drive *car, sat_mat4_t *view)
{
    sat_vec3_t eye, target;
    drive_camera_points(car, &eye, &target);
    return sat_mat4_look_at(view, &eye, &target, &car->up);
}

void kickoff(Drive *car, Ball *ball)
{
    drive_spawn(car, -SAT_FX16(70), 0);
    ball->position = (sat_vec3_t){0, BALL_RADIUS, 0};
    ball->velocity = (sat_vec3_t){0};
    sat_mat4_identity(&ball->rotation);
}

static sat_obb3_t car_box(const Drive *car)
{
    sat_obb3_t box = {
        .center = car->center,
        .half = {SAT_FX16(.715), SAT_FX16(.43), SAT_FX16(1.5)},
        .axis = {{0},car->up,car->forward}
    };
    sat_vec3_cross(&box.axis[0],&car->up,&car->forward);
    return box;
}

void car_contact(Drive *a, Drive *b)
{
    sat_vec3_t delta;
    sat_vec3_sub(&delta,&b->center,&a->center);
    if (sat_fx16_abs(delta.x) > SAT_FX16(3.5) || sat_fx16_abs(delta.z) > SAT_FX16(3.5) ||
        sat_fx16_abs(delta.y) > SAT_FX16(3.5)) return;

    sat_obb3_t first = car_box(a), second = car_box(b);
    sat_obb3_contact_t contact;
    uint8_t found;
    if (sat_obb3_contact(&first,&second,&contact,&found) != SAT_OK || !found) return;

    const sat_fx16_t separation = contact.depth/2 + 1;
    add_scaled(&a->center,&contact.normal,-separation);
    add_scaled(&b->center,&contact.normal,separation);
    sat_vec3_sub(&delta,&a->velocity,&b->velocity);
    const sat_fx16_t closing = sat_vec3_dot(&delta,&contact.normal);
    if (closing > 0) {
        const sat_fx16_t impulse = sat_fx16_mul(closing,SAT_FX16(.6));
        add_scaled(&a->velocity,&contact.normal,-impulse);
        add_scaled(&b->velocity,&contact.normal,impulse);
    }
    chassis(a);
    chassis(b);
    model_origin(a);
    model_origin(b);
}

static int hit_ball(const Ball *ball, const Drive *car, sat_vec3_t *push, sat_vec3_t *impulse)
{
    sat_vec3_t delta;
    sat_vec3_sub(&delta,&ball->position,&car->center);
    if (sat_fx16_abs(delta.x) > SAT_FX16(4) || sat_fx16_abs(delta.z) > SAT_FX16(4) ||
        sat_fx16_abs(delta.y) > SAT_FX16(4)) return 0;
    const sat_obb3_t box = car_box(car);
    const sat_sphere_t sphere = {ball->position,BALL_RADIUS};
    sat_obb3_contact_t contact;
    uint8_t found;
    if (sat_obb3_sphere_contact(&box,&sphere,&contact,NULL,&found) != SAT_OK || !found) return 0;
    add_scaled(push,&contact.normal,contact.depth);
    sat_vec3_sub(&delta,&car->velocity,&ball->velocity);
    const sat_fx16_t impact = sat_vec3_dot(&delta,&contact.normal);
    if (impact > 0)
        add_scaled(impulse,&contact.normal,sat_fx16_mul(impact,SAT_FX16(1.65)));
    return 1;
}

static void bounce(Ball *ball, const sat_vec3_t *normal, sat_fx16_t gap)
{
    if (gap >= BALL_RADIUS) return;
    add_scaled(&ball->position, normal, BALL_RADIUS - gap);
    sat_fx16_t speed = sat_vec3_dot(&ball->velocity, normal);
    if (speed < 0)
        add_scaled(&ball->velocity, normal, -sat_fx16_mul(speed, SAT_FX16(1.65)));
}

static void advance_ball(Ball *ball)
{
    ball->velocity.y -= SAT_FX16(.00564);
    sat_vec3_scale(&ball->velocity, &ball->velocity, SAT_FX16(.99916));
    sat_vec3_add(&ball->position, &ball->position, &ball->velocity);
}

/* Shared by the match and the bot. Return the goal side without updating
   the score or resetting a kickoff. The central strip only needs two planes. */
static int ball_arena(Ball *ball)
{
    if (sat_fx16_abs(ball->position.x) <= ARENA_HALF_WIDTH - ARENA_RADIUS - BALL_RADIUS) {
        const sat_vec3_t floor = {0,SAT_FX16_ONE,0}, roof = {0,-SAT_FX16_ONE,0};
        bounce(ball,&floor,ball->position.y);
        bounce(ball,&roof,ARENA_HEIGHT - ball->position.y);
    } else {
        for (unsigned i = 0; i < sizeof(arena_profile)/sizeof(*arena_profile); ++i) {
            const Plane *p = &arena_profile[i];
            const sat_vec3_t normal = {p->nx,p->ny,0};
            bounce(ball, &normal, clearance(p, &ball->position));
        }
    }
    sat_fx16_t z = ball->position.z;
    if (sat_fx16_abs(ball->position.x) <= GOAL_HALF_WIDTH - BALL_RADIUS &&
        ball->position.y <= GOAL_HEIGHT - BALL_RADIUS) {
        if (sat_fx16_abs(z) > ARENA_HALF_LENGTH + BALL_RADIUS) {
            return z > 0 ? 1 : -1;
        }
    } else {
        sat_vec3_t normal = {0,0,z > 0 ? -SAT_FX16_ONE : SAT_FX16_ONE};
        bounce(ball, &normal, ARENA_HALF_LENGTH - sat_fx16_abs(z));
    }
    if (ball->position.y <= BALL_RADIUS + SAT_FX16(.05)) {
        if (sat_fx16_abs(ball->velocity.y) < SAT_FX16(.01))
            ball->velocity.y = 0;
    }
    return 0;
}

int ball_predict_step(Ball *ball)
{
    advance_ball(ball);
    return ball_arena(ball);
}

static int play_ball(Ball *ball, Drive *const cars[], unsigned count)
{
    advance_ball(ball);
    /* Sample all contacts against the same position and velocity. */
    sat_vec3_t push = {0}, impulse = {0};
    int hits = 0;
    for (unsigned i = 0; i < count; ++i) hits += hit_ball(ball, cars[i], &push, &impulse);
    if (hits) {
        add_scaled(&ball->position,&push,SAT_FX16_ONE/hits);
        add_scaled(&ball->velocity,&impulse,SAT_FX16_ONE/hits);
    }
    for (unsigned i = 1; i < count; ++i)
        for (unsigned k = 0; k < i; ++k) car_contact(cars[k],cars[i]);
    const int goal = ball_arena(ball);
    if (goal) {
        if (goal > 0) ++ball->blue;
        else ++ball->orange;
        return goal;
    }
    if (ball->position.y <= BALL_RADIUS + SAT_FX16(.05) &&
        (ball->velocity.x || ball->velocity.z)) {
        sat_mat4_t rx, rz, roll;
        sat_mat4_rotate_x(&rx, sat_fx16_mul(ball->velocity.z, SAT_FX16(28.22)));
        sat_mat4_rotate_z(&rz, -sat_fx16_mul(ball->velocity.x, SAT_FX16(28.22)));
        sat_mat4_multiply(&roll, &rx, &rz);
        sat_mat4_multiply(&ball->rotation, &roll, &ball->rotation);
    }
    return 0;
}

int ball_play(Ball *ball, Drive *cars, unsigned count)
{
    Drive *each[MAX_CARS];
    for (unsigned i = 0; i < count; ++i) each[i] = &cars[i];
    return play_ball(ball,each,count);
}

int ball_tick(Ball *ball, Drive *car, Drive *opponent)
{
    Drive *const cars[] = {car,opponent};
    return play_ball(ball,cars,opponent ? 2 : 1);
}
