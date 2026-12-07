#include <SDL.h>
#include <stdio.h>
#include <string.h>

#include "view/ui.h"

typedef enum { KEY_NONE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_DASH } Control;
typedef struct {
    Game game;
    SceneEffects effects;
    SceneView view;
    Control held[SDL_NUM_SCANCODES];
    SceneLanguage language;
    uint32_t seed;
    bool quit, paused, dash;
} Session;

static Control movement_control(SDL_Scancode scan, SDL_Keycode key)
{
    switch (scan) {
    case SDL_SCANCODE_UP: case SDL_SCANCODE_W: return KEY_UP;
    case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: return KEY_DOWN;
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: return KEY_LEFT;
    case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: return KEY_RIGHT;
    case SDL_SCANCODE_SPACE: case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return KEY_DASH;
    default: break;
    }
    switch (key) {
    case SDLK_UP: case SDLK_w: return KEY_UP;
    case SDLK_DOWN: case SDLK_s: return KEY_DOWN;
    case SDLK_LEFT: case SDLK_a: return KEY_LEFT;
    case SDLK_RIGHT: case SDLK_d: return KEY_RIGHT;
    case SDLK_SPACE: case SDLK_LSHIFT: case SDLK_RSHIFT: return KEY_DASH;
    default: return KEY_NONE;
    }
}

static void reset_run(Session *s)
{
    game_reset(&s->game, s->seed);
    effects_reset(&s->effects, &s->game);
    s->paused = s->dash = false;
    s->view.intro_remaining = 0;
}

static void begin_run(Session *s)
{
    if (s->game.phase != GAME_READY) return;
    game_begin(&s->game);
    /* The intro is visual only: movement and charge inputs work immediately. */
    s->view.intro_remaining = SCENE_INTRO_TIME;
}

static void next_menu(Session *s)
{
    ++s->seed;
    reset_run(s);
}

static void new_run(Session *s)
{
    next_menu(s);
    begin_run(s);
}

static void view_step(Session *s, float elapsed)
{
    if (s->paused || (s->game.phase != GAME_READY && s->game.phase != GAME_RUNNING)) return;
    s->view.time += elapsed;
    s->view.intro_remaining = SDL_max(0, s->view.intro_remaining - elapsed);
}

static void handle_event(Session *s, const SDL_Event *event)
{
    if (event->type == SDL_QUIT) s->quit = true;
    if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
        memset(s->held, 0, sizeof s->held);
        s->dash = false;
        if (s->game.phase == GAME_RUNNING) {
            s->paused = true;
            s->view.intro_remaining = 0;
        }
    }
    if (event->type == SDL_MOUSEBUTTONDOWN && event->button.button == SDL_BUTTON_LEFT &&
        s->game.phase == GAME_READY) begin_run(s);
    if (event->type != SDL_KEYDOWN && event->type != SDL_KEYUP) return;
    SDL_Scancode scan = event->key.keysym.scancode;
    SDL_Keycode key = event->key.keysym.sym;
    SDL_Scancode slot = scan != SDL_SCANCODE_UNKNOWN ? scan : SDL_GetScancodeFromKey(key);
    bool valid_slot = slot > SDL_SCANCODE_UNKNOWN && slot < SDL_NUM_SCANCODES;
    if (event->type == SDL_KEYUP) {
        if (valid_slot) s->held[slot] = KEY_NONE;
        return;
    }
    if (event->key.repeat) return;
    if (scan == SDL_SCANCODE_F2 || key == SDLK_F2) {
        s->language = s->language == SCENE_ZH ? SCENE_EN : SCENE_ZH;
        return;
    }
    if (scan == SDL_SCANCODE_ESCAPE || key == SDLK_ESCAPE) {
        if (s->game.phase == GAME_RUNNING) {
            s->paused = !s->paused;
            s->dash = false;
            if (s->paused) s->view.intro_remaining = 0;
        } else s->quit = true;
        return;
    }
    if (scan == SDL_SCANCODE_R || key == SDLK_r) {
        new_run(s);
        return;
    }
    if (scan == SDL_SCANCODE_RETURN || scan == SDL_SCANCODE_KP_ENTER || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (s->game.phase == GAME_READY) begin_run(s);
        else if (s->game.phase != GAME_RUNNING) next_menu(s);
        s->paused = false;
        return;
    }
    Control control = movement_control(scan, key);
    if (valid_slot) s->held[slot] = control;
    if (control >= KEY_UP && control <= KEY_RIGHT && s->game.phase == GAME_READY) begin_run(s);
    if (control == KEY_DASH && s->game.phase == GAME_RUNNING && !s->paused) s->dash = true;
}

static void poll_events(Session *s)
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) handle_event(s, &event);
}

static void simulation_step(Session *s)
{
    if (s->paused || s->game.phase != GAME_RUNNING) return;
    bool controls[KEY_DASH + 1] = {0};
    for (int i = 0; i < SDL_NUM_SCANCODES; ++i) controls[s->held[i]] = true;
    Vec2 move = {(float)(controls[KEY_RIGHT] - controls[KEY_LEFT]), (float)(controls[KEY_DOWN] - controls[KEY_UP])};
    game_step(&s->game, (GameInput){.move = move, .dash = s->dash});
    effects_step(&s->effects, &s->game);
    s->dash = false;
}

static bool push_key(Uint32 type, SDL_Scancode scan, SDL_Keycode key)
{
    SDL_Event event = {0};
    event.type = type;
    event.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
    event.key.keysym.scancode = scan;
    event.key.keysym.sym = key;
    return SDL_PushEvent(&event) == 1;
}

static bool input_smoke_test(void)
{
    static const struct { SDL_Scancode scan; SDL_Keycode key; Vec2 expected; } cases[] = {
        {SDL_SCANCODE_W, SDLK_UNKNOWN, {0, -1}}, {SDL_SCANCODE_A, SDLK_UNKNOWN, {-1, 0}},
        {SDL_SCANCODE_S, SDLK_UNKNOWN, {0, 1}}, {SDL_SCANCODE_D, SDLK_UNKNOWN, {1, 0}},
        {SDL_SCANCODE_UNKNOWN, SDLK_w, {0, -1}}, {SDL_SCANCODE_RIGHT, SDLK_RIGHT, {1, 0}}
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); ++i) {
        Session s = {.language = SCENE_ZH, .seed = 1};
        reset_run(&s);
        Vec2 start = s.game.player.pos;
        if (!push_key(SDL_KEYDOWN, cases[i].scan, cases[i].key)) return false;
        poll_events(&s);
        for (int t = 0; t < 16; ++t) simulation_step(&s);
        Vec2 end = s.game.player.pos;
        Vec2 drive = s.game.player.drive;
        if (s.game.phase != GAME_RUNNING || (end.x - start.x) * cases[i].expected.x +
            (end.y - start.y) * cases[i].expected.y < .10f) return false;
        if (!push_key(SDL_KEYUP, cases[i].scan, cases[i].key)) return false;
        poll_events(&s);
        simulation_step(&s);
        if (s.game.player.drive.x * drive.x + s.game.player.drive.y * drive.y >= drive.x * drive.x + drive.y * drive.y) return false;
    }
    Session s = {.language = SCENE_ZH, .seed = 1};
    reset_run(&s);
    Game waiting;
    SceneEffects waiting_fx;
    memcpy(&waiting, &s.game, sizeof waiting);
    memcpy(&waiting_fx, &s.effects, sizeof waiting_fx);
    for (int i = 0; i < 180; ++i) {
        view_step(&s, GAME_STEP);
        simulation_step(&s);
    }
    if (s.view.time < 1 || memcmp(&waiting, &s.game, sizeof waiting) != 0 ||
        memcmp(&waiting_fx, &s.effects, sizeof waiting_fx) != 0) return false;
    if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_F2, SDLK_F2) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_D, SDLK_d) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_SPACE, SDLK_SPACE)) return false;
    poll_events(&s);
    simulation_step(&s);
    if (s.language != SCENE_EN || s.game.phase != GAME_RUNNING || s.game.player.drive.x <= 0 ||
        s.game.player.dash <= 0 || s.view.intro_remaining <= 0) return false;
    view_step(&s, SCENE_INTRO_TIME / 2);
    if (s.view.intro_remaining <= 0 || s.view.intro_remaining >= SCENE_INTRO_TIME) return false;
    SDL_Event lost = {0};
    lost.type = SDL_WINDOWEVENT;
    lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    if (SDL_PushEvent(&lost) != 1) return false;
    poll_events(&s);
    if (!s.paused || s.held[SDL_SCANCODE_D] != KEY_NONE || s.view.intro_remaining != 0) return false;
    float paused_time = s.view.time;
    view_step(&s, 1);
    if (s.view.time != paused_time) return false;

    for (int phase = GAME_WON; phase <= GAME_DRAW; ++phase) {
        s.game.phase = (GamePhase)phase;
        s.game.duel = true;
        s.game.end = END_EXHAUSTED;
        s.game.time = 30;
        s.game.meals = 2;
        uint32_t seed = s.seed;
        if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
        poll_events(&s);
        if (s.game.phase != GAME_READY || s.game.time != 0 || s.game.meals != 0 || s.seed != seed + 1 ||
            s.paused || s.view.intro_remaining != 0 || s.language != SCENE_EN || s.game.duel || s.game.end != END_NONE) return false;
        SDL_Event repeat = {0};
        repeat.type = SDL_KEYDOWN;
        repeat.key.repeat = 1;
        repeat.key.keysym.scancode = SDL_SCANCODE_RETURN;
        repeat.key.keysym.sym = SDLK_RETURN;
        if (SDL_PushEvent(&repeat) != 1) return false;
        poll_events(&s);
        if (s.game.phase != GAME_READY) return false;
        if (!push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
            !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
        poll_events(&s);
        if (s.game.phase != GAME_RUNNING || s.seed != seed + 1 || s.view.intro_remaining != SCENE_INTRO_TIME) return false;
        view_step(&s, SCENE_INTRO_TIME);
        if (s.view.intro_remaining != 0 || s.game.time != 0) return false;
    }
    return true;
}

static bool begin_frame(SDL_Renderer *r, SDL_Texture *frame)
{
    return SDL_SetRenderTarget(r, frame) == 0 &&
        SDL_RenderSetScale(r, (float)FRAME_WIDTH / VIEW_WIDTH, (float)FRAME_HEIGHT / VIEW_HEIGHT) == 0;
}

static void present_frame(SDL_Renderer *r, SDL_Texture *frame)
{
    SDL_SetRenderTarget(r, NULL);
    SDL_RenderSetScale(r, 1, 1);
    int w, h;
    if (SDL_GetRendererOutputSize(r, &w, &h) != 0 || w < 1 || h < 1) return;
    int fit_w = w, fit_h = w * FRAME_HEIGHT / FRAME_WIDTH;
    if (fit_h > h) { fit_h = h; fit_w = h * FRAME_WIDTH / FRAME_HEIGHT; }
    SDL_Rect fit = {(w - fit_w) / 2, (h - fit_h) / 2, fit_w, fit_h};
    SDL_SetRenderDrawColor(r, 8, 17, 18, 255);
    SDL_RenderClear(r);
    SDL_RenderCopy(r, frame, NULL, &fit);
    SDL_RenderPresent(r);
}

static int motion_smoke_test(Session *impact)
{
    Session motion = {.seed = 1};
    reset_run(&motion);
    game_begin(&motion.game);
    motion.held[SDL_SCANCODE_D] = KEY_RIGHT;
    for (int i = 0; i < 32; ++i) simulation_step(&motion);
    if (motion.effects.pose[0].effort <= .5f || motion.effects.pose[0].stride <= 0)
        return SDL_SetError("Running did not animate the gait");
    motion.held[SDL_SCANCODE_D] = KEY_NONE;
    unsigned before_brake = motion.effects.next_debris;
    simulation_step(&motion);
    if (motion.effects.pose[0].brake <= 0 || motion.effects.next_debris <= before_brake)
        return SDL_SetError("Braking did not brace the boar and kick up debris");
    motion.dash = true;
    unsigned before_dash = motion.effects.next_debris;
    for (int i = 0; i < 8; ++i) simulation_step(&motion);
    if (motion.game.player.dash <= 0 || motion.effects.pose[0].lean <= 0 || motion.effects.next_debris <= before_dash)
        return SDL_SetError("Charging did not produce a lean and debris");
    new_run(&motion);
    if (motion.effects.next_debris != 0 || motion.effects.pose[0].lean != 0)
        return SDL_SetError("Restart left visual effects from the previous run");

    reset_run(impact);
    Game *g = &impact->game;
    g->player.pos = (Vec2){-1.8f, .55f};
    g->boss.pos = (Vec2){1.6f, .55f};
    g->boss.face = (Vec2){-1, 0};
    g->boss_mode = BOSS_AIM;
    g->boss_timer = .04f;
    effects_reset(&impact->effects, g);
    game_begin(g);
    for (int i = 0; i < 120 && g->hits == 0; ++i) simulation_step(impact);
    if (g->hits == 0 || impact->effects.next_ripple != 1 || impact->effects.pose[0].impact <= 0)
        return SDL_SetError("The charge impact did not produce recoil and a ground ripple");
    float contact_life = impact->effects.ripples[0].remaining;
    impact->paused = true;
    simulation_step(impact);
    if (impact->effects.ripples[0].remaining != contact_life)
        return SDL_SetError("Impact effects advanced while paused");
    impact->paused = false;
    for (int i = 0; i < 9; ++i) simulation_step(impact);
    float life = impact->effects.ripples[0].remaining;
    return life > 0 && life < contact_life ? 0 : SDL_SetError("Impact ripple did not decay after resuming");
}

static int draw_smoke_test(SDL_Renderer *r, SDL_Texture *target, SDL_Texture *ground, const char *capture,
    SceneLanguage language, const char *capture_mode)
{
    int width, height;
    if (SDL_QueryTexture(target, NULL, NULL, &width, &height) != 0 || width != 1920 || height != 1080 ||
        !begin_frame(r, target)) return 1;
    Session menu = {.seed = 1};
    reset_run(&menu);
    scene_draw(r, ground, &menu.game, &menu.effects, &menu.view, false, SCENE_EN);
    scene_draw(r, ground, &menu.game, &menu.effects, &menu.view, false, SCENE_ZH);
    /* Sample the unobstructed middle arena (rather than the pulsing menu button). */
    SDL_Rect view_region = {0, 240, FRAME_WIDTH, 592};
    size_t region_size = (size_t)view_region.w * view_region.h * sizeof(Uint32);
    void *first = SDL_malloc(region_size), *second = SDL_malloc(region_size);
    bool animated = first && second && SDL_RenderReadPixels(r, &view_region, SDL_PIXELFORMAT_ARGB8888,
        first, view_region.w * sizeof(Uint32)) == 0;
    view_step(&menu, 1.25f);
    scene_draw(r, ground, &menu.game, &menu.effects, &menu.view, false, SCENE_ZH);
    animated = animated && SDL_RenderReadPixels(r, &view_region, SDL_PIXELFORMAT_ARGB8888,
        second, view_region.w * sizeof(Uint32)) == 0 && memcmp(first, second, region_size) != 0;
    SDL_free(first);
    SDL_free(second);
    if (!animated) {
        fprintf(stderr, "Menu scene did not animate or could not be read.\n");
        return 1;
    }
    Session intro = menu;
    begin_run(&intro);
    intro.held[SDL_SCANCODE_D] = KEY_RIGHT;
    for (int i = 0; i < 18; ++i) {
        simulation_step(&intro);
        view_step(&intro, GAME_STEP);
    }
    scene_draw(r, ground, &intro.game, &intro.effects, &intro.view, false, SCENE_EN);
    scene_draw(r, ground, &intro.game, &intro.effects, &intro.view, false, SCENE_ZH);
    Session s = intro;
    s.held[SDL_SCANCODE_D] = KEY_NONE;
    for (int i = 0; i < 94; ++i) {
        simulation_step(&s);
        view_step(&s, GAME_STEP);
    }
    Game sample = s.game;
    sample.pending = 13.5f;
    sample.player.energy = 14;
    sample.boss_pending = 10;
    sample.boss_mode = BOSS_EAT;
    sample.eat_slot = 0;
    scene_draw(r, ground, &sample, &s.effects, &s.view, false, SCENE_EN);
    scene_draw(r, ground, &sample, &s.effects, &s.view, true, SCENE_ZH);
    sample.event_time = 1;
    for (int i = EVENT_ATE; i <= EVENT_CLASH; ++i) {
        sample.event = (GameEvent)i;
        ui_draw(r, &sample, &s.view, false, SCENE_ZH);
    }
    sample.duel = true;
    sample.weight = GOAL_WEIGHT;
    sample.boss_weight = BOSS_MAX_WEIGHT;
    sample.pending = sample.boss_pending = 0;
    sample.phase = GAME_RUNNING;
    sample.event = EVENT_RIVAL_HIT;
    const float band = (INNER_RADIUS + ARENA_RADIUS) * .5f;
    sample.player.pos = (Vec2){-band, 0};
    sample.boss.pos = (Vec2){band, 0};
    ui_draw(r, &sample, &s.view, false, SCENE_ZH);
    ui_draw(r, &sample, &s.view, false, SCENE_EN);
    for (int phase = GAME_WON; phase <= GAME_DRAW; ++phase) {
        sample.phase = (GamePhase)phase;
        for (int end = END_EXHAUSTED; end <= END_RING_OUT; ++end) {
            sample.end = (GameEnd)end;
            sample.player.energy = end == END_EXHAUSTED && phase != GAME_WON ? 0 : 14;
            sample.boss.energy = end == END_EXHAUSTED && phase != GAME_LOST ? 0 : 14;
            ui_draw(r, &sample, &s.view, false, SCENE_ZH);
            ui_draw(r, &sample, &s.view, false, SCENE_EN);
        }
    }
    Session impact = {.seed = 1};
    if (motion_smoke_test(&impact) != 0) {
        fprintf(stderr, "Scene motion feedback smoke test: %s\n", SDL_GetError());
        return 1;
    }
    const Session *shot = !capture || strcmp(capture_mode, "impact") == 0 ? &impact :
        strcmp(capture_mode, "menu") == 0 ? &menu : strcmp(capture_mode, "intro") == 0 ? &intro : &s;
    scene_draw(r, ground, &shot->game, &shot->effects, &shot->view, false, language);
    if (!ui_font_complete()) {
        fprintf(stderr, "The built-in UI font is missing glyphs.\n");
        return 1;
    }
    SDL_Surface *frame = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!frame) return 1;
    SDL_Rect region = {0, 0, width, height};
    int result = SDL_RenderReadPixels(r, &region, frame->format->format, frame->pixels, frame->pitch);
    if (result == 0) {
        const Uint32 *top = frame->pixels;
        const Uint32 *middle = (const Uint32 *)((const Uint8 *)frame->pixels + (height / 2) * frame->pitch);
        if (top[0] == middle[width / 2]) result = SDL_SetError("Scene did not draw distinguishable pixels");
    }
    if (result == 0 && capture) {
        result = SDL_SaveBMP(frame, capture);
        SDL_RendererInfo info;
        if (result == 0 && SDL_GetRendererInfo(r, &info) == 0)
            printf("Capture: %dx%d via %s\n", width, height, info.name);
    }
    SDL_FreeSurface(frame);
    if (result != 0) fprintf(stderr, "Render smoke test: %s\n", SDL_GetError());
    return result != 0;
}

static int render_benchmark(SDL_Renderer *r, SDL_Texture *frame, SDL_Texture *ground)
{
    enum { WARMUP = 12, SAMPLES = 120 };
    Session s = {.seed = 1, .language = SCENE_ZH};
    reset_run(&s);
    s.view.time = 1.25f;
    if (!begin_frame(r, frame)) return 1;
    SDL_Rect pixel = {FRAME_WIDTH / 2, FRAME_HEIGHT / 2, 1, 1};
    Uint32 sample;
    Uint64 start = 0;
    for (int i = 0; i < WARMUP + SAMPLES; ++i) {
        if (i == WARMUP) start = SDL_GetPerformanceCounter();
        scene_draw(r, ground, &s.game, &s.effects, &s.view, false, s.language);
        /* Flush submitted work without a vsync wait or a full-frame transfer. */
        if (SDL_RenderReadPixels(r, &pixel, SDL_PIXELFORMAT_ARGB8888, &sample, sizeof sample) != 0) {
            fprintf(stderr, "Benchmark readback: %s\n", SDL_GetError());
            return 1;
        }
    }
    double elapsed = (double)(SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency();
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(r, &info) != 0) return 1;
    printf("Benchmark: %dx%d, %s, menu seed %u time %.2f, %d frames, %.3f ms/frame\n",
        FRAME_WIDTH, FRAME_HEIGHT, info.name, (unsigned)s.seed, s.view.time, SAMPLES, elapsed * 1000 / SAMPLES);
    return 0;
}

static int play(SDL_Renderer *renderer, SDL_Texture *frame, SDL_Texture *ground, bool vsync)
{
    Session s = {.language = SCENE_ZH, .seed = (uint32_t)SDL_GetPerformanceCounter()};
    reset_run(&s);
    Uint64 last = SDL_GetPerformanceCounter();
    const double frequency = (double)SDL_GetPerformanceFrequency();
    double accumulator = 0.0;
    while (!s.quit) {
        Uint64 now = SDL_GetPerformanceCounter();
        double elapsed = (double)(now - last) / frequency;
        last = now;
        poll_events(&s);
        if (s.quit) break;
        double dt = elapsed < 0.10 ? elapsed : 0.10;
        view_step(&s, (float)dt);
        if (s.game.phase == GAME_RUNNING && !s.paused) {
            accumulator += dt;
            while (accumulator >= GAME_STEP) {
                simulation_step(&s);
                accumulator -= GAME_STEP;
            }
        } else accumulator = 0.0;
        if (!begin_frame(renderer, frame)) return 1;
        scene_draw(renderer, ground, &s.game, &s.effects, &s.view, s.paused, s.language);
        present_frame(renderer, frame);
        if (!vsync) {
            double frame_time = (double)(SDL_GetPerformanceCounter() - now) / frequency;
            if (frame_time < 0.015) SDL_Delay((Uint32)((0.016 - frame_time) * 1000.0));
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    bool smoke = argc > 1 && strcmp(argv[1], "--smoke-test") == 0;
    bool input_smoke = argc > 1 && strcmp(argv[1], "--input-test") == 0;
    bool benchmark = argc > 1 && strcmp(argv[1], "--benchmark") == 0;
    bool headless = smoke || benchmark;
    SceneLanguage capture_language = argc > 3 && strcmp(argv[3], "en") == 0 ? SCENE_EN : SCENE_ZH;
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_StopTextInput();
    if (input_smoke) {
        bool ok = input_smoke_test();
        if (!ok) fprintf(stderr, "SDL input smoke test failed.\n");
        SDL_Quit();
        return !ok;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_Rect display;
    int window_width = FRAME_WIDTH, window_height = FRAME_HEIGHT;
    if (!headless && SDL_GetDisplayUsableBounds(0, &display) == 0 &&
        (display.w < FRAME_WIDTH + 16 || display.h < FRAME_HEIGHT + 48)) {
        window_width = SDL_max(320, SDL_min(display.w - 32, (display.h - 70) * 16 / 9));
        window_height = window_width * 9 / 16;
    }
    SDL_Window *window = SDL_CreateWindow("野猪抢饭 / Wild Boar", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, window_width, window_height, headless ? SDL_WINDOW_HIDDEN :
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_StopTextInput();
    SDL_Renderer *renderer = NULL;
    bool vsync = false;
    if (window) {
        Uint32 flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
        if (!headless) flags |= SDL_RENDERER_PRESENTVSYNC;
        renderer = SDL_CreateRenderer(window, -1, flags);
        vsync = renderer && !headless;
    }
    if (window && !renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *frame = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_TARGET, FRAME_WIDTH, FRAME_HEIGHT) : NULL;
    SDL_Texture *ground = NULL;
    int result = 0;
    if (!frame || SDL_SetTextureBlendMode(frame, SDL_BLENDMODE_NONE) != 0 ||
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND) != 0 ||
        !(ground = scene_create_ground(renderer))) {
        fprintf(stderr, "SDL renderer: %s\n", SDL_GetError());
        result = 1;
    } else if (smoke) {
        const char *capture_mode = argc > 4 ? argv[4] : "";
        result = draw_smoke_test(renderer, frame, ground, argc > 2 ? argv[2] : NULL, capture_language, capture_mode);
    } else if (benchmark) result = render_benchmark(renderer, frame, ground);
    else result = play(renderer, frame, ground, vsync);
    if (ground) SDL_DestroyTexture(ground);
    if (frame) SDL_DestroyTexture(frame);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}
