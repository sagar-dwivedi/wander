#include "system/sound.h"
#include "raymath.h"
#include "world/land.h"
#include "world/noise.h"
#include "world/props.h"
#include <math.h>
#include <stdatomic.h>

#define LISTEN_EVERY 0.25f // seconds between looking around for water and trees

// --- Passed from the game to the audio thread -------------------------------

enum { WIND, WATER, BIRDS, LEAVES, INSECTS, RAIN, LEVELS };

static _Atomic float wanted[LEVELS], stepLoudness, stepSide, waterSideWanted, breathEffort;
static atomic_bool underWater;
static atomic_int stepGround;
static atomic_uint stepCount;
static _Atomic float snortLoudness, snortSide, hoofLoudness, hoofSide;
static atomic_uint snortCount;

#define SINGERS 3
// Where each bird sits as the player hears it now. far: 0 close to 1 faint, or below 0 for no bird.
static struct { _Atomic float far, side; atomic_uint bird; } perches[SINGERS];
static atomic_bool singing[SINGERS]; // and back: which are in the middle of a song

void SoundSetAmbience(Ambience a) {
    const float level[LEVELS] = {a.wind, a.water, a.birds, a.leaves, a.insects, a.rain};
    for (int i = 0; i < LEVELS; i++) atomic_store(&wanted[i], level[i]);
    atomic_store(&waterSideWanted, a.waterSide);
}

void SoundStep(Ground ground, float loudness, float side) {
    atomic_store(&stepGround, ground);
    atomic_store(&stepLoudness, loudness);
    atomic_store(&stepSide, side);
    atomic_fetch_add(&stepCount, 1);
}

void SoundBreath(float effort) { atomic_store(&breathEffort, effort); }

void SoundUnder(bool under) { atomic_store(&underWater, under); }

void SoundSnort(float loudness, float side) {
    atomic_store(&snortLoudness, loudness);
    atomic_store(&snortSide, side);
    atomic_fetch_add(&snortCount, 1);
}

void SoundPerch(int singer, unsigned int bird, float far, float side) {
    atomic_store(&perches[singer].bird, bird);
    atomic_store(&perches[singer].far, far);
    atomic_store(&perches[singer].side, side);
}

void SoundHooves(float loudness, float side) {
    atomic_store(&hoofLoudness, loudness);
    atomic_store(&hoofSide, side);
}

// --- Building blocks (audio thread only) ------------------------------------

static unsigned int randomState = 0x9e3779b9u;

static float Random01(void) { // xorshift
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return (randomState >> 8) / 16777216.0f;
}

static float Hiss(void) { return Random01() * 2 - 1; }
static float Between(float low, float high) { return low + (high - low) * Random01(); }
static float Pitch(float low, float high) { return low * powf(high / low, Random01()); } // even by ear

// A filter that rings around one pitch. damping near 0 whistles, near 2 is broad.
typedef struct { float low, band; } Filter;

static float BandPass(Filter *f, float input, float hertz, float damping) {
    float step = 2 * sinf(PI * fminf(hertz, 7000) / SOUND_RATE);
    f->low += step * f->band;
    f->band += step * (input - f->low - damping * f->band);
    return f->band;
}

// Keeps what changes more slowly than "hertz"
static float LowPass(float *state, float input, float hertz) {
    float share = 1 - expf(-2 * PI * hertz / SOUND_RATE);
    return *state += (input - *state) * share;
}

// A level that wanders smoothly between random values
typedef struct { float now, to, wait; } Drift;

static float Wander(Drift *d, float shortest, float longest, float speed) {
    if ((d->wait -= 1.0f / SOUND_RATE) < 0) d->wait = Between(shortest, longest), d->to = Random01();
    return d->now += (d->to - d->now) * speed / SOUND_RATE;
}

// --- Bubbles: what running water and splashes are made of --------------------

#define BUBBLES 48

typedef struct { float phase, hertz, rise, level, fade, left, right; } Bubble;
static Bubble bubbles[BUBBLES];
static int nextBubble;

static void NewBubble(float low, float high, float level) {
    float hertz = Pitch(low, high), pan = Random01();
    float damping = 0.043f * hertz + 0.0014f * hertz * sqrtf(hertz); // small bubbles die faster
    bubbles[nextBubble] = (Bubble){
        .hertz = hertz,
        .rise = 1 + damping * 0.1f / SOUND_RATE, // pitch climbs as it surfaces
        .level = level * Between(0.2f, 1),
        .fade = expf(-damping / SOUND_RATE),
        .left = 1 - pan,
        .right = pan,
    };
    nextBubble = (nextBubble + 1) % BUBBLES;
}

static void Bubbles(float *left, float *right) {
    for (int i = 0; i < BUBBLES; i++) {
        Bubble *b = &bubbles[i];
        if (b->level < 0.0002f) continue;
        b->phase = fmodf(b->phase + 2 * PI * b->hertz / SOUND_RATE, 2 * PI);
        float v = sinf(b->phase) * b->level;
        *left += v * b->left, *right += v * b->right;
        b->hertz *= b->rise;
        b->level *= b->fade;
    }
}

// --- Birds ------------------------------------------------------------------

typedef enum { WHISTLER, TRILLER, WARBLER, DOVE, BIRD_KINDS } BirdKind;

typedef struct {
    BirdKind kind;
    int notes;                  // still to sing, including this one
    float time, length, gap;    // seconds
    float from, to, warble, warbleRate, phase, home;
    unsigned int bird; // a new one brings its own kind and pitch
    float far, side, heard; // distance softens and dulls
} Singer;

static Singer singers[SINGERS];

static void NewNote(Singer *s) {
    s->time = 0;
    switch (s->kind) {
        case WHISTLER: // a few clear, level whistles
            s->from = s->home * (Random01() < 0.5f ? 1 : 0.84f), s->to = s->from * Between(0.96f, 1.02f);
            s->length = Between(0.22f, 0.45f), s->gap = Between(0.08f, 0.2f), s->warble = 0;
            break;
        case TRILLER: // the same quick downward chip over and over
            s->from = s->home * 1.25f, s->to = s->home * 0.8f;
            s->length = 0.028f, s->gap = 0.034f, s->warble = 0;
            break;
        case WARBLER: // a tumbling phrase
            s->from = s->home * Between(0.7f, 1.4f), s->to = s->from * Between(0.65f, 1.5f);
            s->length = Between(0.04f, 0.13f), s->gap = Between(0.01f, 0.06f);
            s->warble = Random01() < 0.5f ? s->from * 0.12f : 0, s->warbleRate = Between(25, 60);
            break;
        default: // a low soft coo
            s->from = s->home, s->to = s->home * 0.9f;
            s->length = Between(0.25f, 0.5f), s->gap = 0.18f, s->warble = 18, s->warbleRate = 14;
            break;
    }
}

static void NewSong(Singer *s) {
    static const float low[BIRD_KINDS] = {2400, 3600, 2200, 520}, high[BIRD_KINDS] = {3800, 5200, 4200, 680};
    static const int fewest[BIRD_KINDS] = {2, 9, 6, 3}, most[BIRD_KINDS] = {4, 18, 14, 5};
    unsigned int bird = atomic_load(&perches[s - singers].bird);
    if (s->home == 0 || bird != s->bird) {
        s->bird = bird;
        s->kind = (BirdKind)(Random01() * BIRD_KINDS);
        s->home = Pitch(low[s->kind], high[s->kind]);
    }
    s->notes = fewest[s->kind] + (int)(Random01() * (most[s->kind] - fewest[s->kind]));
    s->far = atomic_load(&perches[s - singers].far), s->side = atomic_load(&perches[s - singers].side);
    NewNote(s);
}

static float Sing(Singer *s) {
    float v = 0;
    if (s->time < s->length) {
        float t = s->time / s->length;
        float hertz = Lerp(s->from, s->to, t * t * (3 - 2 * t)) + s->warble * sinf(2 * PI * s->warbleRate * s->time);
        s->phase = fmodf(s->phase + 2 * PI * hertz / SOUND_RATE, 2 * PI);
        float shape = fminf(1, fminf(t, 1 - t) * 5); // soft start and end
        v = (sinf(s->phase) + 0.12f * sinf(2 * s->phase) + 0.04f * sinf(3 * s->phase)) * shape * shape * (3 - 2 * shape);
    }
    if ((s->time += 1.0f / SOUND_RATE) >= s->length + s->gap && --s->notes > 0) NewNote(s);
    return LowPass(&s->heard, v, 9000 - 6800 * s->far) * 0.055f * (1 - 0.85f * s->far) * (s->kind == DOVE ? 0.55f : 1);
}

// --- Footsteps --------------------------------------------------------------

typedef struct {
    float thud, thudHertz;              // the weight of the foot
    float scuff, scuffHertz, scuffBand; // soft brushing noise
    float grains, grainLow, grainHigh;  // crackles per second, and their pitches
    float grainLevel, length;           // seconds
    float echo;
} StepSound;

static const StepSound stepSounds[GROUND_KINDS] = {
    //                thud  Hz   scuff  Hz  band  grains  low   high  level length echo
    [GROUND_GRASS] = {0.20f, 90, 0.16f, 1500, 1.4f, 220, 1800, 5500, 0.10f, 0.20f, 0.10f},
    [GROUND_LEAVES] = {0.14f, 80, 0.10f, 2500, 1.5f, 420, 1500, 6500, 0.17f, 0.24f, 0.15f},
    [GROUND_SAND] = {0.22f, 75, 0.30f, 900, 1.6f, 900, 900, 2800, 0.04f, 0.22f, 0.05f},
    [GROUND_ROCK] = {0.26f, 130, 0.22f, 2400, 0.7f, 60, 2000, 6000, 0.12f, 0.09f, 0.55f},
    [GROUND_SNOW] = {0.18f, 70, 0.20f, 1100, 0.9f, 1100, 700, 3500, 0.11f, 0.28f, 0.05f},
    [GROUND_WATER] = {0.18f, 85, 0.34f, 1800, 1.7f, 90, 1200, 4000, 0.05f, 0.36f, 0.25f},
    [GROUND_WOOD] = {0.42f, 170, 0.09f, 700, 0.8f, 40, 900, 2600, 0.08f, 0.14f, 0.20f}, // a hollow knock
};

typedef struct {
    float time, level, thudPhase, nextGrain;
    Filter scuff;
    bool splashed;
} Foot;

#define GRAINS 16

typedef struct { Filter filter; float hertz, level, fade; } Grain;

static struct {
    unsigned int heard;
    Ground ground;
    Foot feet[2]; // heel, then toe a moment later
    Grain grains[GRAINS];
    int nextGrain;
    float side;
} steps;

static void NewStep(void) {
    steps.ground = atomic_load(&stepGround);
    steps.side = atomic_load(&stepSide);
    float level = atomic_load(&stepLoudness) * Between(0.8f, 1.2f); // no two alike
    steps.feet[0] = (Foot){.level = level};
    steps.feet[1] = (Foot){.level = level * 0.65f, .time = -Between(0.06f, 0.11f)};
}

static float Footstep(void) {
    const StepSound *s = &stepSounds[steps.ground];
    float v = 0;
    for (int i = 0; i < 2; i++) {
        Foot *f = &steps.feet[i];
        float t = f->time;
        if (f->level <= 0 || t >= s->length) continue;
        f->time += 1.0f / SOUND_RATE;
        if (t < 0) continue; // the toe hasn't landed yet

        float fade = 1 - t / s->length;
        f->thudPhase += 2 * PI * s->thudHertz * (1 - 2 * t) / SOUND_RATE;
        v += sinf(f->thudPhase) * s->thud * f->level * expf(-t * 45) * fminf(t * 500, 1);
        v += BandPass(&f->scuff, Hiss(), s->scuffHertz, s->scuffBand) * s->scuff * f->level * fminf(t * 120, 1) * fade * fade * fade;

        if ((f->nextGrain -= 1.0f / SOUND_RATE) < 0 && t < s->length * 0.8f) {
            f->nextGrain = -logf(1 - Random01()) / s->grains; // irregular, like real crunching
            steps.grains[steps.nextGrain] = (Grain){
                .hertz = Pitch(s->grainLow, s->grainHigh),
                .level = s->grainLevel * f->level * Random01() * Random01() * 4 * fade,
                .fade = expf(-1 / (Between(0.0015f, 0.006f) * SOUND_RATE)),
            };
            steps.nextGrain = (steps.nextGrain + 1) % GRAINS;
        }
        if (steps.ground == GROUND_WATER && !f->splashed) {
            f->splashed = true;
            for (int b = 0; b < 14; b++) NewBubble(350, 2600, 0.07f * f->level);
            for (int b = 0; b < 12 * (f->level - 0.9f); b++) NewBubble(110, 420, 0.12f * f->level); // a plunge drags air under
        }
    }
    for (int i = 0; i < GRAINS; i++) {
        Grain *g = &steps.grains[i];
        if (g->level < 0.0005f) continue;
        v += BandPass(&g->filter, Hiss(), g->hertz, 0.5f) * g->level;
        g->level *= g->fade;
    }
    return v;
}

// --- Breath -----------------------------------------------------------------

#define BREATH_FROM 0.15f // no sound below this much effort

static struct { float effort, phase; Filter mouth, throat; } breath;

static float Breath(float to) {
    breath.effort += (to - breath.effort) * 2.0f / SOUND_RATE;
    float loud = SmoothStep(BREATH_FROM, 1, breath.effort);
    if (loud <= 0) return 0;
    breath.phase += (0.25f + 0.5f * breath.effort) / SOUND_RATE; // breaths a second
    if (breath.phase >= 1) breath.phase -= 1;
    // In for the first part, then out: longer, lower and louder, with a short rest after each
    float in = breath.phase / 0.36f, out = (breath.phase - 0.42f) / 0.48f, shape = 0;
    bool inward = in < 1;
    if (inward) shape = sinf(PI * in) * 0.6f;
    else if (out > 0 && out < 1) shape = sinf(PI * sqrtf(out)); // rushes out, then trails off
    float air = Hiss();
    float v = BandPass(&breath.mouth, air, inward ? 1900 : 1150, 0.8f) + BandPass(&breath.throat, air, inward ? 900 : 480, 0.9f) * 0.8f;
    return v * shape * shape * loud * 0.09f;
}

// --- Deer -------------------------------------------------------------------

#define HOOFS 8 // hits that can ring at once
#define SNORT_AT 0.35f // seconds after the stamp

static struct {
    unsigned int heard;
    float time, loud, side, thudPhase, muffled;
    Filter nose, throat;
} snort = {.time = 10};

static struct {
    float level, side, stride[2], rumble, muffled;
    struct { float time, strength, phase; } hit[HOOFS];
    int next;
} hooves;

static float Snort(void) {
    float t = snort.time;
    if (t > SNORT_AT + 0.6f) return 0;
    snort.time += 1.0f / SOUND_RATE;
    float v = 0;
    if (t < 0.15f) { // the stamp of a fore foot
        snort.thudPhase += 2 * PI * 75 * (1 - 2 * t) / SOUND_RATE;
        v += sinf(snort.thudPhase) * 0.45f * expf(-t * 35) * fminf(t * 500, 1);
    }
    float s = t - SNORT_AT;
    if (s > 0) { // air blown hard through the nose, dropping in pitch
        float shape = fminf(s * 60, 1) * expf(-s * 9);
        v += (BandPass(&snort.nose, Hiss(), fmaxf(2800 - 4000 * s, 1200), 0.7f) * 0.22f + BandPass(&snort.throat, Hiss(), 800, 0.9f) * 0.14f) * shape;
    }
    return LowPass(&snort.muffled, v * snort.loud, 1500 + 8000 * snort.loud);
}

// Two animals' worth of bounding: hind feet together, then fore feet
static float Hoofbeats(float to) {
    static const float beats[4] = {0, 0.1f, 0.5f, 0.6f}; // as the legs move
    hooves.level += (to - hooves.level) * 6.0f / SOUND_RATE;
    if (hooves.level < 0.002f) return 0;
    for (int k = 0; k < 2; k++) {
        float before = hooves.stride[k], now = before + (k ? 2.7f : 2.4f) / SOUND_RATE;
        for (int b = 0; b < 4; b++) {
            if (before > beats[b] || now <= beats[b]) continue;
            float strength = Between(0.6f, 1) * (k ? SmoothStep(0.25f, 0.8f, hooves.level) : 1);
            hooves.hit[hooves.next].time = 0, hooves.hit[hooves.next].strength = strength, hooves.hit[hooves.next].phase = 0;
            hooves.next = (hooves.next + 1) % HOOFS;
        }
        hooves.stride[k] = now >= 1 ? now - 1 : now;
    }
    float v = 0, scuff = LowPass(&hooves.rumble, Hiss(), 700);
    for (int i = 0; i < HOOFS; i++) {
        float t = hooves.hit[i].time;
        if (hooves.hit[i].strength <= 0 || t > 0.12f) continue;
        hooves.hit[i].time += 1.0f / SOUND_RATE;
        hooves.hit[i].phase += 2 * PI * (95 - 300 * t) / SOUND_RATE;
        v += (sinf(hooves.hit[i].phase) * expf(-t * 38) + scuff * 2.5f * expf(-t * 60)) * fminf(t * 600, 1) * hooves.hit[i].strength;
    }
    return LowPass(&hooves.muffled, v * 0.4f * hooves.level, 700 + 3000 * hooves.level);
}

// --- Echo -------------------------------------------------------------------

// Delay lines that feed back into themselves (a Schroeder reverb)
typedef struct { float buffer[2048]; int at; float damped; } Delay;

static float Echo(Delay *d, int length, float input) {
    float out = d->buffer[d->at];
    d->damped += (out - d->damped) * 0.4f; // high pitches die first
    float back = input + d->damped * 0.78f;
    d->buffer[d->at] = fabsf(back) < 1e-7f ? 0 : back; // tiny values are slow to compute
    if (++d->at >= length) d->at = 0;
    return out;
}

// --- Mixing -----------------------------------------------------------------

static struct {
    Filter shower[2], patter[2];
    float nextDrop;
    float level[LEVELS]; // follow the wanted levels gently
    Drift gust, flutter, lap, stream;
    float waterSide;
    float windA[2], windB[2], rumble;
    Filter whistle[2], rustle[2], lapping, rush;
    float under, muffled[2][2], deep; // 1 with the head under water
    float nextBubble, nextSong, chirpTime[2];
    Delay echo[4];
} mix;

void SoundRender(float *stereo, unsigned int frames) {
    const float dt = 1.0f / SOUND_RATE;
    float to[LEVELS];
    for (int i = 0; i < LEVELS; i++) to[i] = atomic_load(&wanted[i]);
    float sideTo = atomic_load(&waterSideWanted);
    unsigned int heard = atomic_load(&stepCount);
    if (heard != steps.heard) steps.heard = heard, NewStep();
    float effortTo = atomic_load(&breathEffort), underTo = atomic_load(&underWater);
    unsigned int snorts = atomic_load(&snortCount);
    if (snorts != snort.heard) {
        snort.heard = snorts, snort.time = 0, snort.thudPhase = 0;
        snort.loud = atomic_load(&snortLoudness), snort.side = atomic_load(&snortSide);
    }
    float hoofTo = atomic_load(&hoofLoudness), hoofSideTo = atomic_load(&hoofSide);

    float farTo[SINGERS], perchSideTo[SINGERS];
    for (int b = 0; b < SINGERS; b++) farTo[b] = atomic_load(&perches[b].far), perchSideTo[b] = atomic_load(&perches[b].side);

    for (unsigned int i = 0; i < frames; i++) {
        for (int k = 0; k < LEVELS; k++) {
            mix.level[k] += (to[k] - mix.level[k]) * dt * 1.5f;
            if (mix.level[k] < 1e-5f && to[k] == 0) mix.level[k] = 0;
        }
        float out[2] = {0, 0}, send = 0;
        mix.waterSide += (sideTo - mix.waterSide) * dt * 8; // quick, so turning your head is heard
        float nearLeft = 1 - 0.7f * fmaxf(mix.waterSide, 0), nearRight = 1 - 0.7f * fmaxf(-mix.waterSide, 0);

        // Wind: a deep body, a faint whistle in strong gusts, and leaves rustling
        float gust = Wander(&mix.gust, 1.5f, 5, 0.7f);
        float flutter = Wander(&mix.flutter, 0.02f, 0.09f, 40);
        for (int c = 0; c < 2; c++) { // each ear hears its own
            float body = LowPass(&mix.windA[c], Hiss(), 35 + 170 * gust * (c ? 1.1f : 0.9f)); // mostly rumble
            body = LowPass(&mix.windB[c], body, 450);
            float air = Hiss() * (0.0015f + 0.012f * gust * gust); // the thin hiss on top
            float whistle = BandPass(&mix.whistle[c], Hiss(), (c ? 610 : 540) + 500 * gust, 0.12f);
            float rustle = BandPass(&mix.rustle[c], Hiss(), c ? 4300 : 3700, 1.1f);
            out[c] += mix.level[WIND] * 0.45f * (body * (0.5f + 7 * gust * gust * gust) + air + whistle * gust * gust * gust * 0.010f);
            out[c] += mix.level[LEAVES] * rustle * (0.012f + 0.09f * gust * gust) * (0.3f + 1.4f * flutter * flutter);
        }

        // Water: bubbles over a soft rush, with waves that lap and fall back
        if (mix.level[WATER] > 0) {
            float flow = Wander(&mix.stream, 0.3f, 1.2f, 3);
            if ((mix.nextBubble -= dt) < 0) {
                mix.nextBubble = -logf(1 - Random01()) / (30 + 220 * flow * mix.level[WATER]);
                Bubble *b = &bubbles[nextBubble];
                NewBubble(500, 4200, 0.06f * mix.level[WATER] * mix.level[WATER]);
                b->left *= nearLeft, b->right *= nearRight;
            }
            float lap = Wander(&mix.lap, 1.2f, 3.5f, 1.4f);
            float rush = BandPass(&mix.rush, Hiss(), 1100, 1.6f) * 0.026f + LowPass(&mix.rumble, Hiss(), 180) * 0.11f;
            float wave = BandPass(&mix.lapping, Hiss(), 350 + 700 * lap, 1.3f) * 0.05f * lap * lap * lap;
            out[0] += mix.level[WATER] * 1.4f * (rush + wave) * nearLeft;
            out[1] += mix.level[WATER] * 1.4f * (rush + wave * 0.8f) * nearRight;
        }
        // Rain: a broad hiss of countless drops, and single ones landing close by
        if (mix.level[RAIN] > 0) {
            float rain = mix.level[RAIN];
            for (int c = 0; c < 2; c++) {
                float hiss = BandPass(&mix.shower[c], Hiss(), c ? 5200 : 4700, 1.7f) * 0.05f;
                float patter = BandPass(&mix.patter[c], Hiss(), c ? 1500 : 1300, 1.5f) * 0.03f;
                out[c] += rain * (hiss + patter * (0.3f + 0.7f * rain));
            }
            if ((mix.nextDrop -= dt) < 0) {
                mix.nextDrop = -logf(1 - Random01()) / (15 + 90 * rain);
                NewBubble(1800, 6500, 0.05f * rain);
            }
        }
        mix.under += (underTo - mix.under) * dt * 14;
        if (mix.under < 1e-4f && underTo == 0) mix.under = 0;
        else if ((mix.nextDrop -= dt * mix.under) < 0) { // air on its way up, now and then
            mix.nextDrop = Random01() < 0.8f ? Between(0.03f, 0.12f) : Between(0.5f, 2.5f);
            NewBubble(180, 700, 0.10f);
        }
        Bubbles(&out[0], &out[1]);

        // Crickets: short trains of pulses, one on each side
        if (mix.level[INSECTS] > 0) {
            for (int c = 0; c < 2; c++) {
                // Wrapped, or the float grows too big to advance. Whole waves fit 0.62 s, so no click.
                float t = mix.chirpTime[c] = fmodf(mix.chirpTime[c] + dt * (c ? 1.13f : 1), 0.62f);
                if (t < 0.14f && fmodf(t, 0.035f) < 0.018f)
                    out[c] += sinf(2 * PI * (c ? 4650 : 4200) * t) * 0.012f * mix.level[INSECTS] * sinf(PI * fmodf(t, 0.035f) / 0.018f);
            }
        }

        if (mix.level[BIRDS] > 0.02f && (mix.nextSong -= dt * mix.level[BIRDS]) < 0) {
            mix.nextSong = Between(0.4f, 2.8f);
            int first = (int)(Random01() * SINGERS);
            for (int k = 0; k < SINGERS; k++) {
                int b = (first + k) % SINGERS;
                if (singers[b].notes <= 0 && farTo[b] >= 0) { NewSong(&singers[b]); break; }
            }
        }
        for (int b = 0; b < SINGERS; b++) {
            if (singers[b].notes <= 0) continue;
            Singer *s = &singers[b];
            if (farTo[b] >= 0) s->far += (farTo[b] - s->far) * dt * 8; // the player walks and turns while it sings
            s->side += (perchSideTo[b] - s->side) * dt * 8;
            float v = Sing(s);
            out[0] += v * (1 - 0.8f * s->side), out[1] += v * (1 + 0.8f * s->side);
            send += v * 2 * (0.3f + s->far);
        }

        float step = Footstep();
        out[0] += step * (1 - 0.25f * steps.side), out[1] += step * (1 + 0.25f * steps.side);
        send += step * stepSounds[steps.ground].echo;

        float air = Breath(effortTo) * (1 - mix.under);
        out[0] += air, out[1] += air;

        float blow = Snort();
        out[0] += blow * (1 - 0.7f * fmaxf(snort.side, 0)), out[1] += blow * (1 - 0.7f * fmaxf(-snort.side, 0));
        send += blow * 0.35f;
        hooves.side += (hoofSideTo - hooves.side) * dt * 8;
        float drum = Hoofbeats(hoofTo);
        out[0] += drum * (1 - 0.7f * fmaxf(hooves.side, 0)), out[1] += drum * (1 - 0.7f * fmaxf(-hooves.side, 0));

        float a = Echo(&mix.echo[0], 1557, send), b = Echo(&mix.echo[1], 1617, send);
        float c = Echo(&mix.echo[2], 1891, send), d = Echo(&mix.echo[3], 1999, send);
        out[0] += (a + c) * 0.18f;
        out[1] += (b + d) * 0.18f;

        if (mix.under > 0) { // water lets only the low part of what happens above through, and hums
            float hum = LowPass(&mix.deep, Hiss(), 90) * 0.35f;
            for (int ear = 0; ear < 2; ear++) {
                float dull = LowPass(&mix.muffled[ear][1], LowPass(&mix.muffled[ear][0], out[ear], 420), 420);
                out[ear] += (dull + hum - out[ear]) * mix.under;
            }
        }
        stereo[2 * i] = tanhf(out[0]); // loud moments are rounded off, not clipped
        stereo[2 * i + 1] = tanhf(out[1]);
    }
    for (int b = 0; b < SINGERS; b++) atomic_store(&singing[b], singers[b].notes > 0);
}

// --- What is around the player ----------------------------------------------

// Trees in the cells around a point, from 0 (open) to 1 (forest)
static float Forest(float x, float z, int reach) {
    int cx = (int)floorf(x / PROP_CELL), cz = (int)floorf(z / PROP_CELL), trees = 0;
    for (int dz = -reach; dz <= reach; dz++)
        for (int dx = -reach; dx <= reach; dx++) {
            Prop p;
            trees += PropInCell(cx + dx, cz + dz, &p) && PropIsTree(p.kind);
        }
    return Clamp(trees / ((2 * reach + 1) * (2 * reach + 1) * 0.6f), 0, 1);
}

Ground SoundGroundAt(float x, float z) {
    PropKind on = PROP_ROCK;
    if (PropsTop(x, z, &on) > LandBed(x, z)) return on == PROP_LOG ? GROUND_WOOD : GROUND_ROCK;
    switch (LandKindAt(x, z)) {
        case LAND_WATER: return GROUND_WATER;
        case LAND_SAND: return GROUND_SAND;
        case LAND_ROCK: return GROUND_ROCK;
        case LAND_SNOW: return GROUND_SNOW;
        default: return Forest(x, z, 1) > 0.3f ? GROUND_LEAVES : GROUND_GRASS;
    }
}

Ambience SoundAmbience(Vector3 eye, float speed, float sunHeight) {
    // Closest water in a few rings around the player
    float water = 0;
    Vector2 waterFrom = {0};
    static const float rings[] = {3, 10, 22, 40};
    for (int r = 0; r < 4 && water == 0; r++) {
        int wet = 0;
        for (int a = 0; a < 16; a++) { // with fewer, small ponds and rivers slip between
            float x = cosf(a * PI / 8), z = sinf(a * PI / 8);
            if (LandBed(eye.x + rings[r] * x, eye.z + rings[r] * z) >= 0) continue;
            waterFrom = Vector2Add(waterFrom, (Vector2){x, z});
            wet++;
        }
        if (wet) water = 1 - r * 0.25f, waterFrom = Vector2Scale(waterFrom, 1.0f / wet);
    }

    float above = eye.y - LandHeight(eye.x, eye.z);
    float forest = Forest(eye.x, eye.z, 2);
    float wind = 0.18f + 0.55f * SmoothStep(20, 150, eye.y) + 0.5f * SmoothStep(20, 160, speed) + 0.2f * SmoothStep(5, 40, above);
    float birds = (0.25f + 0.75f * forest) * SmoothStep(TREE_LINE + 20, TREE_LINE - 20, eye.y) * SmoothStep(60, 10, above);
    float near = SmoothStep(25, 4, above); // the small sounds don't carry up into the air
    float meadow = SmoothStep(2.5f, 5, eye.y) * SmoothStep(TREE_LINE, TREE_LINE - 30, eye.y) * (1 - forest);
    return (Ambience){
        .wind = Clamp(wind * (1 - 0.4f * forest), 0, 1),
        .water = water * SmoothStep(30, 5, above),
        .waterFrom = waterFrom,
        // Birds sleep at night, and are busiest just after sunrise and before sunset
        .birds = Clamp(birds * SmoothStep(-0.1f, 0.05f, sunHeight) * (1.5f - 0.6f * SmoothStep(0.1f, 0.6f, sunHeight)), 0, 1),
        .leaves = forest * near,
        .insects = meadow * near * (1 - 0.7f * SmoothStep(-0.05f, 0.4f, sunHeight)), // loudest at night
    };
}

// --- Following the player ---------------------------------------------------

static AudioStream stream;
static Vector3 lastPosition;
static float sinceListen = LISTEN_EVERY;
static unsigned int stepsHeard;
static bool wasGrounded = true;
static Ambience around;

// Right-handed axes: facing (x, z), the listener's right is (-z, x)
static float SideOf(Vector2 from, Vector3 forward) {
    float length = hypotf(forward.x, forward.z);
    return length > 0 ? Clamp((from.y * forward.x - from.x * forward.z) / length, -1, 1) : 0;
}

// --- Birds in the trees -----------------------------------------------------

#define BIRD_RANGE 70.0f // units; songs from farther away are not heard
#define BIRD_SHY 7.0f    // flies off, once its song is over, if the player comes this near

static struct { Vector3 at; bool taken, sang; unsigned int bird; } trees[SINGERS];

// A random tree near the player, or false if none of a few places tried has one
static bool FindPerch(Vector3 eye, Vector3 *at) {
    for (int try = 0; try < 12; try++) {
        float angle = GetRandomValue(0, 6282) / 1000.0f, distance = GetRandomValue(12, (int)BIRD_RANGE - 10);
        Prop p;
        int cellX = (int)floorf((eye.x + cosf(angle) * distance) / PROP_CELL), cellZ = (int)floorf((eye.z + sinf(angle) * distance) / PROP_CELL);
        if (!PropInCell(cellX, cellZ, &p) || !PropIsTree(p.kind)) continue;
        *at = (Vector3){p.position.x, p.position.y + p.size * 0.8f, p.position.z};
        return true;
    }
    return false;
}

// Keeps a bird in up to three trees, and tells the audio thread where they are from here.
// look: whether to search for trees this time
static void Perch(Vector3 eye, Vector3 forward, bool look) {
    for (int i = 0; i < SINGERS; i++) {
        bool busy = atomic_load(&singing[i]);
        float distance = Vector3Distance(trees[i].at, eye);
        if (!busy && trees[i].taken) {
            bool moves = trees[i].sang && GetRandomValue(0, 3) == 0; // sings a few songs from each tree
            if (moves || distance > BIRD_RANGE || distance < BIRD_SHY) trees[i].taken = false;
        }
        trees[i].sang = busy;
        if (!busy && !trees[i].taken && look && FindPerch(eye, &trees[i].at)) {
            trees[i].taken = true, trees[i].bird++;
            distance = Vector3Distance(trees[i].at, eye);
        }
        // Over the whole distance, height too: one straight above or below is to neither side
        Vector2 towards = Vector2Scale((Vector2){trees[i].at.x - eye.x, trees[i].at.z - eye.z}, 1 / fmaxf(distance, 0.01f));
        SoundPerch(i, trees[i].bird, trees[i].taken ? fminf(distance / BIRD_RANGE, 1) : -1, SideOf(towards, forward));
    }
}

void SoundAnimals(DeerNoise deer, const Camera3D *listener) {
    static unsigned int alarms;
    Vector3 forward = Vector3Subtract(listener->target, listener->position);
    if (deer.alarms != alarms) SoundSnort(deer.alarmLoud, SideOf(deer.alarm, forward));
    alarms = deer.alarms;
    SoundHooves(deer.hoofLoud, SideOf(deer.hooves, forward));
}

static void Callback(void *buffer, unsigned int frames) { SoundRender(buffer, frames); }

void SoundLoad(void) {
    InitAudioDevice();
    if (!IsAudioDeviceReady()) return; // raylib has already logged why
    stream = LoadAudioStream(SOUND_RATE, 32, 2);
    SetAudioStreamCallback(stream, Callback);
    PlayAudioStream(stream);
}

void SoundUnload(void) {
    if (!IsAudioDeviceReady()) return;
    UnloadAudioStream(stream);
    CloseAudioDevice();
}

void SoundUpdate(const Player *player, float seconds, float sunHeight, Weather weather) {
    Vector3 at = player->camera.position;
    float moved = Vector2Distance((Vector2){at.x, at.z}, (Vector2){lastPosition.x, lastPosition.z});
    float speed = seconds > 0 && moved < 20 ? moved / seconds : 0; // a big jump is not movement
    lastPosition = at;

    bool look = (sinceListen += seconds) >= LISTEN_EVERY;
    Vector3 forward = Vector3Subtract(player->camera.target, at);
    Perch(at, forward, look);
    if (look) {
        sinceListen = 0;
        around = SoundAmbience(at, player->flying ? speed : 0, sunHeight);
    }
    around.waterSide = SideOf(around.waterFrom, forward);
    Ambience heard = around;
    heard.wind = fminf(heard.wind * weather.wind, 1);
    heard.leaves = fminf(heard.leaves * weather.wind, 1);
    heard.birds *= 1 - 0.6f * fmaxf(weather.cloud, weather.fog); // quieter under a dull sky
    float falling = RainFalling(weather), snow = SnowShare(at.y);
    heard.rain = falling * (1 - snow); // snow falls without a sound
    heard.birds *= 1 - 0.8f * falling;
    heard.insects *= 1 - falling;
    SoundSetAmbience(heard);
    SoundBreath(player->effort);
    SoundUnder(at.y < 0);

    bool stepped = player->steps != stepsHeard;
    stepsHeard = player->steps;
    if (player->flying || !player->grounded) {
        wasGrounded = player->flying; // switching to walking in mid-air still lands
        return;
    }
    bool landed = !wasGrounded;
    wasGrounded = true;
    if (landed) { // on both feet, louder from higher
        SoundStep(SoundGroundAt(at.x, at.z), Clamp(0.5f + 0.12f * player->impact, 0.5f, 2.2f), 0);
    } else if (stepped) { // swing follows the pace: 1 at a walk, 1.5 at a run
        SoundStep(SoundGroundAt(at.x, at.z), fmaxf(0.7f * player->swing - 0.05f, 0.25f), player->steps & 1 ? -1 : 1);
    }
}
