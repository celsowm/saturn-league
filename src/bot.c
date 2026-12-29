#include "bot.h"

/* Brasa guards +Z. All distances and velocities use the same Q16.16
   units as the wheels. The bot only produces driver inputs. */
static sat_vec3_t intercept(const Drive *car, const Ball *ball)
{
    sat_vec3_t delta;
    sat_vec3_sub(&delta, &ball->position, &car->center);
    delta.y = 0;
    const sat_fx16_t distance = sat_vec3_length(&delta);
    int lead = SAT_MIN(42, distance / SAT_FX16(.85));
    sat_vec3_t point = ball->position;
    point.x += ball->velocity.x * lead;
    point.z += ball->velocity.z * lead;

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

static sat_vec3_t approach(const Drive *car, const Ball *ball)
{
    sat_vec3_t point = intercept(car,ball);
    sat_fx16_t side = car->center.x - point.x;
    sat_fx16_t behind = car->center.z - point.z;
    /* Approach on the goal side of the ball. The near post is a better
       target than the centre for a shot from the wing. */
    const sat_fx16_t goal_x = SAT_CLAMP(point.x,-SAT_FX16(13),SAT_FX16(13));
    const sat_fx16_t slope = sat_fx16_div(point.x - goal_x,ARENA_HALF_LENGTH + point.z);
    const sat_fx16_t offset = SAT_CLAMP(slope * 9,-SAT_FX16(9),SAT_FX16(9));
    if (behind < -SAT_FX16(1) && point.z < SAT_FX16(155)) {
        int sign = side < 0 ? -1 : 1;
        if (sat_fx16_abs(point.x) > SAT_FX16(85)) sign = point.x > 0 ? -1 : 1;
        point.x += sign * SAT_FX16(12);
        point.z += SAT_FX16(12);
    } else if (ball->velocity.z < SAT_FX16(.25)) {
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

Controls bot_input(const Drive *car, const Ball *ball, const Drive *player)
{
    Controls input = {0};
    if (car->airborne) return input;
    if (car->up.y < SAT_FX16(.55)) {
        input.jump = 1;
        return input;
    }

    sat_vec3_t point = approach(car,ball);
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
    sat_fx16_t desired = SAT_FX16(.72);
    if (ahead < SAT_FX16(.65)) desired = SAT_FX16(.16);
    else if (ahead < SAT_FX16(.94)) desired = SAT_FX16(.32);
    else if (distance < SAT_FX16(22) && ball->velocity.z > -SAT_FX16(.1)
             && sat_fx16_abs(ball->position.x - car->center.x) > SAT_FX16(2))
        desired = SAT_FX16(.40);
    if (ahead < -SAT_FX16(.55)) {
        input.steer = sideways < 0 ? -SAT_FX16_ONE : SAT_FX16_ONE;
        if (car->speed > SAT_FX16(.18)) desired = SAT_FX16(.08);
    }
    if (car->speed > desired + SAT_FX16(.04)) input.throttle = -SAT_FX16_ONE;
    else if (car->speed > desired) input.throttle = 0;
    input.drift = ahead < SAT_FX16(.65) && sat_fx16_abs(car->speed) > SAT_FX16(.18);
    input.boost = ahead > SAT_FX16(.96) && distance > SAT_FX16(16)
               && car->speed < SAT_FX16(.62) && ball->position.z > SAT_FX16(12)
               && ball->velocity.z <= SAT_FX16(.1);
    if (ahead > SAT_FX16(.93) && distance < SAT_FX16(11) && distance > SAT_FX16(4)
        && ball->position.y > SAT_FX16(3.3) && ball->position.y < SAT_FX16(6.5)
        && ball->velocity.y < SAT_FX16(.08))
        input.jump = 1;
    return input;
}
