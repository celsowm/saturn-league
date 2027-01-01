/* The boot program (0.BIN): the LibSaturn movie, then the title screen, then
   the game (GAME.BIN). The movie player needs about half of Work RAM High, so
   it lives in a program of its own. */
#include <saturn/audio.h>
#include <saturn/cd_mount.h>
#include <saturn/color.h>
#include <saturn/exec.h>
#include <saturn/input.h>
#include <saturn/loader.h>
#include <saturn/movie.h>
#include <saturn/saturn.h>
#include <saturn/vdp2.h>
#include <saturn/vdp2_color_offset.h>
#include <saturn/vdp2_layers.h>
#include <saturn/video.h>

#include "music.h"
#include "title_art.h"

enum {
    TITLE_WIDTH = 640, LOADING_WIDTH = 320, HEIGHT = 224,
    SHADOW_CODE = 254, TEXT_CODE = 255, BLINK_FIELDS = 30
};

static sat_cd_block_t block;
static sat_cd_device_t device;
static sat_cdfs_volume_t volume;
static sat_movie_player_t player;

static void show_picture(const uint16_t *pixels, uint16_t width, uint8_t bitmap_size, uint16_t stride)
{
    const sat_video_mode_t mode = {width, HEIGHT, SAT_VIDEO_INTERLACE_NONE, 0};
    SAT_PANIC_IF_ERROR(sat_video_set_display_mode(&mode));
    for (unsigned y = 0; y < HEIGHT; ++y)
        SAT_PANIC_IF_ERROR(sat_vdp2_vram_write_words(y * stride/2, &pixels[y * width/2], width/2));

    sat_vdp2_layer_config_t layer;
    sat_vdp2_layer_config_default(SAT_VDP2_NBG0, &layer);
    layer.bitmap = 1;
    layer.bitmap_size = bitmap_size;
    layer.color_mode = SAT_VDP2_COLOR_MODE_256;
    layer.priority = 1;                     /* under the VDP1 loading bar */
    layer.transparent = 0;
    for (unsigned i = 0; i < 4; ++i) layer.plane_address[i] = 0;
    SAT_PANIC_IF_ERROR(sat_vdp2_layer_configure(&layer));
    SAT_PANIC_IF_ERROR(sat_vdp2_layer_set_pattern_name_base(SAT_VDP2_NBG0, 0));
    SAT_PANIC_IF_ERROR(sat_vdp2_layers_commit());
}

static void show_title(void)
{
    SAT_PANIC_IF_ERROR(sat_vdp2_palette_upload(title_palette, sizeof(title_palette)/2, 0));
    const uint16_t shadow = SAT_RGB555(2,2,6);
    SAT_PANIC_IF_ERROR(sat_vdp2_palette_upload(&shadow, 1, SHADOW_CODE));
    show_picture(title_pixels, TITLE_WIDTH, SAT_VDP2_BITMAP_1024X256, 1024);
}

/* LibSaturn's loading screen in the game's colours, over the art. It draws on
   the VDP1, which stays at 320 dots, so the picture changes to match. */
static void load_game(void)
{
    static sat_loading_screen_t screen;
    const uint16_t ink = SAT_RGB555(31,31,31);
    SAT_PANIC_IF_ERROR(sat_wait_vblank());
    SAT_PANIC_IF_ERROR(sat_vdp2_palette_upload(&ink, 1, TEXT_CODE));
    show_picture(loading_pixels, LOADING_WIDTH, SAT_VDP2_BITMAP_512X256, 512);
    SAT_PANIC_IF_ERROR(sat_vdp2_sprite_set_priority(6));
    SAT_PANIC_IF_ERROR(sat_vdp2_layers_commit());
    sat_loading_screen_default(&screen);
    screen.frame = SAT_RGB555(31,31,31);
    screen.track = SAT_RGB555(3,3,9);
    screen.fill = SAT_RGB555(18,8,31);
    screen.fill_alt = SAT_RGB555(9,16,31);
    screen.segments = 20;
    screen.width = 198;                     /* 20 segments of 8, 19 gaps of 2 */
    screen.x = (LOADING_WIDTH - 198)/2;
    screen.y = 200;
    /* Show the empty bar at once: the first chunk takes a while. */
    SAT_PANIC_IF_ERROR(sat_loading_screen_present(&screen, 0, 2));
    SAT_PANIC_IF_ERROR(sat_exec_keep_display_progress(&volume, "GAME.BIN", 0, 0,
                                                      sat_loading_screen_progress, &screen));
}

/* START on either pad. A press that was already down, the one that skipped the
   movie, does not count. */
static void wait_for_start(void)
{
    int ready = 0, pressed = 0;
    for (unsigned field = 0; ; ++field) {
        SAT_PANIC_IF_ERROR(sat_wait_vblank());
        const uint16_t ink = field / BLINK_FIELDS % 2 ? SAT_RGB555(14,10,22) : SAT_RGB555(31,31,31);
        SAT_PANIC_IF_ERROR(sat_vdp2_palette_upload(&ink, 1, TEXT_CODE));
        SAT_PANIC_IF_ERROR(sat_input_poll());
        const int start = !!((sat_pad_held_port(0) | sat_pad_held_port(1)) & SAT_PAD_START);
        /* Leave only once START is up again, or the game would see it too. */
        if (ready && pressed && !start) return;
        if (!start) ready = 1;
        else if (ready) pressed = 1;
    }
}

int main(void)
{
    static const sat_video_config_t video = {320, 224, SAT_VIDEO_AUTO, 0};
    SAT_PANIC_IF_ERROR(sat_init(&video));
    SAT_PANIC_IF_ERROR(sat_audio_init());
    SAT_PANIC_IF_ERROR(sat_cd_mount_default(&block, 0, 0, &device, 0, &volume));

    /* The CPU copies each picture: SCU DMA showed static on a SAROO. A missing
       or broken movie must not keep the player from the game. */
    static const sat_movie_play_options_t options = {SAT_PAD_START, 10, 20, 0, 1, {0, 0}};
    uint8_t skipped = 0;
    (void)sat_movie_play(&player, &volume, &block, "LSINTRO.MOV", &options, &skipped, 0);

    show_title();
    SAT_PANIC_IF_ERROR(sat_vdp2_color_offset_disable(SAT_VDP2_LAYER_ALL));
    music_start(&block);
    wait_for_start();

    /* The drive is needed for the game. */
    music_stop();
    load_game();
    for (;;) {}
}
