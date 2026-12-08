#ifndef PIG_UI_H
#define PIG_UI_H

#include "scene.h"

void ui_draw(SDL_Renderer *renderer, const Game *game, const SceneView *view, bool paused, SceneLanguage language);
bool ui_font_complete(void);
unsigned ui_pause_rule_count(void);
void ui_marker(SDL_Renderer *renderer, int x, int y, const char *label, SDL_Color accent, float progress);
void ui_impact_marker(SDL_Renderer *renderer, int x, int y, const Impact *impact, SceneLanguage language);

#endif
