#ifndef LEAGUE_DRIVE_H
#define LEAGUE_DRIVE_H

#include <saturn/math3d.h>
#include <saturn/input.h>
#include "arena_dimensions.h"

#define BALL_RADIUS SAT_FX16(2.03)
#define GOAL_HALF_WIDTH SAT_FX16(33)
#define GOAL_HEIGHT SAT_FX16(33)
#define MAX_FUEL (8*60)
#define MAX_CARS 4

typedef struct {
    sat_vec3_t position, velocity;
    sat_mat4_t rotation;
    unsigned blue, orange;
} Ball;

typedef struct {
    sat_fx16_t throttle, steer, pitch, roll;
    int jump, drift, boost;
} Controls;

typedef struct {
    int contact;
    sat_fx16_t compression, steering, spin, speed;
    sat_vec3_t normal;
} Wheel;

typedef struct {
    sat_vec3_t position;  /* Model origin on the bottom of the tires. */
    sat_vec3_t center, forward, up, velocity, angular;
    sat_vec3_t launch_up, launch_forward;
    Wheel wheels[4];      /* Front left, front right, rear left, rear right. */
    sat_fx16_t speed;
    int airborne;
    int jump_held, jump_window, pitch_ready;
    int fuel;
    int boosting;
} Drive;

void kickoff(Drive *car, Ball *ball);
/* Advance only the physical trajectory, returning the goal side or zero. */
int ball_predict_step(Ball *ball);
/* Adds a goal to the score and returns its side, or zero. The next kickoff is
   the caller's. */
int ball_play(Ball *ball, Drive *cars, unsigned count);
/* The cars of a duel, which need not be neighbours in memory. */
int ball_tick(Ball *ball, Drive *car, Drive *opponent);
void car_contact(Drive *a, Drive *b);
void drive_spawn(Drive *car, sat_fx16_t z, sat_fx16_t heading);
/* Moves a car sideways, before it starts. */
void drive_shift(Drive *car, sat_fx16_t x);
void drive_tick(Drive *car, int throttle, int steer, int jump);
void drive_step(Drive *car, int throttle, int steer, int jump, int drift);
Controls drive_input(uint16_t held, const sat_analog_state_t *analog);
void drive_apply(Drive *car, const Controls *input);
void drive_controls(Drive *car, int throttle, int steer, int jump, int drift, int boost);
void drive_camera_points(const Drive *car, sat_vec3_t *eye, sat_vec3_t *target);
sat_result_t drive_camera(const Drive *car, sat_mat4_t *view);

#endif
