#ifndef LEAGUE_MATCH_H
#define LEAGUE_MATCH_H

#include "bot.h"
#include "drive.h"

/* Ticks of 1/60 s. */
enum { MATCH_TICKS = 60*60, COUNTDOWN_TICKS = 3*60, GO_TICKS = 45, GOAL_TICKS = 150 };
enum { PAD_COUNT = 6, PAD_RESPAWN = 6*60, PAD_FUEL = MAX_FUEL/2 };

/* CPU and LOCAL are duels. In TEAMS each side has two cars. */
typedef enum { CPU, LOCAL, TEAMS, PRACTICE, MODE_COUNT } MatchMode;
typedef enum { COUNTDOWN, PLAY, GOAL, OVER } MatchPhase;

/* What happened since the caller last cleared the flags. */
enum {
    EVENT_RESET = 1, EVENT_BEEP = 2, EVENT_GO = 4, EVENT_GOAL = 8, EVENT_PICKUP = 16, EVENT_OVER = 32
};

/* Even cars are blue and play towards +Z. The first is always the player's. */
enum { BLUE, ORANGE, BLUE_MATE, ORANGE_MATE };

typedef struct {
    MatchMode mode;
    int demo;           /* The CPU drives every car. */
    int partner;        /* In TEAMS: a second player drives the blue mate. */
    MatchPhase phase;
    unsigned timer;     /* Ticks left in the phase; during play, of the GO sign. */
    unsigned clock;     /* Ticks left, or played once in overtime. */
    int overtime;
    int scorer;         /* 1 blue, -1 orange. */
    unsigned events;
    uint16_t pads[PAD_COUNT];  /* Ticks until the pad is back; 0 is ready. */
    unsigned car_count;
    unsigned waiting;   /* Ticks of play since the player last drove. */
    Drive cars[MAX_CARS];
    Bot bots[MAX_CARS];
    Ball ball;
} Match;

extern const sat_vec3_t pad_places[PAD_COUNT];

void match_start(Match *match, MatchMode mode);
/* One step. `second` drives the orange car in LOCAL and the blue mate for a
   partner in TEAMS; otherwise it is ignored. */
void match_tick(Match *match, const Controls *first, const Controls *second);
/* 1 blue, -1 orange, 0 level. */
int match_leader(const Match *match);

#endif
