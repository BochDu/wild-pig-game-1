#ifndef PIG_EFFECTS_H
#define PIG_EFFECTS_H

#include "game/game.h"

#define DEBRIS_CAP 144
#define RIPPLE_CAP 8

typedef struct { Vec2 facing; float stride, effort, lean, brake, impact; } BoarPose;
typedef enum { DUST, LEAF, EARTH } DebrisKind;
typedef struct {
    Vec2 pos, velocity;
    float height, lift, remaining, lifetime, size;
    DebrisKind kind;
} Debris;
typedef struct { Vec2 pos; float remaining, energy; } ImpactRipple;
typedef struct {
    BoarPose pose[2];
    Debris debris[DEBRIS_CAP];
    ImpactRipple ripples[RIPPLE_CAP];
    float previous_hit[2], last_dash[2], last_speed[2], emission[2];
    bool last_braking[2];
    unsigned next_debris, next_ripple;
    uint32_t rng;
} SceneEffects;

void effects_reset(SceneEffects *fx, const Game *game);
void effects_step(SceneEffects *fx, const Game *game);

#endif
