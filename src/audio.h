#ifndef LEAGUE_AUDIO_H
#define LEAGUE_AUDIO_H

#include <saturn/cdfs.h>
#include "drive.h"

/* Loads the sound bank from the disc. Without it the game stays silent. */
void audio_init(void);
/* Once per drawn frame, after the simulation steps: what changed since the
   last call decides what is heard. `opponent` is NULL in practice. */
void audio_update(const Drive *car, const Drive *opponent, const Ball *ball, int drifting);
void audio_restart(int mode_changed);
void audio_camera(void);

#endif
