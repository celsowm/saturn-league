#include "sway.h"

/* A soft, lightly damped spring: about two bounces a second. */
#define STIFFNESS SAT_FX16(.04)
#define DAMPING SAT_FX16(.12)
/* More than this in one tick is a car being placed, not driven. */
#define TELEPORT SAT_FX16(.5)

static void spring(sat_fx16_t *value, sat_fx16_t *speed, sat_fx16_t kick, sat_fx16_t low, sat_fx16_t high)
{
    *speed += kick - sat_fx16_mul(*value,STIFFNESS) - sat_fx16_mul(*speed,DAMPING);
    *value += *speed;
    if (*value < low || *value > high) {
        *value = SAT_CLAMP(*value,low,high);
        *speed = 0;
    }
}

void sway_tick(Sway *sway, const Drive *car)
{
    sat_vec3_t change, right;
    sat_vec3_sub(&change,&car->velocity,&sway->velocity);
    sway->velocity = car->velocity;
    if (sat_fx16_abs(change.x) > TELEPORT || sat_fx16_abs(change.y) > TELEPORT ||
        sat_fx16_abs(change.z) > TELEPORT) {
        *sway = (Sway){.velocity = car->velocity};
        return;
    }
    sat_vec3_cross(&right,&car->up,&car->forward);
    /* Speeding up lifts the nose, turning leans the body outwards, and a
       push from below (a jump, a landing) squashes it onto the wheels. */
    spring(&sway->pitch,&sway->pitch_speed,
           sat_fx16_mul(sat_vec3_dot(&change,&car->forward),SAT_FX16(.3)),-SAT_FX16(.07),SAT_FX16(.07));
    spring(&sway->roll,&sway->roll_speed,
           sat_fx16_mul(sat_vec3_dot(&change,&right),SAT_FX16(.4)),-SAT_FX16(.11),SAT_FX16(.11));
    spring(&sway->heave,&sway->heave_speed,
           -sat_fx16_mul(sat_vec3_dot(&change,&car->up),SAT_FX16(.2)),-SAT_FX16(.08),SAT_FX16(.08));
}

sat_fx16_t sway_rise(const Sway *sway, sat_fx16_t x, sat_fx16_t z)
{
    const sat_fx16_t rise = sway->heave + sat_fx16_mul(sway->pitch,z) + sat_fx16_mul(sway->roll,x);
    /* Never far enough down for the arches to swallow the wheels. */
    return SAT_CLAMP(rise,-SAT_FX16(.09),SAT_FX16(.14));
}
