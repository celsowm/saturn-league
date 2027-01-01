#ifndef LEAGUE_FIELD_LINES_H
#define LEAGUE_FIELD_LINES_H

#include <saturn/scene.h>

enum { FIELD_LINES_MAX = 64 };

/* The pitch markings as flat quads just above the turf. The VDP2 turf has them
   painted on, but far away its thin cross lines fall between two screen lines:
   CROSS_LINES and FAR_CIRCLE cover only those. ALL_LINES goes with the VDP1
   floor panels, which have no markings of their own. */
typedef enum { ALL_LINES, CROSS_LINES, FAR_CIRCLE, FIELD_LINE_SETS } FieldLines;
sat_result_t field_lines_init(sat_scene3d_instance_t *instance, FieldLines set);

#endif
