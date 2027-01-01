#include "bot.h"

/* Brasa guards +Z. All distances and velocities use the same Q16.16
   units as the wheels. The bot only produces driver inputs. */
/* The CPU should commit to a read for a short time, leaving the player a
   chance to change the play before it reacts to the new ball trajectory. */
enum { PLAN_INTERVAL = 12, PREDICTION_LIMIT = 96 };

/* Estimate a run with a turn before the straight. The extra distance
   grows with speed because the front wheels have less steering lock. */
static sat_fx16_t route_length(const Drive *car, const sat_vec3_t *point)
{
    sat_vec3_t delta;
    sat_vec3_sub(&delta,point,&car->center);
    delta.y = 0;
    sat_fx16_t distance = sat_vec3_length(&delta);
    if (distance < SAT_FX16(1)) return distance;
    const sat_fx16_t heading = sat_fx16_div(sat_vec3_dot(&car->forward,&delta),distance);
    const sat_fx16_t radius = SAT_FX16(4) + sat_fx16_abs(car->speed)*12;
    return distance + sat_fx16_mul(radius,SAT_FX16_ONE - heading);
}

static sat_vec3_t intercept(const Drive *car, const Ball *ball)
{
    Ball next = {.position = ball->position, .velocity = ball->velocity};
    sat_vec3_t point = ball->position;
    /* Only look for a reachable low point. Stop before the next kickoff.
       A stationary ball already has an exact target. */
    if (sat_vec3_length(&ball->velocity) > SAT_FX16(.01) || point.y > BALL_RADIUS + SAT_FX16(.05)) {
        const sat_fx16_t speed = SAT_CLAMP(car->speed + SAT_FX16(.12),SAT_FX16(.30),SAT_FX16(.58));
        int reachable = 0;
        const int limit = ball->position.y < SAT_FX16(5) && ball->velocity.y < SAT_FX16(.1)
                        ? 42 : PREDICTION_LIMIT;
        for (int t = 1; t <= limit; ++t) {
            if (ball_predict_step(&next)) break;
            if (t % PLAN_INTERVAL) continue;
            point = next.position;
            if (point.y <= SAT_FX16(5) && route_length(car,&point) <= t*speed) {
                reachable = 1;
                break;
            }
        }
        if (!reachable && ball->velocity.z > SAT_FX16(.25) && point.z > car->center.z
            && ball->position.y > SAT_FX16(6)) {
            point.z = SAT_MIN(SAT_FX16(175),point.z + SAT_FX16(12));
        }
    }
    /* Meet an incoming shot on the goal side instead of chasing it into
       the net. A shot outside the posts can be challenged normally. */
    if (ball->velocity.z > SAT_FX16(.25) && ball->position.z > SAT_FX16(45)) {
        int ticks = (ARENA_HALF_LENGTH - ball->position.z) / ball->velocity.z;
        sat_fx16_t crossing = ball->position.x + ticks * ball->velocity.x;
        if (sat_fx16_abs(crossing) < GOAL_HALF_WIDTH && point.z > SAT_FX16(148)) {
            point.x = crossing;
            point.z = SAT_FX16(148);
        }
    }
    point.x = SAT_CLAMP(point.x,-ARENA_HALF_WIDTH + SAT_FX16(5),ARENA_HALF_WIDTH - SAT_FX16(5));
    point.z = SAT_CLAMP(point.z,-ARENA_HALF_LENGTH + SAT_FX16(4),ARENA_HALF_LENGTH - SAT_FX16(4));
    return point;
}

static sat_vec3_t approach(const Drive *car, const Ball *ball, sat_vec3_t point)
{
    sat_fx16_t side = car->center.x - point.x;
    sat_fx16_t behind = car->center.z - point.z;
    /* Approach on the goal side of the ball. The near post is a better
       target than the centre for a shot from the wing. */
    const sat_fx16_t goal_x = SAT_CLAMP(point.x,-SAT_FX16(13),SAT_FX16(13));
    const sat_fx16_t slope = sat_fx16_div(point.x - goal_x,ARENA_HALF_LENGTH + point.z);
    const sat_fx16_t offset = SAT_CLAMP(slope * 9,-SAT_FX16(9),SAT_FX16(9));
    if (ball->velocity.z > SAT_FX16(.25)) {
        /* A shot on our end takes priority over lining up an attack. */
        if (behind < 0 && sat_fx16_abs(point.x) < GOAL_HALF_WIDTH && ball->position.y > SAT_FX16(6))
            point.z = SAT_MAX(point.z,SAT_FX16(160));
    } else if (behind < -SAT_FX16(1) && point.z < SAT_FX16(155)) {
        int sign = side < 0 ? -1 : 1;
        if (sat_fx16_abs(point.x) > SAT_FX16(85)) sign = point.x > 0 ? -1 : 1;
        point.x += sign * SAT_FX16(12);
        point.z += SAT_FX16(12);
    } else {
        if (behind > SAT_FX16(11) || sat_fx16_abs(side - offset) > SAT_FX16(9)) {
            point.x += offset;
            point.z += SAT_FX16(9);
        } else {
            point.x += SAT_CLAMP(slope,-SAT_FX16(.8),SAT_FX16(.8));
        }
    }
    point.x = SAT_CLAMP(point.x,-SAT_FX16(104),SAT_FX16(104));
    point.z = SAT_CLAMP(point.z,-SAT_FX16(184),SAT_FX16(184));
    point.y = 0;
    return point;
}

/* A pass behind the ball and beside the teammate, closing in on the goal as
   the ball comes near it. */
static sat_vec3_t cover(const Drive *car, const Ball *ball)
{
    /* Fall back early: a shot is faster than the car. */
    const sat_fx16_t coming = SAT_MAX(ball->velocity.z,0)*150;
    const sat_fx16_t z = SAT_MIN(ball->position.z + coming + SAT_FX16(48),SAT_FX16(165));
    const sat_fx16_t wing = SAT_CLAMP((SAT_FX16(165) - z)/5,0,SAT_FX16(22));
    return (sat_vec3_t){ball->position.x/2 + (car->center.x < ball->position.x/2 ? -wing : wing),0,z};
}

/* Steer around a player on the approach line. If the cars are already
   nose to nose, back up and turn the nose towards the free side. */
static int avoid_player(const Drive *car, const Drive *player, sat_vec3_t *aim,
                        sat_fx16_t *distance, Controls *input)
{
    sat_vec3_t obstacle;
    sat_vec3_sub(&obstacle,&player->center,&car->center);
    if (sat_fx16_abs(obstacle.y) >= SAT_FX16(2)) return 0;
    obstacle.y = 0;
    const sat_fx16_t along = sat_vec3_dot(aim,&obstacle);
    const sat_fx16_t across = sat_fx16_mul(aim->x,obstacle.z) - sat_fx16_mul(aim->z,obstacle.x);
    const sat_fx16_t front = sat_vec3_dot(&car->forward,&obstacle);
    const sat_fx16_t lateral = sat_fx16_mul(car->forward.x,obstacle.z)
                             - sat_fx16_mul(car->forward.z,obstacle.x);
    const int side = across > 0 ? -1 : 1;
    if (front > 0 && front < SAT_FX16(7) && sat_fx16_abs(lateral) < SAT_FX16(2)) {
        input->throttle = -SAT_FX16_ONE;
        input->steer = -side * SAT_FX16_ONE;
        return 1;
    }
    if (along > 0 && along < SAT_FX16(44) && along < *distance + SAT_FX16(2)
        && sat_fx16_abs(across) < SAT_FX16(6)) {
        const sat_fx16_t clearance = side * SAT_FX16(11);
        const sat_fx16_t offset_x = -sat_fx16_mul(aim->z,clearance);
        const sat_fx16_t offset_z = sat_fx16_mul(aim->x,clearance);
        aim->x = obstacle.x + offset_x;
        aim->z = obstacle.z + offset_z;
        *distance = sat_vec3_length(aim);
        sat_vec3_normalize(aim,aim);
    }
    return 0;
}

Controls bot_input(Bot *bot, const Drive *car, const Ball *ball, const Drive *player)
{
    Controls input = {0};
    if (car->airborne) return input;
    if (car->up.y < SAT_FX16(.55)) {
        input.jump = 1;
        return input;
    }

    if (!bot->remaining) {
        if (!bot->support) bot->target = intercept(car,ball);
        bot->remaining = PLAN_INTERVAL;
    }
    --bot->remaining;
    sat_vec3_t point = bot->support ? cover(car,ball) : approach(car,ball,bot->target);
    sat_vec3_t to_ball;
    sat_vec3_sub(&to_ball,&ball->position,&car->center);
    const sat_fx16_t ball_distance = sat_vec3_length(&to_ball);
    if (!bot->support && ball_distance < SAT_FX16(24) && sat_vec3_dot(&to_ball,&car->forward) > 0
        && ball->velocity.z > SAT_FX16(.25) && ball->position.y < SAT_FX16(6)) {
        point = ball->position;
        point.x += 6*ball->velocity.x;
        point.z += 6*ball->velocity.z;
    }
    sat_vec3_t aim;
    sat_vec3_sub(&aim,&point,&car->center);
    aim.y = 0;
    sat_fx16_t distance = sat_vec3_length(&aim);
    sat_vec3_normalize(&aim,&aim);

    if (avoid_player(car,player,&aim,&distance,&input)) return input;
    const sat_fx16_t ahead = sat_vec3_dot(&car->forward,&aim);
    /* forward × up is screen right, including when facing the opposite end. */
    const sat_fx16_t sideways = sat_fx16_mul(car->forward.x,aim.z)
                              - sat_fx16_mul(car->forward.z,aim.x);
    input.steer = SAT_CLAMP(sideways*3,-SAT_FX16_ONE,SAT_FX16_ONE);
    input.throttle = SAT_FX16_ONE;
    /* Slow down for a tight turn. A fast car has little steering lock;
       a full brake/reverse oscillation at zero speed cannot turn it. */
    sat_fx16_t desired = SAT_FX16(.56);
    if (ahead < SAT_FX16(.65)) desired = SAT_FX16(.16);
    else if (ahead < SAT_FX16(.94)) desired = SAT_FX16(.32);
    else if (distance < SAT_FX16(22) && ball->velocity.z > -SAT_FX16(.1)
             && sat_fx16_abs(ball->position.x - car->center.x) > SAT_FX16(2))
        desired = SAT_FX16(.40);
    if (ball->velocity.z > SAT_FX16(.25) && ball->position.y < SAT_FX16(6)
        && car->forward.z < -SAT_FX16(.8) && ball_distance < SAT_FX16(34))
        desired = SAT_FX16(.16);
    if (bot->support) {
        /* Ease off on arrival and wait there. */
        const sat_fx16_t pace = (distance - SAT_FX16(8))/64;
        desired = SAT_CLAMP(pace,0,desired);
        if (!desired && sat_fx16_abs(car->speed) < SAT_FX16(.05)) return (Controls){0};
    }
    if (!bot->support && ahead < -SAT_FX16(.8) && ball->velocity.z > SAT_FX16(.25)
        && ball->position.y < SAT_FX16(6) && sat_fx16_abs(sideways) < SAT_FX16(.20)) {
        input.steer = -input.steer;
        input.throttle = -SAT_FX16_ONE;
        return input;
    }
    if (ahead < -SAT_FX16(.55)) {
        input.steer = sideways < 0 ? -SAT_FX16_ONE : SAT_FX16_ONE;
        if (car->speed > SAT_FX16(.18)) desired = SAT_FX16(.08);
    }
    if (car->speed > desired + SAT_FX16(.04)) input.throttle = -SAT_FX16_ONE;
    else if (car->speed > desired) input.throttle = 0;
    input.drift = ahead < SAT_FX16(.65) && sat_fx16_abs(car->speed) > SAT_FX16(.18);
    input.boost = desired > SAT_FX16(.48) && ahead > SAT_FX16(.96) && distance > SAT_FX16(16)
               && car->speed < SAT_FX16(.48) && distance > SAT_FX16(28)
               && ball->position.z > SAT_FX16(12)
               && (ball->velocity.z <= SAT_FX16(.1) || car->forward.z > SAT_FX16(.8));
    if (!bot->support && ahead > SAT_FX16(.93) && distance < SAT_FX16(11) && distance > SAT_FX16(4)
        && ball->position.y > SAT_FX16(3.3) && ball->position.y < SAT_FX16(6.5)
        && ball->velocity.y < SAT_FX16(.08))
        input.jump = 1;
    return input;
}
