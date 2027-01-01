#ifndef LEAGUE_MUSIC_H
#define LEAGUE_MUSIC_H

#include <saturn/cd_block.h>

/* CD audio: the menu theme on track 2 and a song for each match after it,
   looping. Any later read of the disc stops the music, so start it once
   everything is loaded. A disc without the tracks stays silent. */
void music_start(sat_cd_block_t *block);
/* The menu theme, from the start. */
void music_menu(void);
/* The next match song. `seed` picks the first one. */
void music_match(unsigned seed);
void music_stop(void);
/* Sound effects can overwrite the CD's volume, so call this after each sound
   update. */
void music_refresh(void);

#endif
