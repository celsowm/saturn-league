#pragma once
#include <saturn/saturn.h>

/* SMALL has capitals, digits and a few signs, NUMBER digits with + and :,
   TITLE the letters of the match banners and COUNT those of "3 2 1 GO!". */
typedef enum { TEXT_SMALL, TEXT_NUMBER, TEXT_TITLE, TEXT_COUNT, TEXT_FONTS } TextFont;
typedef enum { TEXT_WHITE, TEXT_GOLD, TEXT_GREEN, TEXT_BLUE, TEXT_ORANGE, TEXT_STYLES } TextStyle;

/* Uploads the letters. Needs the shared palette. */
void text_init(void);
/* Draws a line centred on a column of the screen, from its top row down. */
void text_draw(TextFont font, TextStyle style, const char *text, int center, int top);
