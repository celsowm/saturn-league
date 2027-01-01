#include <saturn/audio.h>
#include <saturn/math3d.h>

#include "audio.h"
#include "disc.h"
#include "sound_bank.h"

/* Work RAM High has little room left; the bank only passes through here. */
static uint8_t bank[SOUND_BANK_BYTES] __attribute__((section(".wram_l"), aligned(4)));
static sat_sound_t sounds[SOUND_COUNT];
static sat_voice_t loops[SOUND_COUNT];
static int ready;
static struct {
    sat_vec3_t ball, cars[MAX_CARS];
    int airborne;
} last;

static void play(int sound, unsigned level, int pan)
{
    if (!ready || !level) return;
    const sat_sound_play_params_t params = {
        .volume = level > 255 ? 255 : level, .pan = pan, .priority = 1, .pitch = SAT_FX16_ONE
    };
    sat_voice_t voice;
    (void)sat_sound_play(sounds[sound], &params, &voice);
    if (sound_table[sound].loop) loops[sound] = voice;
}

static void loop_level(int sound, unsigned level)
{
    if (ready) (void)sat_voice_set_volume(loops[sound], level > 255 ? 255 : level);
}

static int load_bank(void)
{
    if (sat_audio_init() != SAT_OK || !disc_load("SOUNDS.BIN", bank, sizeof bank)) return 0;
    for (int i = 0; i < SOUND_COUNT; ++i) {
        const sat_sound_desc_t desc = {
            .samples = bank + sound_table[i].offset, .sample_count = sound_table[i].count,
            .sample_rate = sound_table[i].rate, .loop_start = 0,
            .loop_end = sound_table[i].loop ? sound_table[i].count : 0,
            .format = SAT_AUDIO_PCM_S8, .loop = sound_table[i].loop
        };
        if (sat_sound_create(&sounds[i], &desc) != SAT_OK) return 0;
    }
    return 1;
}

void audio_init(void)
{
    ready = load_bank();
    if (!ready) return;
    /* Loops run all the time; their volume says whether they are heard. */
    for (int i = 0; i < SOUND_COUNT; ++i) if (sound_table[i].loop) {
        play(i, 1, 0);
        loop_level(i, 0);
    }
}

/* Square root is not needed: the largest axis is close enough for loudness. */
static sat_fx16_t change(const sat_vec3_t *now, const sat_vec3_t *before)
{
    const sat_fx16_t x = sat_fx16_abs(now->x - before->x), y = sat_fx16_abs(now->y - before->y),
                     z = sat_fx16_abs(now->z - before->z);
    return x > y ? (x > z ? x : z) : (y > z ? y : z);
}

static unsigned fade_by_distance(const Drive *car, const sat_vec3_t *at)
{
    const sat_vec3_t *from = &car->center;
    const int far = (sat_fx16_abs(at->x - from->x) + sat_fx16_abs(at->z - from->z)) >> 16;
    return far > 200 ? 70 : 255 - far*185/200;
}

static void engine(const Drive *car)
{
    /* 0..512 from standing to full speed, crossfading low, mid and high. */
    int rpm = sat_fx16_abs(car->speed) / (SAT_FX16(1.5)/512);
    if (rpm > 512) rpm = 512;
    loop_level(SOUND_ENGINE_LOW, rpm < 256 ? 90*(256 - rpm)/256 : 0);
    loop_level(SOUND_ENGINE_MID, 90*(256 - (rpm < 256 ? 256 - rpm : rpm - 256))/256);
    loop_level(SOUND_ENGINE_HIGH, rpm > 256 ? 90*(rpm - 256)/256 : 0);
}

static void collisions(const Match *match)
{
    const Drive *car = &match->cars[BLUE];
    const Ball *ball = &match->ball;
    /* Gravity and drag change the ball far less than a touch does. */
    const sat_fx16_t kick = change(&ball->velocity, &last.ball);
    if (kick > SAT_FX16(.08)) {
        int by_car = 0;
        for (unsigned i = 0; i < match->car_count; ++i)
            by_car |= change(&ball->position, &match->cars[i].center) < SAT_FX16(12);
        unsigned level = kick / (SAT_FX16(1)/220) + 50;
        if (level > 255) level = 255;
        play(by_car ? SOUND_BALL_HIT : SOUND_BOUNCE,
             level*fade_by_distance(car, &ball->position)/255, 0);
    }
    if (change(&car->velocity, &last.cars[BLUE]) <= SAT_FX16(.2)) return;
    for (unsigned i = 1; i < match->car_count; ++i) {
        const Drive *other = &match->cars[i];
        if (change(&other->velocity, &last.cars[i]) > SAT_FX16(.2) &&
            change(&car->center, &other->center) < SAT_FX16(10)) {
            play(SOUND_BUMP, 200, 0);
            return;
        }
    }
}

void audio_update(const Match *match, int drifting)
{
    if (!ready) return;
    (void)sat_audio_update();
    const Drive *car = &match->cars[BLUE];
    const unsigned events = match->events;
    const int driving = match->phase == PLAY || match->phase == GOAL;
    if (events & EVENT_GOAL) {
        play(SOUND_GOAL, 230, 0);
        play(SOUND_CHEER, 240, 0);
    }
    if (events & EVENT_BEEP) play(SOUND_COUNTDOWN, 190, 0);
    if (events & EVENT_GO) play(SOUND_KICKOFF, 180, 0);
    if (events & EVENT_OVER) play(SOUND_KICKOFF, 220, 0);
    if (events & EVENT_PICKUP) play(SOUND_PICKUP, 170, 0);
    /* A kickoff moves everything at once: nothing there is a collision. */
    if (!(events & (EVENT_RESET | EVENT_GOAL))) {
        collisions(match);
        if (car->airborne && !last.airborne && car->jump_window) play(SOUND_JUMP, 150, 0);
        if (!car->airborne && last.airborne) play(SOUND_LAND, 130, 0);
    }

    engine(car);
    loop_level(SOUND_BOOST, car->boosting ? 160 : 0);
    loop_level(SOUND_SKID, driving && drifting && !car->airborne &&
                           sat_fx16_abs(car->speed) > SAT_FX16(.3) ? 110 : 0);

    last.airborne = car->airborne;
    last.ball = match->ball.velocity;
    for (unsigned i = 0; i < match->car_count; ++i) last.cars[i] = match->cars[i].velocity;
}

void audio_pause(void)
{
    if (!ready) return;
    (void)sat_audio_update();
    for (int i = 0; i < SOUND_COUNT; ++i) if (sound_table[i].loop) loop_level(i, 0);
}

void audio_confirm(void)
{
    play(SOUND_CONFIRM, 190, 0);
}

void audio_camera(void)
{
    play(SOUND_CONFIRM, 130, 0);
}
