#ifndef LEAGUE_FIELD_LINES_H
#define LEAGUE_FIELD_LINES_H

#include <saturn/scene.h>

enum { FIELD_LINES_MAX = 64 };

/* The pitch markings as one mesh of flat quads just above the turf. They stay
   geometry, rather than part of the turf image, so they keep their edges next
   to the camera and never vanish between two screen lines far away. */
sat_result_t field_lines_init(sat_scene3d_instance_t *instance);

#endif
