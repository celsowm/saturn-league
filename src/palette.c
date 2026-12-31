#include "palette.h"
#include <saturn/color.h>
#include <saturn/vdp2.h>

/* Code 0 is transparent, 1 is the HUD font, 254 is the VDP1 shadow and 255
   ends a texture row. */
enum { BANK = 0, FIRST = 2, LAST = 253 };
uint16_t shared_palette[256];
static unsigned used = FIRST;

sat_result_t palette_init(void)
{
    shared_palette[1] = SAT_COLOR_WHITE;
    return sat_vdp2_sprite_palette_bank_set(BANK);
}

uint8_t palette_code(uint16_t rgb555)
{
    const uint16_t color = rgb555 | 0x8000u;
    for (unsigned i = 1; i < used; ++i)
        if (shared_palette[i] == color) return i;
    SAT_PANIC_IF_ERROR(used <= LAST ? SAT_OK : SAT_ERR_CAPACITY);
    shared_palette[used] = color;
    SAT_PANIC_IF_ERROR(sat_vdp2_palette_upload(&color, 1, BANK*256 + used));
    return used++;
}

uint16_t palette_ink(uint16_t rgb555)
{
    return 0x8000u | palette_code(rgb555);
}
