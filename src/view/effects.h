#ifndef PIG_EFFECTS_H
#define PIG_EFFECTS_H

#include "game/game.h"

#define DEBRIS_CAP 144
#define RIPPLE_CAP 8
#define KING_TRAIL_CAP 16
#define KING_TRAIL_TIME .34f
#define ASCENSION_EFFECT_TIME .76f

typedef struct { Vec2 facing; float stride, effort, lean, brake, impact; } BoarPose;
typedef enum { DUST, LEAF, EARTH, WOOD, STONE, GOLD } DebrisKind;
typedef struct {
    Vec2 pos, velocity;
    float height, lift, remaining, lifetime, size;
    DebrisKind kind;
} Debris;
typedef struct {
    Vec2 pos, direction;
    float remaining, lifetime, energy;
    ImpactKind kind;
    unsigned combo, opening_hit;
    bool tree;
} ImpactRipple;
typedef struct { Vec2 pos; float remaining; bool starts; } TrailPoint;
typedef struct {
    BoarPose pose[2];
    Debris debris[DEBRIS_CAP];
    ImpactRipple ripples[RIPPLE_CAP];
    TrailPoint trail[KING_TRAIL_CAP];
    Vec2 ascension_pos;
    float last_dash[2], last_speed[2], emission[2];
    float ascension_remaining, trail_sample;
    bool last_braking[2], was_ascended, trailing, terminal;
    unsigned next_debris, next_ripple, next_trail, broken_mask;
    uint32_t rng;
} SceneEffects;

void effects_reset(SceneEffects *fx, const Game *game);
void effects_step(SceneEffects *fx, const Game *game);

#endif
