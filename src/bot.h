#ifndef LEAGUE_BOT_H
#define LEAGUE_BOT_H

#include "drive.h"

typedef struct {
    sat_vec3_t target;
    unsigned remaining;
    int support;        /* A teammate has the ball: cover the goal instead. */
} Bot;

Controls bot_input(Bot *bot, const Drive *car, const Ball *ball, const Drive *player);

#endif
