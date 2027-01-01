#include "music.h"
#include <saturn/cdda.h>

/* The match songs play under the sound effects. */
enum { MENU_TRACK = 2, SONGS = 3, MENU_LEVEL = SAT_CDDA_LEVEL_MAX - 1, MATCH_LEVEL = SAT_CDDA_LEVEL_MAX - 2 };

static sat_cd_block_t *drive;
static sat_cd_toc_t toc;
static uint8_t level;

static void play(uint8_t track, uint8_t volume)
{
    uint32_t start, length;
    level = drive && sat_cd_toc_audio_track(&toc,track,&start,&length) == SAT_OK &&
            sat_cdda_play(drive,start,length) == SAT_OK ? volume : 0;
    music_refresh();
}

void music_start(sat_cd_block_t *block)
{
    drive = sat_cd_read_toc(block,&toc) == SAT_OK ? block : 0;
    music_menu();
}

void music_menu(void)
{
    play(MENU_TRACK,MENU_LEVEL);
}

void music_match(unsigned seed)
{
    static unsigned next;
    static int chosen;
    if (!chosen) next = seed, chosen = 1;
    play(MENU_TRACK + 1 + next++ % SONGS,MATCH_LEVEL);
}

void music_stop(void)
{
    level = 0;
    music_refresh();
}

void music_refresh(void)
{
    sat_cdda_set_level(level);
}
