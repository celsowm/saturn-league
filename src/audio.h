#ifndef LEAGUE_AUDIO_H
#define LEAGUE_AUDIO_H

#include <saturn/cdfs.h>
#include "match.h"

/* Loads the sound bank from the disc. Without it the game stays silent. */
void audio_init(void);
/* Once per drawn frame, after the simulation steps: what changed since the
   last call and the match events decide what is heard. */
void audio_update(const Match *match, int drifting);
/* Instead of audio_update while the game is paused. */
void audio_pause(void);
void audio_confirm(void);
void audio_camera(void);

#endif
