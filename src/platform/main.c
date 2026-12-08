#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "view/ui.h"

typedef enum { KEY_NONE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_DASH, KEY_FOLLOW_UP } Control;
typedef struct {
    Game game;
    SceneEffects effects;
    SceneView view;
    Control held[SDL_NUM_SCANCODES];
    SceneLanguage language;
    uint32_t seed;
    SDL_AudioDeviceID audio;
    unsigned follow_ups;
    bool quit, paused, dash, ascend_requested;
} Session;

enum { IMPACT_AUDIO_RATE = 24000, AUDIO_ASCEND = IMPACT_BREAK + 1, AUDIO_WIN, AUDIO_CLIP_SAMPLES = 18000 };

static SDL_AudioDeviceID open_impact_audio(void)
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return 0;
    SDL_AudioSpec spec = {.freq = IMPACT_AUDIO_RATE, .format = AUDIO_F32SYS, .channels = 1, .samples = 512};
    return SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
}

static void impact_sound(Session *s, bool evolved, bool won, unsigned broken)
{
    if (!s->audio) return;
    static const struct { int priority; float duration, frequency, gain, grit; } sound[] = {
        [IMPACT_GRAZE] = {2, .075f, 285, .17f, .68f}, [IMPACT_HIT] = {3, .185f, 110, .36f, .26f},
        [IMPACT_WALL] = {1, .11f, 165, .24f, .44f}, [IMPACT_COUNTER] = {4, .245f, 150, .34f, .59f},
        [IMPACT_COMBO] = {5, .095f, 215, .32f, .25f}, [IMPACT_DIVINE] = {7, .21f, 145, .49f, .19f},
        [IMPACT_BREAK] = {6, .25f, 160, .44f, .69f}, [AUDIO_ASCEND] = {8, .54f, 196, .44f, .20f},
        [AUDIO_WIN] = {9, .74f, 392, .49f, .07f}
    };
    const Impact *hit = &s->game.player.impact, *rival = &s->game.boss.impact;
    int kind = hit->time == IMPACT_NOTICE_TIME ? hit->kind : IMPACT_NONE;
    if (rival->time == IMPACT_NOTICE_TIME && sound[rival->kind].priority > sound[kind].priority) {
        hit = rival;
        kind = hit->kind;
    }
    bool wood = false;
    for (int i = 0; i < OBSTACLE_COUNT; ++i)
        if ((broken & (1u << i)) && s->game.obstacles[i].tree) wood = true;
    if (won) kind = AUDIO_WIN;
    else if (evolved) kind = AUDIO_ASCEND;
    else if (broken && kind != IMPACT_DIVINE) kind = IMPACT_BREAK;
    if (kind == IMPACT_NONE) return;
    if (won || evolved || SDL_GetQueuedAudioSize(s->audio) > IMPACT_AUDIO_RATE * sizeof(float) / 15)
        SDL_ClearQueuedAudio(s->audio);
    const float tau = 6.2831853f;
    bool combo = (kind == IMPACT_COMBO || kind == IMPACT_DIVINE) && hit->combo > 0;
    bool finisher = combo && kind == IMPACT_DIVINE && hit->combo % 3 == 0;
    float freq = sound[kind].frequency;
    if (combo) freq *= 1 + .19f * SDL_min(hit->combo - 1, 5u);
    else if (wood && kind == IMPACT_BREAK) freq *= .66f;
    float pcm[AUDIO_CLIP_SAMPLES], filtered = 0;
    uint32_t noise = s->game.rng;
    int count = SDL_min(AUDIO_CLIP_SAMPLES, (int)((finisher ? .31f : sound[kind].duration) * IMPACT_AUDIO_RATE));
    for (int i = 0; i < count; ++i) {
        float t = (float)i / IMPACT_AUDIO_RATE, u = (float)i / count;
        noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
        float grain = 2.0f * (float)(noise & 65535u) / 65535.0f - 1;
        filtered = .55f * filtered + .45f * grain;
        float tone = sinf(tau * freq * t * (1 - .30f * u));
        float envelope = (1 - u) * (1 - u) * fminf(1, i / 24.0f);
        float texture = kind == IMPACT_GRAZE ? grain : filtered;
        if (kind == IMPACT_COUNTER) tone = .68f * tone + .32f * sinf(tau * 413 * t);
        else if (combo) {
            tone = .61f * tone + .39f * sinf(tau * freq * 2.02f * t);
            if (finisher) tone = .58f * tone + .42f * sinf(tau * 72 * t * (1 - .42f * u));
        } else if (kind == IMPACT_BREAK) {
            float rattle = fmaxf(0, cosf(tau * (wood ? 31 : 43) * t));
            texture = .55f * filtered + .45f * grain * rattle;
        } else if (kind == AUDIO_ASCEND) {
            tone = .42f * sinf(tau * freq * t * (1 + .42f * u)) + .29f * sinf(tau * freq * 2 * t) +
                .24f * sinf(tau * 82 * t * (1 - .35f * u));
            envelope = fminf(1, t * 60) * (1 - u);
        } else if (kind == AUDIO_WIN) {
            static const float notes[] = {392, 523.25f, 659.25f, 783.99f};
            int note = SDL_min(3, (int)(t / .12f));
            float beat = t - .12f * note;
            tone = .54f * sinf(tau * notes[note] * beat) + .23f * sinf(tau * 261.63f * t) +
                .13f * sinf(tau * 523.25f * t) + .34f * sinf(tau * 72 * t) * fmaxf(0, 1 - 7 * t);
            envelope = fminf(1, beat * 150) * fminf(1, (1 - u) * 3);
        }
        pcm[i] = sound[kind].gain * envelope * (tone * (1 - sound[kind].grit) + texture * sound[kind].grit);
    }
    SDL_QueueAudio(s->audio, pcm, (Uint32)(count * sizeof pcm[0]));
}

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
    if (s->audio) SDL_ClearQueuedAudio(s->audio);
    s->paused = s->dash = s->ascend_requested = false;
    s->follow_ups = 0;
    s->view.intro_remaining = s->view.victory_time = 0;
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
    if (s->paused || s->game.phase == GAME_LOST) return;
    s->view.time += elapsed;
    s->view.intro_remaining = SDL_max(0, s->view.intro_remaining - elapsed);
    if (s->game.phase == GAME_WON) s->view.victory_time = fminf(SCENE_VICTORY_TIME, s->view.victory_time + elapsed);
}

static void handle_event(Session *s, const SDL_Event *event)
{
    if (event->type == SDL_QUIT) s->quit = true;
    if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
        memset(s->held, 0, sizeof s->held);
        s->dash = s->ascend_requested = false;
        s->follow_ups = 0;
        if (s->game.phase == GAME_RUNNING) {
            s->paused = true;
            s->view.intro_remaining = 0;
            if (s->audio) SDL_ClearQueuedAudio(s->audio);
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
            s->dash = s->ascend_requested = false;
            s->follow_ups = 0;
            if (s->paused) {
                s->view.intro_remaining = 0;
                if (s->audio) SDL_ClearQueuedAudio(s->audio);
            }
        } else s->quit = true;
        return;
    }
    if (scan == SDL_SCANCODE_R || key == SDLK_r) {
        new_run(s);
        return;
    }
    if (scan == SDL_SCANCODE_F9 || key == SDLK_F9) {
        if (s->game.phase == GAME_READY) begin_run(s);
        if (s->game.phase == GAME_RUNNING && !s->paused && !s->game.ascended) s->ascend_requested = true;
        return;
    }
    if (scan == SDL_SCANCODE_RETURN || scan == SDL_SCANCODE_KP_ENTER || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (valid_slot) {
            if (s->held[slot] == KEY_FOLLOW_UP) return;
            s->held[slot] = KEY_FOLLOW_UP;
        }
        if (s->game.phase == GAME_READY) begin_run(s);
        else if (s->game.phase == GAME_LOST || (s->game.phase == GAME_WON && s->view.victory_time >= SCENE_VICTORY_TIME)) next_menu(s);
        else if (s->game.phase == GAME_RUNNING) {
            if (s->paused) s->paused = false;
            else if (game_follow_up_unlocked(&s->game) && s->follow_ups < 8) ++s->follow_ups;
        }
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
    if (s->paused) return;
    if (s->game.phase == GAME_WON) {
        effects_step(&s->effects, &s->game);
        return;
    }
    if (s->game.phase != GAME_RUNNING) return;
    bool controls[KEY_FOLLOW_UP + 1] = {0};
    for (int i = 0; i < SDL_NUM_SCANCODES; ++i) controls[s->held[i]] = true;
    Vec2 move = {(float)(controls[KEY_RIGHT] - controls[KEY_LEFT]), (float)(controls[KEY_DOWN] - controls[KEY_UP])};
    bool evolved = s->game.ascended;
    unsigned broken = s->effects.broken_mask;
    bool follow_up = s->follow_ups > 0;
    if (follow_up) --s->follow_ups;
    if (s->ascend_requested) s->game.weight = GOAL_WEIGHT;
    game_step(&s->game, (GameInput){.move = move, .dash = s->dash, .follow_up = follow_up});
    if (!game_follow_up_unlocked(&s->game)) s->follow_ups = 0;
    effects_step(&s->effects, &s->game);
    evolved = !evolved && s->game.ascended;
    bool won = s->game.phase == GAME_WON;
    if (evolved || won) s->view.intro_remaining = 0;
    impact_sound(s, evolved, won, s->effects.broken_mask & ~broken);
    s->dash = s->ascend_requested = false;
}

static bool push_key(Uint32 type, SDL_Scancode scan, SDL_Keycode key)
{
    SDL_Event event = {.key = {
        .type = type, .state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED,
        .keysym = {.scancode = scan, .sym = key}
    }};
    return SDL_PushEvent(&event) == 1;
}

static void smoke_layout(Game *g)
{
    static const Vec2 positions[] = {{-2.8f, -2.6f}, {2.8f, -2.6f}, {2.7f, 2.6f}, {-2.7f, 2.6f}};
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g->obstacles[i].pos = positions[i];
}

static void smoke_motion_lane(Game *g)
{
    smoke_layout(g);
    g->player.pos = (Vec2){-1.8f, 0};
    g->boss.stun = 10;
}

static bool king_shortcut_input_test(void)
{
    for (int in_run = 0; in_run < 2; ++in_run) {
        Session s = {.seed = 1};
        reset_run(&s);
        if (in_run) {
            begin_run(&s);
            s.game.player.energy = MIN_ACTIVE_ENERGY;
            s.game.player.stun = 1;
        }
        if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_F9, SDLK_F9) ||
            !push_key(SDL_KEYUP, SDL_SCANCODE_F9, SDLK_F9)) return false;
        poll_events(&s);
        simulation_step(&s);
        if (s.game.phase != GAME_RUNNING || s.game.end != END_NONE || !s.game.ascended ||
            s.game.weight != GOAL_WEIGHT || s.game.player.energy != FULL_ENERGY || s.game.player.stun != 0 ||
            s.effects.ascension_remaining <= 0) return false;

        if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_R, SDLK_r) ||
            !push_key(SDL_KEYUP, SDL_SCANCODE_R, SDLK_r)) return false;
        poll_events(&s);
        simulation_step(&s);
        if (s.game.phase != GAME_RUNNING || s.game.ascended || s.game.weight != START_WEIGHT ||
            s.effects.ascension_remaining != 0) return false;
    }
    return true;
}

static bool input_smoke_test(void)
{
    if (!king_shortcut_input_test()) return false;
    static const struct { SDL_Scancode scan; SDL_Keycode key; Vec2 expected; } cases[] = {
        {SDL_SCANCODE_W, SDLK_UNKNOWN, {0, -1}}, {SDL_SCANCODE_A, SDLK_UNKNOWN, {-1, 0}},
        {SDL_SCANCODE_S, SDLK_UNKNOWN, {0, 1}}, {SDL_SCANCODE_D, SDLK_UNKNOWN, {1, 0}},
        {SDL_SCANCODE_UNKNOWN, SDLK_w, {0, -1}}, {SDL_SCANCODE_RIGHT, SDLK_RIGHT, {1, 0}}
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); ++i) {
        Session s = {.language = SCENE_ZH, .seed = 1};
        reset_run(&s);
        smoke_motion_lane(&s.game);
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

    SDL_Event repeat = {0};
    repeat.type = SDL_KEYDOWN;
    repeat.key.repeat = 1;
    repeat.key.keysym.scancode = SDL_SCANCODE_RETURN;
    repeat.key.keysym.sym = SDLK_RETURN;
    s.game.player.pos = (Vec2){0, 0};
    s.game.player.drive = (Vec2){0};
    s.game.player.dash = 0;
    s.game.boss.pos = (Vec2){1.3f, 0};
    s.game.boss.stun = 10;
    s.game.boss.counter_window = TERRAIN_OPENING_TIME;
    if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
    poll_events(&s);
    if (s.paused || s.follow_ups != 0) return false;
    simulation_step(&s);
    if (s.game.combo_count != 0) return false;

    s.game.boss.counter_window = 0;
    float before_combo = s.game.boss.energy;
    if (!push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
    poll_events(&s);
    if (s.follow_ups != 0) return false;
    simulation_step(&s);
    if (s.game.combo_count != 0 || s.game.boss.energy != before_combo) return false;
    s.game.boss.counter_window = TERRAIN_OPENING_TIME;
    if (SDL_PushEvent(&repeat) != 1) return false;
    poll_events(&s);
    simulation_step(&s);
    if (s.game.combo_count != 0 || s.game.boss.energy != before_combo) return false;
    if (!push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
    poll_events(&s);
    simulation_step(&s);
    float energy = s.game.boss.energy;
    if (s.game.combo_count != 1 || before_combo - energy < 11) return false;
    for (int i = 0; i < 8; ++i) {
        if (SDL_PushEvent(&repeat) != 1) return false;
        poll_events(&s);
        simulation_step(&s);
    }
    if (s.game.combo_count != 1 || s.game.boss.energy != energy) return false;
    if (!push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER) ||
        !push_key(SDL_KEYUP, SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
        !push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
    poll_events(&s);
    simulation_step(&s);
    if (s.game.combo_count != 2 || s.follow_ups != 1) return false;
    simulation_step(&s);
    if (s.game.combo_count != 3 || s.follow_ups != 0) return false;

    s.game.boss.counter_window = GAME_STEP;
    energy = s.game.boss.energy;
    if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER) ||
        !push_key(SDL_KEYUP, SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER) ||
        !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
        !push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
    poll_events(&s);
    if (s.follow_ups != 2) return false;
    simulation_step(&s);
    if (s.follow_ups != 0 || s.game.combo_window != 0 || s.game.boss.energy != energy) return false;

    for (int phase = GAME_WON; phase <= GAME_LOST; ++phase) {
        s.game.phase = (GamePhase)phase;
        s.game.ascended = phase == GAME_WON;
        s.game.end = s.game.ascended ? END_RIVAL_EXHAUSTED : END_EXHAUSTED;
        s.game.time = 30;
        s.game.meals = 2;
        uint32_t seed = s.seed;
        if (s.game.ascended) {
            if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
                !push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
            poll_events(&s);
            if (s.game.phase != GAME_WON || s.seed != seed) return false;
            view_step(&s, SCENE_VICTORY_TIME);
        }
        if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
        poll_events(&s);
        if (s.game.phase != GAME_READY || s.game.time != 0 || s.game.meals != 0 || s.seed != seed + 1 ||
            s.paused || s.view.intro_remaining != 0 || s.view.victory_time != 0 || s.language != SCENE_EN ||
            s.game.ascended || s.game.end != END_NONE || s.follow_ups != 0) return false;
        if (SDL_PushEvent(&repeat) != 1) return false;
        poll_events(&s);
        if (s.game.phase != GAME_READY) return false;
        if (!push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
            !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
            !push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
        poll_events(&s);
        if (s.game.phase != GAME_RUNNING || s.seed != seed + 1 || s.view.intro_remaining != SCENE_INTRO_TIME) return false;
        view_step(&s, SCENE_INTRO_TIME);
        if (s.view.intro_remaining != 0 || s.game.time != 0 || s.follow_ups != 0) return false;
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
    smoke_motion_lane(&motion.game);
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
    if (motion.game.player.dash_spent != DASH_COST || motion.game.player.dash_notice <= 0)
        return SDL_SetError("Active charge did not record its own stamina cost");
    new_run(&motion);
    if (motion.effects.next_debris != 0 || motion.effects.pose[0].lean != 0)
        return SDL_SetError("Restart left visual effects from the previous run");

    reset_run(impact);
    Game *g = &impact->game;
    smoke_layout(g);
    g->player.pos = (Vec2){-1.8f, .55f};
    g->boss.pos = (Vec2){1.6f, .55f};
    g->boss.face = (Vec2){-1, 0};
    g->boss_mode = BOSS_AIM;
    g->boss_timer = .04f;
    effects_reset(&impact->effects, g);
    game_begin(g);
    for (int i = 0; i < 120 && g->hits == 0; ++i) simulation_step(impact);
    if (g->player.impact.kind != IMPACT_HIT || impact->effects.next_ripple != 1 || impact->effects.pose[0].impact <= 0)
        return SDL_SetError("The heavy impact did not produce recoil and a ground ripple");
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

static int feedback_smoke_test(Session *graze, Session *counter, Session *danger)
{
    reset_run(graze);
    Game *g = &graze->game;
    smoke_layout(g);
    float contact = game_player_radius(g) + game_boss_radius(g) + CHARGE_GRAZE * .5f;
    g->player.pos = (Vec2){0, .5f};
    g->player.energy = 55;
    g->boss.pos = (Vec2){1.3f, .5f - contact};
    g->boss.face = (Vec2){-1, 0};
    g->boss.drive = (Vec2){-BOSS_CHARGE_SPEED, 0};
    g->boss_mode = BOSS_DASH;
    g->boss_timer = g->boss.dash = .3f;
    effects_reset(&graze->effects, g);
    game_begin(g);
    for (int i = 0; i < 30 && g->hits == 0; ++i) simulation_step(graze);
    float recoil = graze->effects.pose[0].impact;
    if (g->player.impact.kind != IMPACT_GRAZE || graze->effects.next_ripple != 1 ||
        graze->effects.ripples[0].kind != IMPACT_GRAZE || recoil <= 0 || recoil >= .5f)
        return SDL_SetError("Expected a light graze (player %d, rival %d, ripples %u, recoil %.2f)",
            g->player.impact.kind, g->boss.impact.kind, graze->effects.next_ripple, recoil);

    reset_run(counter);
    g = &counter->game;
    smoke_layout(g);
    Vec2 rock = {0, 0};
    g->obstacles[2] = (Obstacle){.pos = rock, .radius = .60f};
    g->player.pos = (Vec2){rock.x - 1.45f, rock.y};
    g->boss.pos = (Vec2){rock.x - 3.55f, rock.y};
    g->player.energy = 28;
    g->boss_cooldown = 0;
    effects_reset(&counter->effects, g);
    game_begin(g);
    simulation_step(counter);
    for (int i = 0; i < 64 && g->boss_mode == BOSS_AIM && g->boss_timer > BOSS_AIM_LOCK; ++i)
        simulation_step(counter);
    if (g->boss_mode != BOSS_AIM || g->boss_timer > BOSS_AIM_LOCK || !game_charge_lethal(g))
        return SDL_SetError("The locked charge did not register as dangerous");
    *danger = *counter;
    for (int i = 0; i < 85 && (g->boss_mode == BOSS_AIM || g->boss_mode == BOSS_DASH); ++i) {
        counter->held[SDL_SCANCODE_W] = i < 39 ? KEY_UP : KEY_NONE;
        simulation_step(counter);
    }
    if (g->boss.impact.kind != IMPACT_COUNTER || counter->effects.next_ripple != 1 ||
        counter->effects.ripples[0].kind != IMPACT_COUNTER || g->boss.counter_window <= 0 || g->boss.stun <= 0)
        return SDL_SetError("The rock counter did not produce its impact, stun and opening");
    return 0;
}

static int king_smoke_test(Session *king, Session *combo, Session *victory)
{
    reset_run(king);
    Game *g = &king->game;
    smoke_layout(g);
    g->obstacles[0] = (Obstacle){.pos = {-1.2f, 0}, .radius = .60f, .tree = true};
    g->obstacles[2] = (Obstacle){.pos = {1.0f, 0}, .radius = .55f};
    g->player.pos = (Vec2){-3, 0};
    g->boss.pos = (Vec2){2.8f, 1.9f};
    g->boss.stun = 60;
    g->boss.energy = FULL_ENERGY;
    g->weight = GOAL_WEIGHT;
    begin_run(king);
    king->dash = true;
    for (int i = 0; i < 39; ++i) {
        simulation_step(king);
        view_step(king, GAME_STEP);
    }
    const SceneEffects *fx = &king->effects;
    if (!g->ascended || fx->ascension_remaining <= 0 || fx->broken_mask != 5 || fx->next_trail < 2 ||
        fx->next_ripple != 2 || fx->ripples[0].kind != IMPACT_BREAK || !fx->ripples[0].tree ||
        fx->ripples[1].kind != IMPACT_BREAK || fx->ripples[1].tree)
        return SDL_SetError("King dash did not animate evolution, the trail and both obstacle breaks");
    bool wood = false, stone = false;
    for (unsigned i = 0; i < DEBRIS_CAP; ++i) if (fx->debris[i].remaining > 0) {
        wood |= fx->debris[i].kind == WOOD;
        stone |= fx->debris[i].kind == STONE;
    }
    if (!wood || !stone) return SDL_SetError("Tree and rock did not produce distinct fragments");

    *combo = *king;
    g = &combo->game;
    g->player.pos = (Vec2){-.8f, 2.1f};
    g->boss.pos = (Vec2){.55f, 2.1f};
    g->player.drive = (Vec2){0};
    g->player.dash = 0;
    for (unsigned i = 1; i <= 3; ++i) {
        combo->follow_ups = 1;
        simulation_step(combo);
        fx = &combo->effects;
        const ImpactRipple *hit = &fx->ripples[(fx->next_ripple - 1) % RIPPLE_CAP];
        if (g->phase != GAME_RUNNING || hit->kind != IMPACT_DIVINE || hit->combo != i || g->combo_count != i)
            return SDL_SetError("King combo did not produce a distinct ripple for tap %u", i);
        for (int j = 0; j < 8; ++j) {
            simulation_step(combo);
            view_step(combo, GAME_STEP);
        }
    }
    *victory = *combo;
    g = &victory->game;
    g->player.pos = (Vec2){-.9f, 2.1f};
    g->boss.pos = (Vec2){.68f, 2.1f};
    g->boss.shove = (Vec2){0};
    victory->dash = true;
    for (int i = 0; i < 35 && g->phase == GAME_RUNNING; ++i) simulation_step(victory);
    if (g->phase != GAME_WON || g->end != END_RIVAL_EXHAUSTED || g->boss.energy != 0)
        return SDL_SetError("The king's finishing charge did not win by exhausting the rival");
    fx = &victory->effects;
    unsigned ripples = fx->next_ripple;
    float time = g->time;
    for (int i = 0; i < 58; ++i) {
        simulation_step(victory);
        view_step(victory, GAME_STEP);
    }
    if (victory->view.victory_time <= 0 || fx->next_ripple != ripples || g->time != time ||
        fx->ripples[(ripples - 1) % RIPPLE_CAP].remaining != 0)
        return SDL_SetError("Victory did not advance the celebration independently of the frozen result");
    return 0;
}

static int audio_smoke_test(void)
{
    const char *driver = SDL_getenv("SDL_AUDIODRIVER");
    if (!driver || strcmp(driver, "dummy") != 0) return 0;
    Session s = {.seed = 1, .audio = open_impact_audio()};
    if (!s.audio) return -1;
    reset_run(&s);
    const Impact test[] = {
        {.kind = IMPACT_GRAZE}, {.kind = IMPACT_COMBO, .combo = 1}, {.kind = IMPACT_HIT},
        {.kind = IMPACT_DIVINE, .combo = 2}, {.kind = IMPACT_COUNTER}, {.kind = IMPACT_DIVINE, .combo = 3}
    };
    Uint32 previous = 0;
    bool ok = true;
    for (unsigned i = 0; i < SDL_arraysize(test); ++i) {
        s.game.player.impact = test[i];
        s.game.player.impact.time = IMPACT_NOTICE_TIME;
        impact_sound(&s, false, false, 0);
        Uint32 bytes = SDL_GetQueuedAudioSize(s.audio);
        s.game.player.impact.time -= GAME_STEP;
        impact_sound(&s, false, false, 0);
        ok = ok && bytes > previous && SDL_GetQueuedAudioSize(s.audio) == bytes;
        SDL_ClearQueuedAudio(s.audio);
        previous = bytes;
    }
    impact_sound(&s, false, false, 1);
    Uint32 smash = SDL_GetQueuedAudioSize(s.audio);
    impact_sound(&s, false, false, 0);
    ok = ok && smash > 0 && SDL_GetQueuedAudioSize(s.audio) == smash;
    impact_sound(&s, true, false, 0);
    Uint32 evolution = SDL_GetQueuedAudioSize(s.audio);
    impact_sound(&s, false, true, 0);
    Uint32 victory = SDL_GetQueuedAudioSize(s.audio);
    SDL_CloseAudioDevice(s.audio);
    return ok && smash < evolution && evolution < victory ? 0 : SDL_SetError("Missing or repeated impact and victory audio");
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
    sample.phase = GAME_LOST;
    for (int end = END_EXHAUSTED; end <= END_RING_OUT; ++end) {
        sample.end = (GameEnd)end;
        sample.player.energy = end == END_EXHAUSTED ? 0 : 14;
        ui_draw(r, &sample, &s.view, false, SCENE_ZH);
        ui_draw(r, &sample, &s.view, false, SCENE_EN);
    }
    Session impact = {.seed = 1}, graze = {.seed = 1}, counter = {.seed = 1}, danger;
    Session king = {.seed = 1}, combo, victory;
    if (motion_smoke_test(&impact) != 0 || feedback_smoke_test(&graze, &counter, &danger) != 0 ||
        king_smoke_test(&king, &combo, &victory) != 0) {
        fprintf(stderr, "Scene motion feedback smoke test: %s\n", SDL_GetError());
        return 1;
    }
    if (audio_smoke_test() != 0) {
        fprintf(stderr, "Impact audio smoke test: %s\n", SDL_GetError());
        return 1;
    }
    const Session *feedback[] = {&graze, &impact, &danger, &counter, &king, &combo, &victory};
    const SceneLanguage languages[] = {SCENE_EN, SCENE_ZH};
    sample = counter.game;
    sample.player.counter_window = sample.boss.counter_window;
    sample.boss.counter_window = 0;
    sample.player.impact = sample.boss.impact;
    sample.player.impact.tree = true;
    sample.boss.impact = (Impact){0};
    SceneView settled = victory.view;
    settled.victory_time = SCENE_VICTORY_TIME;
    for (unsigned i = 0; i < SDL_arraysize(languages); ++i) {
        for (unsigned j = 0; j < SDL_arraysize(feedback); ++j) {
            const Session *scene = feedback[j];
            scene_draw(r, ground, &scene->game, &scene->effects, &scene->view, false, languages[i]);
        }
        ui_draw(r, &victory.game, &settled, false, languages[i]);
        ui_draw(r, &sample, &counter.view, false, languages[i]);
    }
    const Session *shot = !capture || strcmp(capture_mode, "impact") == 0 ? &impact :
        strcmp(capture_mode, "graze") == 0 ? &graze : strcmp(capture_mode, "danger") == 0 ? &danger :
        strcmp(capture_mode, "counter") == 0 ? &counter : strcmp(capture_mode, "menu") == 0 ? &menu :
        strcmp(capture_mode, "intro") == 0 ? &intro : strcmp(capture_mode, "king") == 0 ? &king :
        strcmp(capture_mode, "combo") == 0 ? &combo : strcmp(capture_mode, "victory") == 0 ? &victory : &s;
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
    Session s = {.language = SCENE_ZH, .seed = (uint32_t)SDL_GetPerformanceCounter(), .audio = open_impact_audio()};
    reset_run(&s);
    if (s.audio) SDL_PauseAudioDevice(s.audio, 0);
    int result = 0;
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
        if ((s.game.phase == GAME_RUNNING ||
            (s.game.phase == GAME_WON && s.view.victory_time < SCENE_VICTORY_TIME)) && !s.paused) {
            accumulator += dt;
            while (accumulator >= GAME_STEP) {
                simulation_step(&s);
                accumulator -= GAME_STEP;
            }
        } else accumulator = 0.0;
        if (!begin_frame(renderer, frame)) { result = 1; break; }
        scene_draw(renderer, ground, &s.game, &s.effects, &s.view, s.paused, s.language);
        present_frame(renderer, frame);
        if (!vsync) {
            double frame_time = (double)(SDL_GetPerformanceCounter() - now) / frequency;
            if (frame_time < 0.015) SDL_Delay((Uint32)((0.016 - frame_time) * 1000.0));
        }
    }
    if (s.audio) SDL_CloseAudioDevice(s.audio);
    return result;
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
