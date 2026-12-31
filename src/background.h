#ifndef LEAGUE_BACKGROUND_H
#define LEAGUE_BACKGROUND_H

#include <saturn/math3d.h>

/* Lay the turf on the VDP2 for this view. Returns 0 when the plane cannot show
   it (a rolled camera, or one above the ramps): draw the floor panels then. */
int background_place_turf(const sat_mat4_t *view, const sat_vec3_t *eye,
                          sat_fx16_t fov, sat_fx16_t near, sat_fx16_t far);
/* Initialize once, then submit once per frame before the VBlank layer commit. */
sat_result_t background_init(void);
sat_result_t background_submit(const sat_mat4_t *view, sat_fx16_t eye_height, unsigned focal);

#endif
