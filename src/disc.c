#include "disc.h"
#include "music.h"
#include <saturn/cd_mount.h>

static sat_cd_block_t block;
static sat_cd_device_t device;
static sat_cdfs_volume_t volume;
static int mounted;

void disc_play_music(void)
{
    if (mounted) music_start(&block);
}

int disc_load(const char *name, void *target, uint32_t bytes)
{
    sat_cdfs_file_t file;
    uint32_t read = 0;
    if (!mounted) mounted = sat_cd_mount_default(&block, 0, 0, &device, 0, &volume) == SAT_OK;
    return mounted && sat_cdfs_lookup(&volume, name, &file) == SAT_OK && file.size == bytes &&
           sat_cdfs_read_at(&volume, &file, 0, target, bytes, &read) == SAT_OK && read == bytes;
}
