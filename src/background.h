#ifndef LEAGUE_BACKGROUND_H
#define LEAGUE_BACKGROUND_H

#include <saturn/math3d.h>

/* Initialize once, then submit once per frame before the VBlank layer commit. */
sat_result_t background_init(void);
sat_result_t background_submit(const sat_mat4_t *view, sat_fx16_t eye_height, unsigned focal);

#endif
