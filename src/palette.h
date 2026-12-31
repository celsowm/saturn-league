#pragma once
#include <saturn/saturn.h>

/* In the 640-wide modes a VDP1 pixel is a code into one 256-colour palette.
   Every texture, polygon and HUD colour of the game shares that palette. */
extern uint16_t shared_palette[256];

/* The caller has loaded the HUD font, which owns codes 0 and 1. */
sat_result_t palette_init(void);
/* The colour's palette code, added on first use. */
uint8_t palette_code(uint16_t rgb555);
/* The same code as a polygon colour. */
uint16_t palette_ink(uint16_t rgb555);
