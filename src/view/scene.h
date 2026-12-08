#ifndef PIG_SCENE_H
#define PIG_SCENE_H

#include <SDL.h>
#include "effects.h"

#define VIEW_WIDTH 1280
#define VIEW_HEIGHT 720
#define FRAME_WIDTH 1920
#define FRAME_HEIGHT 1080

typedef enum { SCENE_ZH, SCENE_EN } SceneLanguage;
typedef enum { SCENE_KEYBOARD_MOUSE, SCENE_XBOX } SceneInput;

#define SCENE_INTRO_TIME .32f
#define SCENE_VICTORY_TIME 1.2f
typedef struct {
    float time, intro_remaining, victory_time;
    SceneInput input;
    unsigned pause_rule;
} SceneView;

SDL_FPoint scene_project(Vec2 ground, float height);
SDL_Texture *scene_create_ground(SDL_Renderer *renderer);
void scene_draw(SDL_Renderer *renderer, SDL_Texture *ground, const Game *game, const SceneEffects *fx,
    const SceneView *view, bool paused, SceneLanguage language);

#endif
