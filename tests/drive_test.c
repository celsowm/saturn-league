#include "drive.h"
#include "match.h"
#include <assert.h>
#include <stdio.h>

typedef struct { sat_fx16_t nx, ny, offset; } Plane;
#include "arena_profile.h"

static void check_camera_clearance(const Drive *car)
{
    sat_vec3_t eye, target;
    drive_camera_points(car, &eye, &target);
    assert(sat_fx16_abs(eye.z) <= ARENA_HALF_LENGTH - SAT_FX16(.5));
    for (unsigned i = 0; i < sizeof(arena_profile)/sizeof(*arena_profile); ++i) {
        const Plane *p = &arena_profile[i];
        const sat_fx16_t gap = sat_fx16_mul(p->nx, eye.x) + sat_fx16_mul(p->ny, eye.y) - p->offset;
        assert(gap >= SAT_FX16(.5));
    }
}

static void lap(int direction)
{
    Drive car;
    drive_spawn(&car, 0, SAT_FX16(direction * 90));
    int on_roof = 0, on_walls = 0;
    FILE *trace = direction == 1 ? fopen("build/stadium/lap.csv", "w") : NULL;
    sat_fx16_t previous_x = 0;
    sat_fx16_t max_compression = 0;
    for (int step = 0; step < 1300; ++step) {
        drive_tick(&car, 1, 0, 0);
        assert(!car.airborne);
        if (trace) {
            fprintf(trace, "%d,%d,%d,%d", car.position.x, car.position.y,
                    car.forward.x, car.forward.y);
            for (int i=0; i<4; ++i)
                fprintf(trace, ",%d,%d", car.wheels[i].spin, car.wheels[i].compression);
            fputc('\n', trace);
        }
        assert(car.position.y >= SAT_FX16(-.12) && car.position.y <= ARENA_HEIGHT + SAT_FX16(.12));
        for (int i=0; i<4; ++i) {
            assert(car.wheels[i].contact);
            if (car.wheels[i].compression > max_compression)
                max_compression = car.wheels[i].compression;
        }
        assert(sat_fx16_abs(car.position.x - previous_x) < SAT_FX16(.95));
        previous_x = car.position.x;
        assert(sat_fx16_abs(sat_vec3_dot(&car.up, &car.forward)) < 64);
        sat_mat4_t view;
        check_camera_clearance(&car);
        assert(drive_camera(&car, &view) == SAT_OK);
        if (car.up.y < SAT_FX16(-.99) && sat_fx16_abs(car.position.x) < ARENA_HALF_WIDTH - ARENA_RADIUS - SAT_FX16(2)) {
            assert(car.wheels[0].normal.y == -SAT_FX16_ONE);
            ++on_roof;
        }
        if (sat_fx16_abs(car.up.x) > SAT_FX16(.99))
            ++on_walls;
        if (on_roof && car.up.y > SAT_FX16(.99) && car.position.x * direction >= 0) {
            if (trace) fclose(trace);
            assert(on_roof > 60 && on_walls > 40 && max_compression > SAT_FX16(.04));
            printf("Lap %d: %d ticks, %d on roof, %d on walls\n", direction, step+1, on_roof, on_walls);
            return;
        }
    }
    assert(0);
}

static void ceiling_jump(void)
{
    Drive car;
    drive_spawn(&car, 0, SAT_FX16(90));
    for (int step = 0; step < 700 && (car.up.y > SAT_FX16(-.99) || car.position.x > SAT_FX16(-2)); ++step)
        drive_tick(&car, 1, 0, 0);
    assert(car.up.y < SAT_FX16(-.99) && sat_fx16_abs(car.position.x) < ARENA_HALF_WIDTH - ARENA_RADIUS - SAT_FX16(2));
    drive_tick(&car, 1, 0, 1);
    assert(car.airborne && car.velocity.y < 0);
    for (int step = 0; step < 420 && (car.airborne || car.position.y > SAT_FX16(.2)); ++step)
        drive_tick(&car, 0, 0, 0);
    assert(!car.airborne && car.position.y < SAT_FX16(.2) && car.up.y > SAT_FX16(.9));
    puts("Ceiling jump and landing: OK");
}

static void ceiling_adhesion(void)
{
    Drive car;
    drive_spawn(&car, 0, SAT_FX16(90));
    for (int i=0; i<550; ++i)
        drive_tick(&car, 1, 0, 0);
    assert(car.up.y < SAT_FX16(-.99));
    for (int i=0; i<160; ++i)
        drive_tick(&car, 0, 0, 0);
    assert(!car.airborne && car.up.y < SAT_FX16(-.99));
    puts("Ceiling adhesion during coasting: OK");
}

static void wheel_response(void)
{
    Drive car;
    drive_spawn(&car, -SAT_FX16(10), 0);
    for (int i=0; i<40; ++i)
        drive_tick(&car, 1, 0, 0);
    assert(car.speed > SAT_FX16(.2));
    assert(car.wheels[0].spin != 0);
    Drive braking = car;
    drive_tick(&braking, -1, 0, 0);
    drive_tick(&car, 0, 0, 0);
    assert(braking.speed < car.speed);
    Drive sliding = car;
    for (int i=0; i<32; ++i) {
        drive_step(&car, 1, 1, 0, 0);
        drive_step(&sliding, 1, 1, 0, 1);
    }
    assert(car.wheels[0].steering < 0 && car.wheels[2].steering == 0);
    assert(car.forward.x < 0 && sliding.forward.x < car.forward.x);
    puts("Steering, braking and rear slip: OK");
}

static void kickoff_goal(void)
{
    Ball ball = {0};
    Drive car;
    kickoff(&car, &ball);
    for (int i = 0; i < 600 && !ball.blue; ++i) {
        drive_controls(&car,1,0,0,0,1);
        ball_tick(&ball, &car, NULL);
    }
    assert(ball.blue == 1 && ball.orange == 0);
    puts("Kickoff and goal: OK");
}

static void second_player_goal(void)
{
    Drive car, opponent;
    Ball ball = {0};
    kickoff(&car, &ball);
    drive_spawn(&opponent,SAT_FX16(70),SAT_FX16(180));
    for (int i = 0; i < 600 && !ball.orange; ++i) {
        drive_controls(&opponent,1,0,0,0,1);
        ball_tick(&ball, &car, &opponent);
    }
    assert(ball.orange == 1 && ball.blue == 0);
    puts("Second player goal: OK");
}

static void boost_and_jump(void)
{
    Drive car;
    drive_spawn(&car,0,0);
    drive_controls(&car,1,0,0,0,1);
    assert(car.fuel == MAX_FUEL - 1);
    drive_tick(&car,0,0,1);
    assert(car.airborne);
    drive_tick(&car,0,0,0);
    sat_fx16_t before = car.velocity.y;
    drive_tick(&car,0,0,1);
    assert(car.velocity.y > before && !car.jump_window);
    puts("Boost and double jump: OK");
}

static void modern_controls(void)
{
    const sat_analog_state_t stick = {.x=140,.y=122,.has_triggers=1,.r=127};
    Controls half = drive_input(0,&stick);
    assert(half.steer == 0 && half.pitch == 0);
    assert(half.throttle > SAT_FX16(.49) && half.throttle < SAT_FX16(.5));
    Controls gas = drive_input(SAT_PAD_R,NULL);
    Controls brake = drive_input(SAT_PAD_L,NULL);
    assert(gas.throttle == SAT_FX16_ONE && brake.throttle == -SAT_FX16_ONE);
    assert(!gas.boost && !brake.drift);
    assert(drive_input(SAT_PAD_A|SAT_PAD_C,NULL).drift);
    assert(drive_input(SAT_PAD_C,NULL).boost);
    for (int direction = -1; direction <= 1; direction += 2) {
        Drive car;
        drive_spawn(&car,0,0);
        sat_mat4_t view;
        assert(drive_camera(&car,&view) == SAT_OK);
        Controls turn = drive_input(SAT_PAD_R | (direction > 0 ? SAT_PAD_RIGHT : SAT_PAD_LEFT),NULL);
        for (int i=0; i<40; ++i) drive_apply(&car,&turn);
        /* Compare with the actual camera basis, including its handedness. */
        assert(direction * sat_fx16_mul(view.m[0],car.forward.x) > 0);
        assert(direction * sat_fx16_mul(view.m[0],car.position.x) > 0);
        Drive jumping;
        drive_spawn(&jumping,0,0);
        for (int i=0; i<10; ++i) drive_tick(&jumping,1,0,1);
        assert(jumping.jump_window > 0 && jumping.airborne);
        drive_tick(&jumping,1,0,0);
        drive_tick(&jumping,1,direction,1);
        assert(jumping.jump_window == 0);
        assert(direction * sat_fx16_mul(view.m[0],jumping.velocity.x) > 0);
    }
    Drive air;
    drive_spawn(&air,0,0);
    Controls launch = drive_input(SAT_PAD_R|SAT_PAD_B,NULL);
    drive_apply(&air,&launch);
    for (int i=0; i<6; ++i) drive_apply(&air,&gas);
    Drive yaw = air, pitch = air, roll = air;
    Controls turn = drive_input(SAT_PAD_RIGHT,NULL);
    Controls nose = drive_input(SAT_PAD_UP,NULL);
    Controls bank = drive_input(SAT_PAD_Z,NULL);
    drive_apply(&yaw,&turn);
    drive_apply(&pitch,&nose);
    drive_apply(&roll,&bank);
    assert(yaw.forward.x < 0 && pitch.forward.y > air.forward.y && roll.up.x < 0);
    puts("Digital, analog, steering, airborne axes and jump edges: OK");
}

static void ball_forecast(void)
{
    Drive car;
    Ball live = {0};
    kickoff(&car,&live);
    live.position = (sat_vec3_t){SAT_FX16(85),SAT_FX16(9),0};
    live.velocity = (sat_vec3_t){SAT_FX16(.68),-SAT_FX16(.1),SAT_FX16(.22)};
    Ball forecast = live;
    for (int tick=0; tick<144; ++tick) {
        assert(!ball_predict_step(&forecast));
        ball_tick(&live,&car,NULL);
        assert(forecast.position.x == live.position.x && forecast.position.y == live.position.y &&
               forecast.position.z == live.position.z);
        assert(forecast.velocity.x == live.velocity.x && forecast.velocity.y == live.velocity.y &&
               forecast.velocity.z == live.velocity.z);
    }
    assert(forecast.velocity.x < 0);
    forecast.position = (sat_vec3_t){0,BALL_RADIUS,ARENA_HALF_LENGTH + BALL_RADIUS};
    forecast.velocity = (sat_vec3_t){0,0,SAT_FX16(.5)};
    assert(ball_predict_step(&forecast) == 1);
    assert(!forecast.blue && !forecast.orange);
    puts("Ball prediction matches the arena and stops at a goal: OK");
}

static void bot_match(void)
{
    const int offsets[] = {0,-45,45};
    for (unsigned i = 0; i < sizeof(offsets)/sizeof(*offsets); ++i) {
        Drive car, bot;
        Bot plan = {0};
        Ball ball = {0};
        kickoff(&car,&ball);
        drive_spawn(&bot,SAT_FX16(70),SAT_FX16(180));
        ball.position.x = SAT_FX16(offsets[i]);
        if (offsets[i]) ball.position.z = -SAT_FX16(20);
        int tick = 0;
        while (tick++ < 1500 && !ball.orange && !ball.blue) {
            Controls input = bot_input(&plan,&bot,&ball,&car);
            drive_apply(&bot,&input);
            ball_tick(&ball,&car,&bot);
        }
        assert(ball.orange == 1 && !ball.blue);
        printf("Bot goal, initial X %d, %d ticks\n",offsets[i],tick-1);
    }
}

static void bot_defense(void)
{
    Drive car, bot;
    Bot plan = {0};
    Ball ball = {0};
    kickoff(&car,&ball);
    drive_spawn(&bot,SAT_FX16(70),SAT_FX16(180));
    ball.velocity.z = SAT_FX16(.9);
    for (int tick = 0; tick < 100 && ball.velocity.z > 0; ++tick) {
        Controls input = bot_input(&plan,&bot,&ball,&car);
        drive_apply(&bot,&input);
        ball_tick(&ball,&car,&bot);
    }
    assert(ball.velocity.z < -SAT_FX16(.1));
    assert(!ball.blue && !ball.orange);
    puts("Bot intercepted a moving shot: OK");
}

static void bot_avoids_player(void)
{
    Drive car, bot;
    Bot plan = {0};
    Ball ball = {0};
    kickoff(&car,&ball);
    drive_spawn(&bot,SAT_FX16(70),SAT_FX16(180));
    ball.position.z = -SAT_FX16(135);
    for (int tick = 0; tick < 400; ++tick) {
        const Controls input = bot_input(&plan,&bot,&ball,&car);
        drive_apply(&bot,&input);
        drive_tick(&car,0,0,0);
        ball_tick(&ball,&car,&bot);
        assert(sat_fx16_abs(car.center.z + SAT_FX16(70)) < SAT_FX16(.1));
    }
    assert(bot.center.z < -SAT_FX16(90));

    /* Already touching, with the ball beyond the stationary player. */
    drive_spawn(&bot,-SAT_FX16(67),SAT_FX16(180));
    for (int tick = 0; tick < 60; ++tick) {
        Controls input = bot_input(&plan,&bot,&ball,&car);
        if (!tick) assert(input.throttle < 0 && !input.boost);
        drive_apply(&bot,&input);
        drive_tick(&car,0,0,0);
        ball_tick(&ball,&car,&bot);
    }
    assert(sat_fx16_abs(car.center.z + SAT_FX16(70)) < SAT_FX16(.1));
    assert(sat_vec3_length(&bot.velocity) > 0);
    puts("Bot drove around the player and backed out of contact: OK");
}

static void contested_ball(void)
{
    Drive car, rival;
    Ball ball = {0};
    kickoff(&car,&ball);
    drive_spawn(&car,-SAT_FX16(3.2),0);
    drive_spawn(&rival,SAT_FX16(3.2),SAT_FX16(180));
    car.velocity.z = SAT_FX16(.5);
    rival.velocity.z = -SAT_FX16(.5);
    Ball swapped = ball;
    Drive a = car, b = rival;
    ball_tick(&ball,&car,&rival);
    ball_tick(&swapped,&b,&a);
    assert(ball.velocity.z == swapped.velocity.z && ball.position.z == swapped.position.z);
    assert(sat_fx16_abs(ball.velocity.z) < SAT_FX16(.001));
    assert(ball.velocity.y > 0);
    drive_spawn(&car,-SAT_FX16(1.2),0);
    drive_spawn(&rival,SAT_FX16(1.2),SAT_FX16(180));
    car.velocity.z = SAT_FX16(.5);
    rival.velocity.z = -SAT_FX16(.5);
    ball.position.x = SAT_FX16(30);
    ball_tick(&ball,&car,&rival);
    assert(rival.center.z - car.center.z >= SAT_FX16(3));
    assert(car.velocity.z < 0 && rival.velocity.z > 0);
    puts("Simultaneous shot and car contact: OK");
}

static void run(Match *match, const Controls *blue, const Controls *orange, unsigned ticks)
{
    while (ticks--) match_tick(match,blue,orange);
}

static void match_rules(void)
{
    static Match match;
    const Controls idle = {0}, gas = {.throttle = SAT_FX16_ONE, .boost = 1};

    /* Nobody moves before GO, and the clock waits for it. */
    match_start(&match,LOCAL);
    run(&match,&gas,&gas,COUNTDOWN_TICKS - 1);
    assert(match.phase == COUNTDOWN && match.clock == MATCH_TICKS);
    assert(sat_fx16_abs(match.cars[BLUE].center.z + SAT_FX16(70)) < SAT_FX16(.05));
    assert(match.cars[BLUE].fuel == MAX_FUEL/2);
    run(&match,&idle,&idle,1);
    assert(match.phase == PLAY && (match.events & EVENT_GO));

    /* A goal stops the clock, celebrates and comes back to a kickoff. */
    match.ball.position = (sat_vec3_t){0,BALL_RADIUS,ARENA_HALF_LENGTH};
    match.ball.velocity.z = SAT_FX16(1);
    run(&match,&idle,&idle,5);
    assert(match.phase == GOAL && match.ball.blue == 1 && match.scorer == 1);
    const unsigned clock = match.clock;
    run(&match,&gas,&idle,GOAL_TICKS);
    assert(match.phase == COUNTDOWN && match.clock == clock && match.ball.blue == 1);
    assert(match.ball.position.z == 0 && match.cars[BLUE].center.z == -SAT_FX16(70));

    /* The goal throws the cars near it, not the ones far away, and they come
       down again inside the arena. */
    run(&match,&idle,&idle,COUNTDOWN_TICKS);
    match.cars[BLUE].center.z = ARENA_HALF_LENGTH - SAT_FX16(12);
    match.cars[BLUE].center.x = SAT_FX16(6);
    match.cars[ORANGE].center.z = -SAT_FX16(70);
    match.ball.position = (sat_vec3_t){0,BALL_RADIUS,ARENA_HALF_LENGTH};
    match.ball.velocity = (sat_vec3_t){0,0,SAT_FX16(1)};
    for (int i = 0; i < 8 && match.phase != GOAL; ++i) match_tick(&match,&idle,&idle);
    assert(match.phase == GOAL);
    assert(match.cars[BLUE].velocity.y > SAT_FX16(.15) && match.cars[BLUE].velocity.z < 0);
    assert(match.cars[ORANGE].velocity.y <= 0);
    sat_fx16_t highest = 0;
    for (int i = 0; i < GOAL_TICKS - 1; ++i) {
        match_tick(&match,&idle,&idle);
        const Drive *thrown = &match.cars[BLUE];
        if (thrown->center.y > highest) highest = thrown->center.y;
        assert(sat_fx16_abs(thrown->center.x) <= ARENA_HALF_WIDTH);
        assert(sat_fx16_abs(thrown->center.z) <= ARENA_HALF_LENGTH + SAT_FX16(23));
        assert(thrown->center.y >= 0);
    }
    printf("Goal blast: %.1f high, lands %s\n",highest/65536.0,
           match.cars[BLUE].airborne ? "NOT" : "on a surface");
    assert(highest > SAT_FX16(5) && !match.cars[BLUE].airborne);
    assert(match.cars[BLUE].up.y > SAT_FX16(.5));
    match_start(&match,LOCAL);
    run(&match,&idle,&idle,COUNTDOWN_TICKS);
    match.ball.position = (sat_vec3_t){0,BALL_RADIUS,ARENA_HALF_LENGTH};
    match.ball.velocity.z = SAT_FX16(1);
    run(&match,&idle,&idle,5);
    run(&match,&idle,&idle,GOAL_TICKS);

    /* The leader wins when the time is up. */
    run(&match,&idle,&idle,COUNTDOWN_TICKS + clock);
    assert(match.phase == OVER && match_leader(&match) == 1 && (match.events & EVENT_OVER));

    /* A draw goes to overtime, which the next goal ends. */
    match_start(&match,LOCAL);
    run(&match,&idle,&idle,COUNTDOWN_TICKS + MATCH_TICKS);
    assert(match.phase == COUNTDOWN && match.overtime);
    run(&match,&idle,&idle,COUNTDOWN_TICKS + 600);
    assert(match.phase == PLAY && match.clock == 600);
    match.ball.position = (sat_vec3_t){0,BALL_RADIUS,-ARENA_HALF_LENGTH};
    match.ball.velocity.z = -SAT_FX16(1);
    run(&match,&idle,&idle,5 + GOAL_TICKS);
    assert(match.phase == OVER && match_leader(&match) == -1);

    /* A pad refills once, then needs time. */
    match_start(&match,LOCAL);
    run(&match,&idle,&idle,COUNTDOWN_TICKS);
    match.cars[BLUE].center.x = pad_places[2].x;
    match.cars[BLUE].center.z = pad_places[2].z;
    match.cars[BLUE].fuel = 10;
    run(&match,&idle,&idle,1);
    assert(match.cars[BLUE].fuel == 10 + PAD_FUEL && match.pads[2] == PAD_RESPAWN);
    run(&match,&idle,&idle,PAD_RESPAWN);
    assert(match.cars[BLUE].fuel == 10 + PAD_FUEL && !match.pads[2]);
    run(&match,&idle,&idle,1);
    assert(match.cars[BLUE].fuel == MAX_FUEL);

    /* Practice has neither clock nor opponent, and a full tank. */
    match_start(&match,PRACTICE);
    run(&match,&gas,&idle,MATCH_TICKS + 1000);
    assert(match.clock == MATCH_TICKS && match.phase == PLAY && match.cars[BLUE].fuel == MAX_FUEL);
    puts("Countdown, goal, full time, overtime, pads and practice: OK");

    /* A whole match against the CPU with an idle player. */
    match_start(&match,CPU);
    unsigned ticks = 0, refills = 0, dry = 0;
    while (match.phase != OVER && ++ticks < 20000) {
        const int before = match.cars[ORANGE].fuel;
        match_tick(&match,&idle,&idle);
        refills += match.cars[ORANGE].fuel > before && match.phase == PLAY;
        dry += !match.cars[ORANGE].fuel;
    }
    assert(match.phase == OVER && match_leader(&match) == -1);
    printf("CPU match: %u-%u in %u ticks, %u refills, %u ticks without boost\n",
           match.ball.orange,match.ball.blue,ticks,refills,dry);

    /* Two against two: a partner drives the blue mate, nobody else does. */
    match_start(&match,TEAMS);
    match.partner = 1;
    run(&match,&idle,&idle,COUNTDOWN_TICKS);
    assert(sat_fx16_abs(match.cars[BLUE_MATE].center.x + match.cars[ORANGE_MATE].center.x) < SAT_FX16(.1));
    const sat_fx16_t start = match.cars[BLUE_MATE].center.z;
    run(&match,&idle,&gas,60);
    assert(match.cars[BLUE_MATE].center.z > start + SAT_FX16(5));
    assert(sat_fx16_abs(match.cars[BLUE].center.z + SAT_FX16(70)) < SAT_FX16(.1));

    /* A whole match with an idle player: the mate has to play the ball. */
    match_start(&match,TEAMS);
    unsigned mate_touches = 0, crowded = 0;
    for (ticks = 0; match.phase != OVER && ticks < 30000; ++ticks) {
        match_tick(&match,&idle,&idle);
        if (match.phase != PLAY) continue;
        sat_vec3_t gap;
        sat_vec3_sub(&gap,&match.ball.position,&match.cars[BLUE_MATE].center);
        mate_touches += sat_vec3_length(&gap) < SAT_FX16(3.8);
        sat_vec3_sub(&gap,&match.cars[ORANGE].center,&match.cars[ORANGE_MATE].center);
        crowded += sat_vec3_length(&gap) < SAT_FX16(8);
    }
    assert(match.phase == OVER && mate_touches);
    printf("2x2 match: %u-%u in %u ticks, mate at the ball for %u, orange pair crowded for %u\n",
           match.ball.orange,match.ball.blue,ticks,mate_touches,crowded);
}

int main(void)
{
    match_rules();
    ball_forecast();
    bot_match();
    bot_defense();
    bot_avoids_player();
    contested_ball();
    modern_controls();
    kickoff_goal();
    second_player_goal();
    boost_and_jump();
    lap(1);
    lap(-1);
    ceiling_jump();
    wheel_response();
    ceiling_adhesion();
    return 0;
}
