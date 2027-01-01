#ifndef LEAGUE_SWAY_H
#define LEAGUE_SWAY_H

#include "drive.h"

/* The body riding on its springs. Only the picture moves: the physics never
   reads it. Heave in units, pitch (nose up) and roll (right side up) in
   units of rise per unit of distance from the centre. */
typedef struct {
    sat_vec3_t velocity;  /* The car's, one tick ago. */
    sat_fx16_t heave, pitch, roll;
    sat_fx16_t heave_speed, pitch_speed, roll_speed;
} Sway;

/* One step of 1/60 s, after the car has moved. */
void sway_tick(Sway *sway, const Drive *car);
/* How far a point of the body rises, x to the right and z to the front. */
sat_fx16_t sway_rise(const Sway *sway, sat_fx16_t x, sat_fx16_t z);

#endif
