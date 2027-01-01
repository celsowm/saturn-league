#include "match.h"

const sat_vec3_t pad_places[PAD_COUNT] = {
    {-SAT_FX16(66),0,-SAT_FX16(115)}, {SAT_FX16(66),0,-SAT_FX16(115)},
    {-SAT_FX16(66),0,0},              {SAT_FX16(66),0,0},
    {-SAT_FX16(66),0,SAT_FX16(115)},  {SAT_FX16(66),0,SAT_FX16(115)}
};

int match_leader(const Match *match)
{
    return (match->ball.blue > match->ball.orange) - (match->ball.blue < match->ball.orange);
}

static void place_cars(Match *match)
{
    kickoff(&match->cars[BLUE],&match->ball);
    drive_spawn(&match->cars[ORANGE],SAT_FX16(70),SAT_FX16(180));
    if (match->mode == TEAMS) {
        /* The mates start to the right of their captains, far enough ahead to
           be in the player's view. */
        drive_spawn(&match->cars[BLUE_MATE],-SAT_FX16(38),0);
        drive_spawn(&match->cars[ORANGE_MATE],SAT_FX16(38),SAT_FX16(180));
        drive_shift(&match->cars[BLUE_MATE],-SAT_FX16(22));
        drive_shift(&match->cars[ORANGE_MATE],SAT_FX16(22));
    }
    /* The captains go for the ball. The bots plan on different ticks, to spread
       the work. */
    for (unsigned i = 0; i < MAX_CARS; ++i) match->bots[i] = (Bot){.remaining = i/2*6, .support = i >= BLUE_MATE};
    match->events |= EVENT_RESET;
    match->waiting = 0;
    if (match->mode == PRACTICE) {
        match->phase = PLAY;
        match->timer = 0;
        return;
    }
    /* Half a tank: the pads are worth a detour. */
    for (unsigned i = 0; i < match->car_count; ++i) match->cars[i].fuel = MAX_FUEL/2;
    for (unsigned i = 0; i < PAD_COUNT; ++i) match->pads[i] = 0;
    match->phase = COUNTDOWN;
    match->timer = COUNTDOWN_TICKS;
}

void match_start(Match *match, MatchMode mode)
{
    *match = (Match){
        .mode = mode, .clock = MATCH_TICKS,
        .car_count = mode == PRACTICE ? 1 : mode == TEAMS ? 4 : 2
    };
    place_cars(match);
    /* Beside the ball, facing a wall: the shortest way to the ceiling. */
    if (mode == PRACTICE) drive_spawn(&match->cars[BLUE],SAT_FX16(20),SAT_FX16(90));
}

static int human(const Match *match, unsigned car)
{
    if (match->demo) return 0;
    return car == BLUE || (car == ORANGE && match->mode == LOCAL) || (car == BLUE_MATE && match->partner);
}

static int pick_up(const Drive *car, const sat_vec3_t *pad)
{
    const sat_fx16_t reach = SAT_FX16(5);
    return car->fuel < MAX_FUEL && car->center.y < SAT_FX16(3.5) &&
           sat_fx16_abs(car->center.x - pad->x) < reach && sat_fx16_abs(car->center.z - pad->z) < reach;
}

static void update_pads(Match *match)
{
    for (unsigned i = 0; i < PAD_COUNT; ++i) {
        if (match->pads[i]) {
            --match->pads[i];
            continue;
        }
        for (unsigned k = 0; k < match->car_count; ++k) {
            Drive *car = &match->cars[k];
            if (!pick_up(car,&pad_places[i])) continue;
            car->fuel = SAT_MIN(MAX_FUEL,car->fuel + PAD_FUEL);
            match->pads[i] = PAD_RESPAWN;
            if (human(match,k)) match->events |= EVENT_PICKUP;
        }
    }
}

static void finish(Match *match)
{
    match->phase = OVER;
    match->timer = 0;
    match->events |= EVENT_OVER;
}

static void run_clock(Match *match)
{
    if (match->overtime) {
        ++match->clock;
        return;
    }
    --match->clock;
    if (match->clock && match->clock <= 5*60 && match->clock % 60 == 0) match->events |= EVENT_BEEP;
    if (match->clock) return;
    if (match_leader(match)) {
        finish(match);
    } else {
        match->overtime = 1;
        place_cars(match);
    }
}

/* The goal goes off: cars near it are thrown away from the ball, up and
   spinning, harder the closer they are. */
static void blast(Match *match)
{
    const sat_fx16_t reach = SAT_FX16(55);
    for (unsigned i = 0; i < match->car_count; ++i) {
        Drive *car = &match->cars[i];
        sat_vec3_t away;
        sat_vec3_sub(&away,&car->center,&match->ball.position);
        if (sat_fx16_abs(away.x) >= reach || sat_fx16_abs(away.z) >= reach) continue;
        away.y = 0;
        const sat_fx16_t distance = sat_vec3_length(&away);
        if (distance >= reach) continue;
        /* A car on the very spot goes back into the pitch. */
        if (distance < SAT_FX16(.5))
            away = (sat_vec3_t){0, 0, match->ball.position.z > 0 ? -SAT_FX16_ONE : SAT_FX16_ONE};
        else
            sat_vec3_normalize(&away,&away);
        /* Never less than a third inside the reach. */
        const sat_fx16_t force = SAT_FX16_ONE - sat_fx16_mul(sat_fx16_div(distance,reach),SAT_FX16(.66));
        car->velocity.x += sat_fx16_mul(away.x,sat_fx16_mul(force,SAT_FX16(.9)));
        car->velocity.z += sat_fx16_mul(away.z,sat_fx16_mul(force,SAT_FX16(.9)));
        car->velocity.y += sat_fx16_mul(force,SAT_FX16(.32));
        /* Nose over tail, away from the blast. */
        car->angular.x += sat_fx16_mul(away.z,sat_fx16_mul(force,SAT_FX16(.2)));
        car->angular.z -= sat_fx16_mul(away.x,sat_fx16_mul(force,SAT_FX16(.2)));
        car->angular.y += i % 2 ? SAT_FX16(.05) : -SAT_FX16(.05);
        /* As after a jump: the wheels let go, and the camera stays level. */
        car->launch_up = (sat_vec3_t){0, SAT_FX16_ONE, 0};
        car->launch_forward = car->forward;
        car->jump_window = 60;
        car->pitch_ready = 0;
        car->airborne = 1;
    }
}

static void play(Match *match)
{
    if (match->timer) --match->timer;
    const int goal = ball_play(&match->ball,match->cars,match->car_count);
    if (match->mode == PRACTICE) match->cars[BLUE].fuel = MAX_FUEL;
    else update_pads(match);
    if (goal) {
        /* The clock stops until the next kickoff. */
        match->scorer = goal;
        match->phase = GOAL;
        match->timer = GOAL_TICKS;
        match->events |= EVENT_GOAL;
        blast(match);
    } else if (match->mode != PRACTICE) {
        run_clock(match);
    }
}

static void touch_cars(Match *match)
{
    for (unsigned i = 1; i < match->car_count; ++i)
        for (unsigned k = 0; k < i; ++k) car_contact(&match->cars[k],&match->cars[i]);
}

static sat_fx16_t flat_distance(const sat_vec3_t *a, const sat_vec3_t *b)
{
    return sat_fx16_abs(a->x - b->x) + sat_fx16_abs(a->z - b->z);
}

/* How far a car is from playing the ball, about where it will be by then.
   Having to come back around it costs extra. */
static sat_fx16_t ball_reach(const Match *match, unsigned index)
{
    const Drive *car = &match->cars[index];
    sat_vec3_t ball = match->ball.position;
    ball.x += match->ball.velocity.x*45;
    ball.z = SAT_CLAMP(ball.z + match->ball.velocity.z*45,-ARENA_HALF_LENGTH,ARENA_HALF_LENGTH);
    const sat_fx16_t ahead = car->center.z - ball.z;
    sat_fx16_t reach = flat_distance(&car->center,&ball);
    if (index % 2 ? ahead < 0 : ahead > 0) reach += SAT_FX16(30);
    return reach;
}

/* The player is the captain. The mate only plays the ball when it is much
   better placed, or any better if the player stands still. */
static int mate_plays(const Match *match, int playing)
{
    sat_fx16_t lead = ball_reach(match,BLUE) - ball_reach(match,BLUE_MATE);
    if (match->waiting > 16) lead += SAT_FX16(110);
    return lead > (playing ? SAT_FX16(14) : SAT_FX16(30));
}

static void turn_around(sat_vec3_t *v)
{
    v->x = -v->x;
    v->z = -v->z;
}

static Controls think(Match *match, unsigned index)
{
    Bot *bot = &match->bots[index];
    const Drive *car = &match->cars[index];
    if (match->car_count > 2) {
        /* One car of a side plays the ball. The margin keeps two bots from
           swapping all the time. */
        int support;
        if (index == BLUE_MATE && human(match,BLUE)) {
            support = !mate_plays(match,!bot->support);
        } else {
            const sat_fx16_t lead = ball_reach(match,index) - ball_reach(match,index ^ 2);
            support = bot->support ? lead > -SAT_FX16(8) : lead > SAT_FX16(8);
        }
        if (support != bot->support) bot->remaining = 0;
        bot->support = support;
    }
    /* The closest other car is the one to steer around. */
    const Drive *other = NULL;
    for (unsigned i = 0; i < match->car_count; ++i) {
        if (i == index) continue;
        if (!other || flat_distance(&match->cars[i].center,&car->center) <
                      flat_distance(&other->center,&car->center)) other = &match->cars[i];
    }
    if (index % 2) return bot_input(bot,car,&match->ball,other);
    /* The bot knows how to play for orange. Blue sees the pitch turned around. */
    Drive self = *car, obstacle = *other;
    Ball ball = match->ball;
    turn_around(&self.center);
    turn_around(&self.forward);
    turn_around(&self.up);
    turn_around(&obstacle.center);
    turn_around(&ball.position);
    turn_around(&ball.velocity);
    return bot_input(bot,&self,&ball,&obstacle);
}

void match_tick(Match *match, const Controls *first, const Controls *second)
{
    /* The cars wait at the kickoff and roll to a stop at the end. */
    const int still = match->phase == COUNTDOWN || match->phase == OVER;
    Controls inputs[MAX_CARS] = {0};
    for (unsigned i = 0; i < match->car_count && !still; ++i) {
        if (human(match,i)) inputs[i] = i == BLUE ? *first : *second;
        else if (match->phase == PLAY) inputs[i] = think(match,i);
    }
    for (unsigned i = 0; i < match->car_count; ++i) drive_apply(&match->cars[i],&inputs[i]);
    if (match->phase == PLAY)
        match->waiting = sat_fx16_abs(match->cars[BLUE].speed) < SAT_FX16(.1) ? match->waiting + 1 : 0;

    switch (match->phase) {
    case COUNTDOWN:
        if (match->timer % 60 == 0) match->events |= EVENT_BEEP;
        if (--match->timer) break;
        match->phase = PLAY;
        match->timer = GO_TICKS;
        match->events |= EVENT_GO;
        break;
    case PLAY:
        play(match);
        break;
    case GOAL:
        /* A victory lap without the ball. */
        touch_cars(match);
        if (--match->timer) break;
        if (match->overtime) finish(match);
        else place_cars(match);
        break;
    case OVER:
        touch_cars(match);
        break;
    }
}
