#include <SDL.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <wchar.h>
#else
#include <sys/stat.h>
#endif

#include "view/ui.h"

typedef enum { KEY_NONE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_DASH, KEY_FOLLOW_UP } Control;
typedef enum { INPUT_SYSTEM, INPUT_KEYBOARD, INPUT_XBOX, INPUT_MOUSE } InputSource;
enum { FOLLOW_QUEUE_SIZE = 8, LOG_PATH_CAP = 4096, LOG_FLUSH_MS = 2000 };

typedef struct {
    FILE *file;
    uint64_t tick, flush_at;
    unsigned match, move_sources;
    Vec2 move;
    bool dirty;
} RunLog;

typedef struct {
    Game game;
    SceneEffects effects;
    SceneView view;
    Control held[SDL_NUM_SCANCODES];
    SceneLanguage language;
    uint32_t seed, pause_rng;
    SDL_AudioDeviceID audio;
    RunLog log;
    InputSource dash_source, combo_source, follow_sources[FOLLOW_QUEUE_SIZE];
    unsigned follow_ups;
    SDL_GameController *controller;
    SDL_JoystickID controller_id;
    Uint32 controller_buttons;
    int stick_x, stick_y;
    bool quit, paused, dash, ascend_requested;
} Session;

static const char *input_name(InputSource source)
{
    static const char *names[] = {"system", "keyboard", "xbox", "mouse"};
    return names[source];
}

static const char *json_bool(bool value) { return value ? "true" : "false"; }

static void log_close(Session *s, bool failed)
{
    if (!s->log.file) return;
    if (fclose(s->log.file) != 0 || failed)
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Run log write failed; logging disabled.");
    s->log.file = NULL;
    s->game.trace = NULL;
    s->game.trace_context = NULL;
}

static void log_flush(Session *s)
{
    if (!s->log.file || !s->log.dirty) return;
    if (fflush(s->log.file) != 0) log_close(s, true);
    s->log.dirty = false;
    s->log.flush_at = SDL_GetTicks64() + LOG_FLUSH_MS;
}

static void log_event(Session *s, const char *event, const char *fields, ...) SDL_PRINTF_VARARG_FUNC(3);

static void log_event(Session *s, const char *event, const char *fields, ...)
{
    FILE *file = s->log.file;
    if (!file) return;
    bool in_match = s->game.phase != GAME_READY;
    bool ok = fprintf(file, "{\"event\":\"%s\",\"match\":%u,\"tick\":%" PRIu64, event,
        in_match ? s->log.match : 0u, in_match ? s->log.tick : UINT64_C(0)) >= 0;
    if (ok && fields) {
        va_list args;
        va_start(args, fields);
        ok = fputc(',', file) != EOF && vfprintf(file, fields, args) >= 0;
        va_end(args);
    }
    if (!ok || fputs("}\n", file) == EOF) log_close(s, true);
    else s->log.dirty = true;
}

static bool log_directory(char path[LOG_PATH_CAP])
{
    char *base = SDL_GetBasePath();
    if (!base) return false;
    size_t length = strlen(base), root = length;
    bool ok = length < LOG_PATH_CAP - 32;
    if (ok) {
        for (size_t n = length; n > 0; --n) {
            if (base[n - 1] != '/' && base[n - 1] != '\\') continue;
            snprintf(path, LOG_PATH_CAP, "%.*ssrc/game/game.c", (int)n, base);
            SDL_RWops *probe = SDL_RWFromFile(path, "rb");
            if (!probe) continue;
            SDL_RWclose(probe);
            root = n;
            break;
        }
        snprintf(path, LOG_PATH_CAP, "%.*slog", (int)root, base);
    }
    SDL_free(base);
    return ok;
}

static int make_log_directory(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", path, strlen(path) + 1);
    if (!wide) { errno = EINVAL; return -1; }
    int result = _wmkdir(wide), error = errno;
    SDL_free(wide);
    errno = error;
    return result;
#else
    return mkdir(path, 0700);
#endif
}

static FILE *create_log_file(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", path, strlen(path) + 1);
    if (!wide) { errno = EINVAL; return NULL; }
    FILE *file = _wfopen(wide, L"wbx");
    int error = errno;
    SDL_free(wide);
    errno = error;
    return file;
#else
    return fopen(path, "wbx");
#endif
}

static bool log_open(Session *s, const char *dir, const char *prefix, char path[LOG_PATH_CAP])
{
    if (!dir[0]) return false;
    char last = dir[strlen(dir) - 1];
    const char *sep = last == '/' || last == '\\' ? "" : "/";
    time_t now = time(NULL);
    const struct tm *utc = gmtime(&now);
    char stamp[24] = "unknown-time";
    if (utc) strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", utc);
    uint32_t nonce = (uint32_t)SDL_GetPerformanceCounter();
    for (unsigned i = 0; i < 16; ++i) {
        int count = snprintf(path, LOG_PATH_CAP, "%s%s%s-%s-%08" PRIx32 "-%02u.jsonl", dir, sep, prefix, stamp, nonce, i);
        if (count < 0 || count >= LOG_PATH_CAP) break;
        s->log.file = create_log_file(path);
        if (s->log.file || errno != EEXIST) break;
    }
    if (!s->log.file) return false;
    setvbuf(s->log.file, NULL, _IOFBF, 16384);
    log_event(s, "session_start", "\"schema\":3,\"tick_hz\":%d,\"dash_cost\":%.4f,\"dash_min_energy\":%.4f,"
        "\"dash_cooldown_s\":%.4f,\"energy_per_jin\":%.4f,\"digest_jin_per_s\":%.4f,\"outer_loss_jin_per_s\":%.4f,"
        "\"overtime_start_s\":%.4f,\"overtime_drain_per_s\":%.4f,\"rage_duration_s\":%.4f,\"tree_apple_regrow_s\":%.4f,"
        "\"opening_first_bonus\":%.4f,\"opening_tap_cooldown_s\":%.4f,\"rage_mobility\":%.4f",
        GAME_HZ, DASH_COST, UNSAFE_ENERGY, DASH_COOLDOWN, ENERGY_PER_JIN, DIGEST_RATE, OUTER_WEIGHT_LOSS,
        OVERTIME_START, OVERTIME_DRAIN, BOSS_RAGE_TIME, TREE_APPLE_REGROW,
        OPENING_FIRST_BONUS, OPENING_TAP_COOLDOWN, BOSS_RAGE_MOBILITY);
    log_flush(s);
    return s->log.file != NULL;
}

static bool log_session_start(Session *s, const char *prefix, char path[LOG_PATH_CAP])
{
    char dir[LOG_PATH_CAP] = {0};
    if (log_directory(dir) && (make_log_directory(dir) == 0 || errno == EEXIST) && log_open(s, dir, prefix, path))
        return true;
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not open a run log in %s; playing without logging.",
        dir[0] ? dir : "log/");
    return false;
}

static const char *trace_result(TraceResult result)
{
    static const char *names[] = {"accepted", "stunned", "already_dashing", "not_enough_stamina", "unsafe_stamina",
        "blocked", "no_opening", "out_of_range", "interrupted", "cooldown"};
    return (unsigned)result < SDL_arraysize(names) ? names[result] : "unknown";
}

static const char *impact_name(ImpactKind kind)
{
    static const char *names[] = {"none", "graze", "direct", "wall", "stagger", "combo", "royal", "break", [IMPACT_MELEE] = "melee"};
    return (unsigned)kind < SDL_arraysize(names) && names[kind] ? names[kind] : "unknown";
}

static void log_game_trace(void *context, const GameTrace *e)
{
    Session *s = context;
    const Game *g = &s->game;
    const Pig *pig = e->rival ? &g->boss : &g->player;
    const char *actor = e->rival ? "rival" : "player";
    float weight = e->rival ? g->boss_weight : g->weight;
    switch (e->kind) {
    case TRACE_DASH_AIM:
        log_event(s, "dash_aim", "\"actor\":\"%s\",\"distance\":%.4f,\"energy\":%.4f,\"aim_offset_rad\":%.4f",
            actor, e->aim_distance, pig->energy, g->boss_aim_offset);
        break;
    case TRACE_DASH:
        log_event(s, "dash", "\"actor\":\"%s\",\"source\":\"%s\",\"result\":\"%s\",\"energy_cost\":%.4f,"
            "\"energy_after\":%.4f,\"max_energy\":%.4f,\"cooldown_s\":%.4f,\"weight\":%.4f,\"royal\":%s",
            actor, e->rival ? "ai" : input_name(s->dash_source), trace_result(e->dash.result), e->dash.cost, e->dash.energy,
            game_max_energy(weight), pig->dash_cooldown, weight, json_bool(!e->rival && g->ascended));
        break;
    case TRACE_HIT: {
        const Impact *hit = &e->hit.impact;
        const Pig *attacker = e->rival ? &g->player : &g->boss;
        float dash_cost = hit->kind == IMPACT_HIT || hit->kind == IMPACT_GRAZE ? attacker->dash_spent : 0;
        log_event(s, "hit", "\"attacker\":\"%s\",\"target\":\"%s\",\"kind\":\"%s\",\"clash\":%s,\"combo\":%u,\"source\":\"%s\","
            "\"dash_cost\":%.4f,\"energy_requested\":%.4f,\"energy_loss\":%.4f,\"energy_after\":%.4f,\"pending_loss\":%.4f,"
            "\"attacker_weight\":%.4f,\"target_weight\":%.4f,\"strength\":%.4f,\"x\":%.4f,\"y\":%.4f",
            e->rival ? "player" : "rival", actor, impact_name(hit->kind), json_bool(e->hit.clash), hit->combo,
            hit->kind == IMPACT_MELEE ? "ai" : hit->combo ? input_name(s->combo_source) : "simulation", dash_cost, e->hit.requested, hit->energy_loss,
            pig->energy, e->hit.pending_loss, e->rival ? g->weight : g->boss_weight, weight, e->hit.strength, hit->pos.x, hit->pos.y);
        break;
    }
    case TRACE_TERRAIN:
        log_event(s, "terrain", "\"actor\":\"%s\",\"kind\":\"%s\",\"slot\":%d,\"obstacle\":\"%s\",\"speed\":%.4f,"
            "\"weight_loss\":%.4f,\"weight_after\":%.4f,\"pending_loss\":%.4f,\"opening_s\":%.4f",
            actor, impact_name(e->terrain.kind), e->terrain.slot, g->obstacles[e->terrain.slot].tree ? "tree" : "rock",
            e->terrain.speed, e->terrain.weight_loss, weight, e->terrain.pending_loss, e->terrain.opening);
        break;
    case TRACE_MEAL: {
        static const char *food[] = {"berry", "apple", "acorn"};
        log_event(s, "meal", "\"actor\":\"%s\",\"slot\":%d,\"food\":\"%s\",\"energy_gain\":%.4f,\"pending_gain\":%.4f",
            actor, e->meal.slot, food[e->meal.kind], e->meal.energy_gain, e->meal.pending_gain);
        break;
    }
    case TRACE_COMBO_REJECTED:
        log_event(s, "combo_rejected", "\"source\":\"%s\",\"reason\":\"%s\"", input_name(s->combo_source),
            trace_result(e->combo_rejection));
        break;
    case TRACE_ASCENDED:
        log_event(s, "ascended", "\"trigger\":\"%s\",\"weight\":%.4f,\"energy\":%.4f",
            s->ascend_requested ? "shortcut" : "growth", weight, pig->energy);
        break;
    }
}

static void log_state(Session *s)
{
    const Game *g = &s->game;
    static const char *modes[] = {"forage", "press", "aim", "dash", "recover", "eat", "challenge", "pivot", [BOSS_MELEE_WINDUP] = "melee_windup"};
    const char *mode = (unsigned)g->boss_mode < SDL_arraysize(modes) && modes[g->boss_mode] ? modes[g->boss_mode] : "unknown";
    log_event(s, "state", "\"player\":{\"energy\":%.4f,\"max_energy\":%.4f,\"weight\":%.4f,\"pending\":%.4f,\"x\":%.4f,\"y\":%.4f,\"opening_s\":%.4f},"
        "\"rival\":{\"energy\":%.4f,\"max_energy\":%.4f,\"weight\":%.4f,\"pending\":%.4f,\"x\":%.4f,\"y\":%.4f,\"opening_s\":%.4f,\"mode\":\"%s\",\"rage_left_s\":%.4f,\"melee_swing\":%u},"
        "\"follow_up\":\"%s\",\"opening_hits\":%u,\"royal\":%s,\"combo\":%u,\"overtime\":%s", g->player.energy, game_max_energy(g->weight), g->weight, g->pending,
        g->player.pos.x, g->player.pos.y, g->player.counter_window, g->boss.energy, game_max_energy(g->boss_weight),
        g->boss_weight, g->boss_pending, g->boss.pos.x, g->boss.pos.y, g->boss.counter_window, mode, g->boss_rage_left,
        g->boss_mode == BOSS_MELEE_WINDUP ? (unsigned)g->boss_melee_swing : 0u,
        trace_result(game_follow_up_status(g)), g->opening_hits, json_bool(g->ascended), g->combo_count, json_bool(g->time >= OVERTIME_START));
}

static void log_match_end(Session *s, const char *reason)
{
    if (!s->log.file) return;
    const Game *g = &s->game;
    log_state(s);
    log_event(s, "match_end", "\"outcome\":\"%s\",\"reason\":\"%s\",\"meals\":%d,\"hits_taken\":%d",
        g->phase == GAME_WON ? "won" : g->phase == GAME_LOST ? "lost" : "abandoned", reason, g->meals, g->hits);
    log_flush(s);
}

static void log_move(Session *s, Vec2 move, unsigned sources)
{
    static const char *names[] = {"none", "keyboard", "xbox", "mixed"};
    if (move.x == s->log.move.x && move.y == s->log.move.y && sources == s->log.move_sources) return;
    s->log.move = move;
    s->log.move_sources = sources;
    log_event(s, "move", "\"source\":\"%s\",\"x\":%d,\"y\":%d", names[sources], (int)move.x, (int)move.y);
}

static void log_action(Session *s, const char *action, InputSource source, const char *result)
{
    log_event(s, "action", "\"action\":\"%s\",\"source\":\"%s\",\"result\":\"%s\"", action, input_name(source), result);
}

enum { IMPACT_AUDIO_RATE = 24000, AUDIO_ASCEND = IMPACT_MELEE + 1, AUDIO_WIN, AUDIO_CLIP_SAMPLES = 18000 };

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
        [IMPACT_MELEE] = {4, .13f, 130, .35f, .42f},
        [IMPACT_BREAK] = {6, .25f, 160, .44f, .69f}, [AUDIO_ASCEND] = {8, .54f, 196, .44f, .20f},
        [AUDIO_WIN] = {9, .74f, 392, .49f, .07f}
    };
    const Impact *hit = &s->game.player.impact, *rival = &s->game.boss.impact;
    int kind = hit->time == IMPACT_NOTICE_TIME ? hit->kind : IMPACT_NONE;
    if (rival->time == IMPACT_NOTICE_TIME &&
        (sound[rival->kind].priority > sound[kind].priority || rival->opening_hit > 0)) {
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
    unsigned opening_hit = (kind == IMPACT_COMBO || kind == IMPACT_HIT) && hit == rival ? hit->opening_hit : 0;
    bool finisher = opening_hit == OPENING_HIT_LIMIT || (combo && kind == IMPACT_DIVINE && hit->combo % 3 == 0);
    float freq = sound[kind].frequency;
    if (opening_hit) freq *= 1 + .10f * (opening_hit - 1);
    else if (combo) freq *= 1 + .19f * SDL_min(hit->combo - 1, 5u);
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
        else if (combo || opening_hit) {
            tone = .61f * tone + .39f * sinf(tau * freq * 2.02f * t);
            if (opening_hit >= 5) tone = .78f * tone + .22f * sinf(tau * freq * 1.5f * t);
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

static void set_prompt(Session *s, InputSource source)
{
    SceneInput next = source == INPUT_XBOX ? SCENE_XBOX : SCENE_KEYBOARD_MOUSE;
    if (s->view.input == next) return;
    s->view.input = next;
    log_event(s, "prompt", "\"mode\":\"%s\",\"source\":\"%s\"", next == SCENE_XBOX ? "xbox" : "keyboard_mouse", input_name(source));
}

static void reset_run(Session *s)
{
    game_reset(&s->game, s->seed);
    if (s->log.file) {
        s->game.trace = log_game_trace;
        s->game.trace_context = s;
    }
    s->log.tick = 0;
    s->log.move = (Vec2){0};
    s->log.move_sources = 0;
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
    if (s->log.file) {
        ++s->log.match;
        log_event(s, "match_start", "\"seed\":%" PRIu32 ",\"language\":\"%s\"", s->seed, s->language == SCENE_ZH ? "zh" : "en");
        log_state(s);
    }
}

static void next_menu(Session *s)
{
    ++s->seed;
    reset_run(s);
}

static void new_run(Session *s)
{
    if (s->game.phase == GAME_RUNNING) log_match_end(s, "restart");
    next_menu(s);
    begin_run(s);
}

static void start_from(Session *s, InputSource source)
{
    log_action(s, "start", source, "applied");
    begin_run(s);
}

static void restart_from(Session *s, InputSource source)
{
    log_action(s, "restart", source, "applied");
    new_run(s);
}

static void toggle_language(Session *s, InputSource source)
{
    if (s->game.phase != GAME_READY) return;
    set_prompt(s, source);
    s->language = s->language == SCENE_ZH ? SCENE_EN : SCENE_ZH;
    log_event(s, "language", "\"source\":\"%s\",\"language\":\"%s\"", input_name(source), s->language == SCENE_ZH ? "zh" : "en");
}

static void set_paused(Session *s, bool paused, InputSource source)
{
    if (s->game.phase != GAME_RUNNING || s->paused == paused) return;
    s->paused = paused;
    s->dash = s->ascend_requested = false;
    s->follow_ups = 0;
    if (paused) {
        /* Cosmetic stream only. Skip the last rule, even across match restarts. */
        bool first = s->pause_rng == 0;
        uint32_t x = first ? (s->seed ? s->seed : 1u) : s->pause_rng;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        s->pause_rng = x;
        unsigned n = ui_pause_rule_count();
        unsigned pick = x % (first ? n : n - 1);
        s->view.pause_rule = pick + (!first && pick >= s->view.pause_rule);
        s->view.intro_remaining = 0;
        if (s->audio) SDL_ClearQueuedAudio(s->audio);
    }
    log_action(s, paused ? "pause" : "resume", source, "applied");
}

static void request_dash(Session *s, InputSource source)
{
    log_action(s, "dash", source, s->dash ? "coalesced" : "queued");
    if (s->dash) return;
    s->dash = true;
    s->dash_source = source;
}

static void request_combo(Session *s, InputSource source)
{
    if (s->game.phase != GAME_RUNNING) return;
    const char *result = "queued";
    if (s->paused) result = "paused";
    else if (!game_follow_up_unlocked(&s->game)) result = "no_opening";
    else if (s->follow_ups >= FOLLOW_QUEUE_SIZE) result = "queue_full";
    else s->follow_sources[s->follow_ups++] = source;
    log_action(s, "combo", source, result);
}

static void confirm_from(Session *s, InputSource source)
{
    if (s->game.phase == GAME_READY) start_from(s, source);
    else if (s->game.phase == GAME_LOST ||
        (s->game.phase == GAME_WON && s->view.victory_time >= SCENE_VICTORY_TIME)) {
        log_action(s, "return_to_menu", source, "applied");
        next_menu(s);
    } else if (s->game.phase == GAME_RUNNING) {
        if (s->paused) set_paused(s, false, source);
        else if (source == INPUT_XBOX) request_dash(s, source);
        else request_combo(s, source);
    }
}

static void clear_controller_state(Session *s)
{
    s->controller_buttons = 0;
    s->stick_x = s->stick_y = 0;
}

static void close_controller(Session *s)
{
    if (s->controller) SDL_GameControllerClose(s->controller);
    s->controller = NULL;
    s->controller_id = -1;
    clear_controller_state(s);
}

static void open_controller(Session *s, int index)
{
    if (s->controller || !SDL_IsGameController(index)) return;
    SDL_GameController *controller = SDL_GameControllerOpen(index);
    if (!controller) return;
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(controller);
    SDL_JoystickID id = joystick ? SDL_JoystickInstanceID(joystick) : -1;
    if (id < 0) {
        SDL_GameControllerClose(controller);
        return;
    }
    s->controller = controller;
    s->controller_id = id;
    log_event(s, "controller", "\"connected\":true");
}

static void find_controller(Session *s)
{
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count && !s->controller; ++i) open_controller(s, i);
}

static void controller_device_event(Session *s, const SDL_ControllerDeviceEvent *device)
{
    if (device->type == SDL_CONTROLLERDEVICEADDED) open_controller(s, device->which);
    else if (s->controller && device->which == s->controller_id) {
        close_controller(s);
        log_event(s, "controller", "\"connected\":false");
        if (s->view.input == SCENE_XBOX) set_prompt(s, INPUT_SYSTEM);
        find_controller(s);
    }
}

static bool controller_button_held(const Session *s, SDL_GameControllerButton button)
{
    return (s->controller_buttons & (UINT32_C(1) << button)) != 0;
}

static void controller_button_event(Session *s, const SDL_ControllerButtonEvent *button)
{
    if (!s->controller || button->which != s->controller_id || button->button >= SDL_CONTROLLER_BUTTON_MAX) return;
    Uint32 bit = UINT32_C(1) << button->button;
    if (button->state != SDL_PRESSED) {
        s->controller_buttons &= ~bit;
        return;
    }
    if (s->controller_buttons & bit) return;
    s->controller_buttons |= bit;
    switch (button->button) {
    case SDL_CONTROLLER_BUTTON_A: set_prompt(s, INPUT_XBOX); confirm_from(s, INPUT_XBOX); break;
    case SDL_CONTROLLER_BUTTON_X: set_prompt(s, INPUT_XBOX); request_combo(s, INPUT_XBOX); break;
    case SDL_CONTROLLER_BUTTON_START: set_prompt(s, INPUT_XBOX); set_paused(s, !s->paused, INPUT_XBOX); break;
    case SDL_CONTROLLER_BUTTON_Y: toggle_language(s, INPUT_XBOX); break;
    case SDL_CONTROLLER_BUTTON_BACK: set_prompt(s, INPUT_XBOX); restart_from(s, INPUT_XBOX); break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        set_prompt(s, INPUT_XBOX);
        break;
    default: break;
    }
}

static void controller_axis_event(Session *s, const SDL_ControllerAxisEvent *axis)
{
    if (!s->controller || axis->which != s->controller_id) return;
    int *direction = axis->axis == SDL_CONTROLLER_AXIS_LEFTX ? &s->stick_x :
        axis->axis == SDL_CONTROLLER_AXIS_LEFTY ? &s->stick_y : NULL;
    if (!direction) return;
    const int engage = 8192, release = 6144;
    int next = axis->value > engage || (*direction > 0 && axis->value > release) ? 1 :
        axis->value < -engage || (*direction < 0 && axis->value < -release) ? -1 : 0;
    if (next != 0 && next != *direction) set_prompt(s, INPUT_XBOX);
    *direction = next;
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
    if (event->type == SDL_CONTROLLERDEVICEADDED || event->type == SDL_CONTROLLERDEVICEREMOVED) {
        controller_device_event(s, &event->cdevice);
        return;
    }
    if (event->type == SDL_CONTROLLERBUTTONDOWN || event->type == SDL_CONTROLLERBUTTONUP) {
        controller_button_event(s, &event->cbutton);
        return;
    }
    if (event->type == SDL_CONTROLLERAXISMOTION) {
        controller_axis_event(s, &event->caxis);
        return;
    }
    if (event->type == SDL_QUIT) s->quit = true;
    if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
        memset(s->held, 0, sizeof s->held);
        clear_controller_state(s);
        s->dash = s->ascend_requested = false;
        s->follow_ups = 0;
        set_paused(s, true, INPUT_SYSTEM);
    }
    if (event->type == SDL_MOUSEBUTTONDOWN && event->button.button == SDL_BUTTON_LEFT) {
        set_prompt(s, INPUT_MOUSE);
        if (s->game.phase == GAME_READY) start_from(s, INPUT_MOUSE);
    }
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
        toggle_language(s, INPUT_KEYBOARD);
        return;
    }
    if (scan == SDL_SCANCODE_ESCAPE || key == SDLK_ESCAPE) {
        set_prompt(s, INPUT_KEYBOARD);
        if (s->game.phase != GAME_RUNNING) s->quit = true;
        else if (s->paused) {
            log_action(s, "return_to_menu", INPUT_KEYBOARD, "applied");
            next_menu(s);
        } else set_paused(s, true, INPUT_KEYBOARD);
        return;
    }
    if (scan == SDL_SCANCODE_R || key == SDLK_r) {
        set_prompt(s, INPUT_KEYBOARD);
        restart_from(s, INPUT_KEYBOARD);
        return;
    }
    if (scan == SDL_SCANCODE_F9 || key == SDLK_F9) {
        if (s->game.phase == GAME_READY) {
            set_prompt(s, INPUT_KEYBOARD);
            start_from(s, INPUT_KEYBOARD);
        }
        if (s->game.phase == GAME_RUNNING && !s->paused && !s->game.ascended) {
            set_prompt(s, INPUT_KEYBOARD);
            s->ascend_requested = true;
        }
        return;
    }
    if (scan == SDL_SCANCODE_RETURN || scan == SDL_SCANCODE_KP_ENTER || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (valid_slot) {
            if (s->held[slot] == KEY_FOLLOW_UP) return;
            s->held[slot] = KEY_FOLLOW_UP;
        }
        set_prompt(s, INPUT_KEYBOARD);
        confirm_from(s, INPUT_KEYBOARD);
        return;
    }
    Control control = movement_control(scan, key);
    if (control == KEY_NONE || (valid_slot && s->held[slot] == control)) return;
    if (valid_slot) s->held[slot] = control;
    if (control >= KEY_UP && control <= KEY_RIGHT) {
        set_prompt(s, INPUT_KEYBOARD);
        if (s->game.phase == GAME_READY) start_from(s, INPUT_KEYBOARD);
    } else if (control == KEY_DASH && s->game.phase == GAME_RUNNING && !s->paused) {
        set_prompt(s, INPUT_KEYBOARD);
        request_dash(s, INPUT_KEYBOARD);
    }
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
    bool keyboard_move = controls[KEY_UP] || controls[KEY_DOWN] || controls[KEY_LEFT] || controls[KEY_RIGHT];
    bool up = s->stick_y < 0 || controller_button_held(s, SDL_CONTROLLER_BUTTON_DPAD_UP);
    bool down = s->stick_y > 0 || controller_button_held(s, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    bool left = s->stick_x < 0 || controller_button_held(s, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    bool right = s->stick_x > 0 || controller_button_held(s, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    bool controller_move = up || down || left || right;
    controls[KEY_UP] = controls[KEY_UP] || up;
    controls[KEY_DOWN] = controls[KEY_DOWN] || down;
    controls[KEY_LEFT] = controls[KEY_LEFT] || left;
    controls[KEY_RIGHT] = controls[KEY_RIGHT] || right;
    Vec2 move = {(float)(controls[KEY_RIGHT] - controls[KEY_LEFT]), (float)(controls[KEY_DOWN] - controls[KEY_UP])};
    if (s->log.file) {
        ++s->log.tick;
        log_move(s, move, (keyboard_move ? 1u : 0u) | (controller_move ? 2u : 0u));
        if (s->ascend_requested) log_event(s, "ascend_request", "\"source\":\"keyboard\"");
    }
    bool evolved = s->game.ascended, was_overtime = s->game.time >= OVERTIME_START;
    bool was_raging = s->game.boss_rage_left > 0;
    unsigned previous_swing = s->game.boss_mode == BOSS_MELEE_WINDUP ? s->game.boss_melee_swing : 0;
    unsigned broken = s->effects.broken_mask;
    bool follow_up = s->follow_ups > 0;
    if (follow_up) {
        s->combo_source = s->follow_sources[0];
        --s->follow_ups;
        memmove(s->follow_sources, s->follow_sources + 1, s->follow_ups * sizeof s->follow_sources[0]);
    }
    if (s->ascend_requested) s->game.weight = GOAL_WEIGHT;
    game_step(&s->game, (GameInput){.move = move, .dash = s->dash, .follow_up = follow_up});
    if (!game_follow_up_unlocked(&s->game) && s->follow_ups) {
        log_event(s, "combo_discarded", "\"count\":%u", s->follow_ups);
        s->follow_ups = 0;
    }
    effects_step(&s->effects, &s->game);
    evolved = !evolved && s->game.ascended;
    bool won = s->game.phase == GAME_WON;
    if (s->log.file) {
        if (s->game.boss_mode == BOSS_MELEE_WINDUP && s->game.boss_melee_swing != previous_swing)
            log_event(s, "melee_windup", "\"swing\":%u,\"windup_s\":%.4f,\"face_x\":%.4f,\"face_y\":%.4f,\"reach\":%.4f",
                (unsigned)s->game.boss_melee_swing, s->game.boss_timer, s->game.boss.face.x, s->game.boss.face.y,
                game_boss_melee_reach(&s->game));
        if (was_raging != (s->game.boss_rage_left > 0))
            log_event(s, was_raging ? "rage_end" : "rage_start", "\"rage_left_s\":%.4f", s->game.boss_rage_left);
        if (!was_overtime && s->game.time >= OVERTIME_START) log_event(s, "overtime_start", NULL);
        if (s->game.phase != GAME_RUNNING) {
            static const char *reasons[] = {"none", "player_exhausted", "ring_out", "rival_exhausted"};
            log_match_end(s, reasons[s->game.end]);
        } else if (evolved || s->log.tick % GAME_HZ == 0) log_state(s);
    }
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

static bool push_controller_button(SDL_JoystickID id, Uint32 type, SDL_GameControllerButton button)
{
    SDL_Event event = {.cbutton = {
        .type = type, .which = id, .button = (Uint8)button,
        .state = type == SDL_CONTROLLERBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED
    }};
    return SDL_PushEvent(&event) == 1;
}

static bool tap_controller(const Session *s, SDL_GameControllerButton button)
{
    return push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONDOWN, button) &&
        push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONUP, button);
}

static bool virtual_axis(Session *s, Sint16 value)
{
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(s->controller);
    if (!joystick || SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_LEFTX, value) != 0) return false;
    SDL_GameControllerUpdate();
    poll_events(s);
    return true;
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
            s.game.weight != GOAL_WEIGHT || s.game.player.energy != game_max_energy(GOAL_WEIGHT) || s.game.player.stun != 0 ||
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

static bool language_keys_ignored(Session *s)
{
    SceneLanguage before = s->language;
    s->view.input = SCENE_XBOX;
    if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_F2, SDLK_F2) || !push_key(SDL_KEYUP, SDL_SCANCODE_F2, SDLK_F2)) return false;
    poll_events(s);
    if (s->language != before || s->view.input != SCENE_XBOX) return false;
    s->view.input = SCENE_KEYBOARD_MOUSE;
    if (!tap_controller(s, SDL_CONTROLLER_BUTTON_Y)) return false;
    poll_events(s);
    return s->language == before && s->view.input == SCENE_KEYBOARD_MOUSE;
}

static bool controller_smoke_controls(Session *s)
{
    if (!s->controller || s->view.input != SCENE_KEYBOARD_MOUSE) return false;
    if (!push_controller_button(-1, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_A) ||
        !tap_controller(s, SDL_CONTROLLER_BUTTON_B) || !virtual_axis(s, 4000) ||
        s->view.input != SCENE_KEYBOARD_MOUSE || s->game.phase != GAME_READY || s->stick_x != 0)
        return SDL_SetError("Inactive devices, unmapped buttons or stick drift switched prompts") == 0;
    if (!virtual_axis(s, -16000) || s->view.input != SCENE_XBOX || s->game.phase != GAME_READY || s->stick_x != -1)
        return SDL_SetError("A virtual stick did not switch the menu to Xbox prompts") == 0;

    if (!push_key(SDL_KEYDOWN, SDL_SCANCODE_F2, SDLK_F2) || !virtual_axis(s, -7900) ||
        s->view.input != SCENE_KEYBOARD_MOUSE || s->stick_x != -1 || s->language != SCENE_EN ||
        !virtual_axis(s, -9500) || s->view.input != SCENE_KEYBOARD_MOUSE ||
        !virtual_axis(s, 0) || s->stick_x != 0 || s->view.input != SCENE_KEYBOARD_MOUSE)
        return SDL_SetError("Held stick reclaimed Xbox prompts after keyboard input") == 0;
    if (!push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_Y) ||
        !push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_Y) ||
        !push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONUP, SDL_CONTROLLER_BUTTON_Y)) return false;
    poll_events(s);
    if (s->language != SCENE_ZH || s->view.input != SCENE_XBOX || s->game.phase != GAME_READY) return false;
    if (!virtual_axis(s, 16000) || s->view.input != SCENE_XBOX || !virtual_axis(s, 0)) return false;
    smoke_motion_lane(&s->game);
    if (!tap_controller(s, SDL_CONTROLLER_BUTTON_A)) return false;
    poll_events(s);
    if (s->game.phase != GAME_RUNNING || s->view.input != SCENE_XBOX) return false;

    SDL_Event click = {.button = {.type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT}};
    if (SDL_PushEvent(&click) != 1) return false;
    poll_events(s);
    if (s->view.input != SCENE_KEYBOARD_MOUSE) return false;
    if (!push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_DPAD_UP)) return false;
    poll_events(s);
    for (int i = 0; i < 16; ++i) simulation_step(s);
    if (s->view.input != SCENE_XBOX || s->game.player.drive.y >= -.5f) return false;
    if (!push_controller_button(s->controller_id, SDL_CONTROLLERBUTTONUP, SDL_CONTROLLER_BUTTON_DPAD_UP) ||
        !tap_controller(s, SDL_CONTROLLER_BUTTON_A)) return false;
    poll_events(s);
    simulation_step(s);
    if (s->game.player.dash <= 0) return false;

    s->game.player.pos = (Vec2){0, 0};
    s->game.player.drive = (Vec2){0};
    s->game.player.dash = 0;
    s->game.boss.pos = (Vec2){1.3f, 0};
    s->game.boss.stun = 10;
    s->game.boss.counter_window = TERRAIN_OPENING_TIME;
    float energy = s->game.boss.energy;
    if (!tap_controller(s, SDL_CONTROLLER_BUTTON_X)) return false;
    poll_events(s);
    simulation_step(s);
    if (s->game.combo_count != 1 || s->game.boss.impact.kind != IMPACT_COMBO ||
        s->game.boss.impact.energy_loss <= 0 || energy - s->game.boss.energy != s->game.boss.impact.energy_loss) return false;

    if (!tap_controller(s, SDL_CONTROLLER_BUTTON_START)) return false;
    poll_events(s);
    if (!s->paused || s->view.input != SCENE_XBOX || !language_keys_ignored(s) ||
        !tap_controller(s, SDL_CONTROLLER_BUTTON_A)) return false;
    poll_events(s);
    if (s->paused || s->dash || s->view.input != SCENE_XBOX) return false;

    if (!language_keys_ignored(s)) return false;

    uint32_t seed = s->seed;
    if (!tap_controller(s, SDL_CONTROLLER_BUTTON_BACK)) return false;
    poll_events(s);
    if (s->seed != seed + 1 || s->game.time != 0 || s->game.phase != GAME_RUNNING || s->view.input != SCENE_XBOX)
        return false;
    smoke_motion_lane(&s->game);
    Vec2 start = s->game.player.pos;
    if (!virtual_axis(s, 16000)) return false;
    for (int i = 0; i < 16; ++i) simulation_step(s);
    if (s->game.player.pos.x - start.x < .1f || !virtual_axis(s, 0)) return false;

    for (int phase = GAME_WON; phase <= GAME_LOST; ++phase) {
        s->game.phase = (GamePhase)phase;
        s->view.victory_time = 0;
        seed = s->seed;
        if (phase == GAME_WON) {
            if (!language_keys_ignored(s)) return false;
            if (!tap_controller(s, SDL_CONTROLLER_BUTTON_A)) return false;
            poll_events(s);
            if (s->game.phase != GAME_WON || s->seed != seed) return false;
            view_step(s, SCENE_VICTORY_TIME);
        }
        if (!language_keys_ignored(s)) return false;
        if (!tap_controller(s, SDL_CONTROLLER_BUTTON_A)) return false;
        poll_events(s);
        if (s->game.phase != GAME_READY || s->seed != seed + 1 || s->view.input != SCENE_XBOX) return false;
    }
    return virtual_axis(s, 16000) && s->stick_x == 1;
}

static bool controller_smoke_test(void)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    int device = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    if (device < 0) return false;
    Session s = {.seed = 1};
    reset_run(&s);
    open_controller(&s, device);
    poll_events(&s);
    bool ok = controller_smoke_controls(&s);
    SDL_JoystickID id = s.controller_id;
    if (SDL_JoystickDetachVirtual(device) != 0) ok = false;
    poll_events(&s);
    ok = ok && s.controller_id != id && s.view.input == SCENE_KEYBOARD_MOUSE && s.stick_x == 0 && s.stick_y == 0;
    close_controller(&s);
    return ok;
}

static bool pause_rule_input_test(void)
{
    Session s = {.seed = 7, .language = SCENE_ZH};
    reset_run(&s);
    SDL_Event click = {.button = {.type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 640, .y = 590}};
    handle_event(&s, &click);
    if (s.game.phase != GAME_RUNNING || s.dash || s.follow_ups) return false;
    uint32_t game_rng = s.game.rng;
    unsigned previous = ui_pause_rule_count();
    for (int i = 0; i < 48; ++i) {
        set_paused(&s, true, INPUT_KEYBOARD);
        unsigned rule = s.view.pause_rule;
        if (!s.paused || previous == rule || rule >= ui_pause_rule_count()) return false;
        set_paused(&s, true, INPUT_SYSTEM); /* Focus loss during an existing pause. */
        view_step(&s, .8f);
        if (s.view.pause_rule != rule || s.game.rng != game_rng) return false;
        set_paused(&s, false, INPUT_XBOX);
        previous = rule;
    }
    SDL_Event esc = {.key = {.type = SDL_KEYDOWN, .keysym = {.sym = SDLK_ESCAPE}}};
    SDL_Event enter = {.key = {.type = SDL_KEYDOWN, .keysym = {.sym = SDLK_RETURN}}};
    handle_event(&s, &esc);
    if (!s.paused || s.quit) return false;
    handle_event(&s, &enter);
    if (s.paused || s.game.phase != GAME_RUNNING) return false;
    handle_event(&s, &esc);
    handle_event(&s, &esc);
    if (s.paused || s.quit || s.game.phase != GAME_READY) return false;
    handle_event(&s, &esc);
    return s.quit;
}

static bool input_smoke_test(void)
{
    if (!king_shortcut_input_test() || !pause_rule_input_test()) return false;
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
    if (s.game.combo_count != 1 || s.game.boss.impact.kind != IMPACT_COMBO ||
        s.game.boss.impact.energy_loss < OPENING_FIRST_BONUS || before_combo - energy != s.game.boss.impact.energy_loss ||
        game_follow_up_status(&s.game) != TRY_COOLDOWN) return false;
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
    if (s.game.combo_count != 1 || s.follow_ups != 1) return false;
    simulation_step(&s);
    if (s.game.combo_count != 1 || s.follow_ups != 0 || s.game.boss.energy != energy) return false;

    /* Ten ticks have elapsed since the first hit. Tap on the first legal tick. */
    int elapsed = 10, interval = (int)ceilf(OPENING_TAP_COOLDOWN * GAME_HZ);
    for (unsigned hit = 2; hit <= 4; ++hit) {
        for (; elapsed + 1 < interval; ++elapsed) simulation_step(&s);
        if (game_follow_up_status(&s.game) != TRY_COOLDOWN ||
            !push_key(SDL_KEYDOWN, SDL_SCANCODE_RETURN, SDLK_RETURN) ||
            !push_key(SDL_KEYUP, SDL_SCANCODE_RETURN, SDLK_RETURN)) return false;
        poll_events(&s);
        simulation_step(&s);
        if (s.game.opening_hits != hit || s.game.combo_count != hit || s.game.boss.energy >= energy) return false;
        energy = s.game.boss.energy;
        elapsed = 0;
    }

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
        s.game.end = phase == GAME_WON ? END_RIVAL_EXHAUSTED : END_EXHAUSTED;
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

    return controller_smoke_test();
}

static int exercise_log_sample(Session *s)
{
    reset_run(s);
    Game *g = &s->game;
    smoke_motion_lane(g);
    start_from(s, INPUT_KEYBOARD);
    g->player.energy = UNSAFE_ENERGY - 1;
    request_dash(s, INPUT_KEYBOARD);
    simulation_step(s);
    g->player.energy = DASH_COST - 1;
    request_dash(s, INPUT_KEYBOARD);
    simulation_step(s);
    g->player.energy = UNSAFE_ENERGY;
    s->held[SDL_SCANCODE_D] = KEY_RIGHT;
    request_dash(s, INPUT_KEYBOARD);
    simulation_step(s);

    s->held[SDL_SCANCODE_D] = KEY_NONE;
    g->player.pos = (Vec2){0, 0};
    g->player.drive = (Vec2){0};
    g->player.dash = 0;
    request_dash(s, INPUT_KEYBOARD);
    simulation_step(s); /* A second tap before cooldown ends must be rejected. */
    g->boss.pos = (Vec2){1.3f, 0};
    set_prompt(s, INPUT_XBOX);
    request_combo(s, INPUT_XBOX);
    g->boss.counter_window = TERRAIN_OPENING_TIME;
    request_combo(s, INPUT_XBOX);
    set_prompt(s, INPUT_KEYBOARD);
    request_combo(s, INPUT_KEYBOARD);
    simulation_step(s);
    simulation_step(s); /* The queued keyboard tap followed the Xbox hit too soon. */
    if (g->combo_count != 1 || game_follow_up_status(g) != TRY_COOLDOWN)
        return SDL_SetError("Log sample did not reject the early follow-up");
    log_state(s);
    for (unsigned hit = 2; hit <= 4; ++hit) {
        for (int i = 0; i < (int)ceilf(OPENING_TAP_COOLDOWN * GAME_HZ); ++i) simulation_step(s);
        request_combo(s, INPUT_KEYBOARD);
        simulation_step(s);
        if (g->opening_hits != hit) return SDL_SetError("Log sample missed opening hit %u", hit);
    }

    g->food[0] = (Food){.pos = g->player.pos, .kind = BERRY, .ripe = true};
    g->eat_slot = 0;
    g->eat_progress = .999f;
    simulation_step(s);
    g->boss.pos = (Vec2){3, 0};
    g->obstacles[0] = (Obstacle){.pos = {0, 0}, .radius = .6f, .tree = true};
    g->player.pos = (Vec2){-.88f, 0};
    g->player.face = (Vec2){1, 0};
    g->player.drive = (Vec2){9, 0};
    g->player.dash = .2f;
    simulation_step(s);
    if (g->player.impact.kind != IMPACT_COUNTER) return SDL_SetError("Log sample did not produce a terrain opening");
    uint64_t tick = s->log.tick;
    set_paused(s, true, INPUT_KEYBOARD);
    simulation_step(s);
    if (s->log.tick != tick) return SDL_SetError("Paused match advanced the log clock");
    set_paused(s, false, INPUT_XBOX);
    for (; tick < GAME_HZ; ++tick) simulation_step(s);
    g->time = OVERTIME_START - GAME_STEP * .5f;
    simulation_step(s);

    restart_from(s, INPUT_XBOX);
    smoke_layout(g);
    g->weight = g->boss_weight = 100;
    g->player = (Pig){.pos = {-.4f, 0}, .face = {1, 0}, .drive = {8, 0}, .energy = 1, .dash = .2f, .dash_spent = DASH_COST};
    g->boss = (Pig){.pos = {.4f, 0}, .face = {-1, 0}, .drive = {-8, 0}, .energy = .5f, .dash = .2f, .dash_spent = DASH_COST};
    g->boss_mode = BOSS_DASH;
    g->boss_timer = .2f;
    simulation_step(s);
    if (g->phase != GAME_LOST || g->end != END_EXHAUSTED || g->boss.energy != 0)
        return SDL_SetError("Log sample did not produce a simultaneous clash on the last tick");

    restart_from(s, INPUT_KEYBOARD);
    s->ascend_requested = true;
    simulation_step(s);
    if (!g->ascended || g->phase != GAME_RUNNING) return SDL_SetError("Log sample did not evolve without winning");

    restart_from(s, INPUT_KEYBOARD);
    smoke_layout(g);
    g->boss_mode = BOSS_PRESS;
    g->boss.dash_cooldown = DASH_COOLDOWN;
    g->player.pos = (Vec2){1.15f, 0};
    g->boss.pos = (Vec2){0, 0};
    simulation_step(s);
    if (g->boss_mode != BOSS_MELEE_WINDUP) return SDL_SetError("Expected a close-range windup");
    log_state(s);
    for (int i = 0; i < GAME_HZ && g->boss_mode == BOSS_MELEE_WINDUP; ++i) simulation_step(s);
    if (g->player.impact.kind != IMPACT_MELEE || g->player.impact.combo != 2)
        return SDL_SetError("Log sample did not land both rival tusks");
    log_match_end(s, "quit");
    log_event(s, "session_end", NULL);
    return 0;
}

static int log_smoke_test(bool use_gameplay_directory)
{
    char path[LOG_PATH_CAP];
    Session s = {.seed = 71};
    bool opened;
    if (use_gameplay_directory) opened = log_session_start(&s, "log-test", path);
    else {
        char *base = SDL_GetBasePath();
        if (!base) return -1;
        opened = log_open(&s, base, "log-test", path);
        SDL_free(base);
    }
    if (!opened) return SDL_SetError("Could not create the log sample");
    int result = exercise_log_sample(&s);
    log_close(&s, false);
    if (result != 0) return result;

    SDL_RWops *file = SDL_RWFromFile(path, "rb");
    if (!file) return -1;
    char data[16384];
    Sint64 size = SDL_RWsize(file);
    bool read = size > 0 && size < (Sint64)sizeof data && SDL_RWread(file, data, 1, (size_t)size) == (size_t)size;
    SDL_RWclose(file);
    if (!read) return SDL_SetError("Could not read the log sample");
    data[size] = '\0';
    char accepted[112], player_cap[96], rival_cap[96];
    snprintf(accepted, sizeof accepted, "\"result\":\"accepted\",\"energy_cost\":%.4f,\"energy_after\":%.4f",
        DASH_COST, UNSAFE_ENERGY - DASH_COST);
    snprintf(player_cap, sizeof player_cap, "\"player\":{\"energy\":%.4f,\"max_energy\":%.4f",
        game_max_energy(START_WEIGHT), game_max_energy(START_WEIGHT));
    snprintf(rival_cap, sizeof rival_cap, "\"rival\":{\"energy\":%.4f,\"max_energy\":%.4f",
        game_max_energy(BOSS_START_WEIGHT), game_max_energy(BOSS_START_WEIGHT));
    const char *checks[] = {
        "\"event\":\"session_start\",\"match\":0,\"tick\":0,\"schema\":3", "\"rage_duration_s\":", "\"tree_apple_regrow_s\":",
        "\"opening_first_bonus\":18.0000,\"opening_tap_cooldown_s\":0.2400,\"rage_mobility\":2.0000",
        "\"event\":\"match_start\",\"match\":1,\"tick\":0,\"seed\":71", player_cap, rival_cap,
        "\"result\":\"unsafe_stamina\",\"energy_cost\":0.0000",
        "\"result\":\"not_enough_stamina\",\"energy_cost\":0.0000",
        accepted, "\"result\":\"cooldown\",\"energy_cost\":0.0000",
        "\"action\":\"combo\",\"source\":\"xbox\",\"result\":\"no_opening\"",
        "\"kind\":\"combo\",\"clash\":false,\"combo\":1,\"source\":\"xbox\"",
        "\"event\":\"rage_start\"", "\"event\":\"combo_rejected\"", "\"source\":\"keyboard\",\"reason\":\"cooldown\"",
        "\"follow_up\":\"cooldown\",\"opening_hits\":1", "\"kind\":\"combo\",\"clash\":false,\"combo\":2,\"source\":\"keyboard\"",
        "\"kind\":\"combo\",\"clash\":false,\"combo\":4,\"source\":\"keyboard\"",
        "\"food\":\"berry\",\"energy_gain\":9.0000,\"pending_gain\":10.0000",
        "\"kind\":\"stagger\",\"slot\":0,\"obstacle\":\"tree\"",
        "\"event\":\"state\",\"match\":1,\"tick\":120", "\"event\":\"overtime_start\"", "\"overtime\":true",
        "\"outcome\":\"abandoned\",\"reason\":\"restart\"",
        "\"event\":\"match_start\",\"match\":2,\"tick\":0,\"seed\":72",
        "\"event\":\"hit\",\"match\":2,\"tick\":1,\"attacker\":\"rival\",\"target\":\"player\"",
        "\"energy_loss\":1.0000,\"energy_after\":0.0000",
        "\"event\":\"hit\",\"match\":2,\"tick\":1,\"attacker\":\"player\",\"target\":\"rival\"",
        "\"energy_loss\":0.5000,\"energy_after\":0.0000",
        "\"event\":\"match_end\",\"match\":2,\"tick\":1,\"outcome\":\"lost\",\"reason\":\"player_exhausted\"",
        "\"event\":\"ascended\",\"match\":3,\"tick\":1,\"trigger\":\"shortcut\"",
        "\"event\":\"melee_windup\"", "\"swing\":1", "\"mode\":\"melee_windup\"", "\"melee_swing\":1",
        "\"attacker\":\"rival\",\"target\":\"player\",\"kind\":\"melee\",\"clash\":false,\"combo\":1,\"source\":\"ai\",\"dash_cost\":0.0000",
        "\"event\":\"melee_windup\"", "\"swing\":2",
        "\"kind\":\"melee\",\"clash\":false,\"combo\":2,\"source\":\"ai\"", "\"event\":\"session_end\""
    };
    const char *cursor = data;
    for (unsigned i = 0; i < SDL_arraysize(checks); ++i) {
        cursor = strstr(cursor, checks[i]);
        if (!cursor) return SDL_SetError("Missing expected log fields: %s", checks[i]);
        if (strstr(checks[i], "\"event\":\"hit\"")) {
            float cost, requested, loss;
            const char *values = strstr(cursor, "\"dash_cost\":"), *end = strchr(cursor, '\n');
            if (!values || !end || values >= end ||
                sscanf(values, "\"dash_cost\":%f,\"energy_requested\":%f,\"energy_loss\":%f", &cost, &requested, &loss) != 3 ||
                cost != DASH_COST || requested <= loss || loss <= 0)
                return SDL_SetError("Clash log must distinguish dash cost, damage requested and actual loss");
        }
        cursor += strlen(checks[i]);
    }
    char dir[LOG_PATH_CAP];
    if (!log_directory(dir)) return SDL_SetError("Could not resolve the gameplay log directory");
    printf("Log sample: %s\nGameplay log directory: %s\n", path, dir);
    return 0;
}

static bool begin_frame(SDL_Renderer *r, SDL_Texture *frame)
{
    return SDL_SetRenderTarget(r, frame) == 0 &&
        SDL_RenderSetScale(r, (float)FRAME_WIDTH / VIEW_WIDTH, (float)FRAME_HEIGHT / VIEW_HEIGHT) == 0;
}

static SDL_Rect fit_frame(int w, int h)
{
    int fit_w = w, fit_h = h;
    if ((int64_t)w * FRAME_HEIGHT > (int64_t)h * FRAME_WIDTH)
        fit_w = SDL_max(1, (int)((int64_t)h * FRAME_WIDTH / FRAME_HEIGHT));
    else fit_h = SDL_max(1, (int)((int64_t)w * FRAME_HEIGHT / FRAME_WIDTH));
    return (SDL_Rect){(w - fit_w) / 2, (h - fit_h) / 2, fit_w, fit_h};
}

static bool fit_smoke_test(void)
{
    static const struct { int w, h; SDL_Rect expected; } cases[] = {
        {640, 360, {0, 0, 640, 360}}, {800, 600, {0, 75, 800, 450}},
        {2560, 1080, {320, 0, 1920, 1080}}, {768, 1024, {0, 296, 768, 432}},
        {3840, 2160, {0, 0, 3840, 2160}}, {1001, 667, {0, 52, 1001, 563}}
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); ++i) {
        SDL_Rect fit = fit_frame(cases[i].w, cases[i].h);
        if (!SDL_RectEquals(&fit, &cases[i].expected)) return false;
    }
    return true;
}

static bool present_frame(SDL_Renderer *r, SDL_Texture *frame)
{
    if (SDL_SetRenderTarget(r, NULL) != 0 || SDL_RenderSetScale(r, 1, 1) != 0) return false;
    int w, h;
    if (SDL_GetRendererOutputSize(r, &w, &h) != 0 || w < 1 || h < 1) return false;
    SDL_Rect fit = fit_frame(w, h);
    /* The opaque frame replaces every pixel unless letterboxing is needed. */
    if (fit.w != w || fit.h != h) {
        SDL_SetRenderDrawColor(r, 8, 17, 18, 255);
        SDL_RenderClear(r);
    }
    if (SDL_RenderCopy(r, frame, NULL, &fit) != 0) return false;
    SDL_RenderPresent(r);
    return true;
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
    g->player.energy = MIN_ACTIVE_ENERGY;
    g->player.recovery_delay = AIM_TIME;
    for (int i = 0; i < FOOD_COUNT; ++i) { g->food[i].ripe = false; g->food[i].respawn = 60; }
    g->boss_cooldown = 0;
    effects_reset(&counter->effects, g);
    game_begin(g);
    simulation_step(counter);
    for (int i = 0; i < 64 && g->boss_mode == BOSS_AIM && g->boss_timer > game_aim_lock(g); ++i)
        simulation_step(counter);
    if (g->boss_mode != BOSS_AIM || g->boss_timer > game_aim_lock(g) || !game_charge_lethal(g))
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
    g->boss.energy = game_max_energy(g->boss_weight);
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
    g->boss.energy = MIN_ACTIVE_ENERGY; /* Stage a finishing blow, independent of the full capacity. */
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
        {.kind = IMPACT_GRAZE}, {.kind = IMPACT_COMBO, .combo = 1}, {.kind = IMPACT_MELEE, .combo = 2}, {.kind = IMPACT_HIT},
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

static bool menu_hud_test(SDL_Renderer *r, const Session *menu)
{
    /* Read UI alone: the title, start button and shortcut labels translate, but the arena stays clear. */
    const int rows[] = {121, 879, 1038};
    static Uint32 english[SDL_arraysize(rows)][FRAME_WIDTH], line[FRAME_WIDTH];
    for (int pass = 0; pass < 2; ++pass) {
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        ui_draw(r, &menu->game, &menu->view, false, pass ? SCENE_ZH : SCENE_EN);
        SDL_Rect crop = {0, FRAME_HEIGHT / 2, FRAME_WIDTH, 1};
        if (SDL_RenderReadPixels(r, &crop, SDL_PIXELFORMAT_ARGB8888, line, sizeof line) != 0) return false;
        for (int x = 0; x < FRAME_WIDTH; ++x) if (line[x] != 0xff000000u) return false;
        for (unsigned i = 0; i < SDL_arraysize(rows); ++i) {
            crop.y = rows[i];
            if (SDL_RenderReadPixels(r, &crop, SDL_PIXELFORMAT_ARGB8888, line, sizeof line) != 0) return false;
            if (!pass) memcpy(english[i], line, sizeof line);
            else if (memcmp(english[i], line, sizeof line) == 0) return false;
        }
    }
    return true;
}

/* Isolate the changing action line from the stable shortcut label and the moving world. */
static bool opening_hud_test(SDL_Renderer *r, Game base, SceneLanguage language, SceneInput input)
{
    static Uint32 pixels[780 * 30], ready[FRAME_WIDTH], dock[FRAME_WIDTH];
    const SDL_Rect dock_line = {0, 1038, FRAME_WIDTH, 1}; /* Through the shortcut glyphs, logical y=692. */
    const SDL_Rect row = {570, 192, 780, 30}; /* Logical x 380..900, y 128..148. */
    const TraceResult expected[] = {TRY_OK, TRY_OUT_OF_RANGE, TRY_BLOCKED, TRY_STUNNED, TRY_COOLDOWN};
    Uint32 hashes[SDL_arraysize(expected)];
    SceneView view = {.input = input};
    smoke_layout(&base);
    base.player.stun = 0;
    base.boss_mode = BOSS_RECOVER;
    base.boss.counter_window = 1.3f;
    base.boss.pos = (Vec2){0, 0};
    for (unsigned i = 0; i < SDL_arraysize(expected); ++i) {
        Game g = base;
        g.player.pos = (Vec2){i == 1 ? 4 : 1.25f, 0};
        if (i == 2) g.obstacles[0] = (Obstacle){.pos = {.6f, 0}, .radius = .55f};
        if (i == 3) g.player.stun = .1f;
        if (expected[i] == TRY_COOLDOWN) {
            g.opening_hits = 1;
            g.opening_tap_cooldown = OPENING_TAP_COOLDOWN;
        }
        if (game_follow_up_status(&g) != expected[i]) return false;
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        ui_draw(r, &g, &view, false, language);
        if (SDL_RenderReadPixels(r, &row, SDL_PIXELFORMAT_ARGB8888, pixels, row.w * sizeof *pixels) != 0) return false;
        Uint32 hash = 2166136261u;
        for (unsigned j = 0; j < SDL_arraysize(pixels); ++j) hash = (hash ^ pixels[j]) * 16777619u;
        for (unsigned j = 0; j < i; ++j) if (hashes[j] == hash) return false;
        hashes[i] = hash;
        if (SDL_RenderReadPixels(r, &dock_line, SDL_PIXELFORMAT_ARGB8888, dock, sizeof dock) != 0) return false;
        if (i == 0) memcpy(ready, dock, sizeof dock);
        else if (memcmp(ready, dock, sizeof dock) != 0) return false;
    }
    base.boss.counter_window = 0;
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    ui_draw(r, &base, &view, false, language);
    return SDL_RenderReadPixels(r, &dock_line, SDL_PIXELFORMAT_ARGB8888, dock, sizeof dock) == 0 &&
        memcmp(ready, dock, sizeof dock) == 0;
}

/* At 1920x1080 these crops cover only the right-aligned stamina numbers.
 * Change current energy and then capacity separately on both cards. */
static bool stamina_hud_test(SDL_Renderer *r, Game g, SceneLanguage language)
{
    enum { W = 180, H = 24 };
    static Uint32 previous[2][W * H], pixels[W * H];
    const SDL_Rect values[] = {{345, 138, W, H}, {1674, 138, W, H}};
    const SceneView view = {0};
    g.weight = START_WEIGHT;
    g.boss_weight = BOSS_START_WEIGHT;
    g.player.energy = game_max_energy(g.weight);
    g.boss.energy = game_max_energy(g.boss_weight);
    if (g.player.energy != 100 || g.boss.energy != 195) return false;
    for (int frame = 0; frame < 3; ++frame) {
        if (frame == 1) { --g.player.energy; --g.boss.energy; }
        if (frame == 2) { ++g.weight; ++g.boss_weight; }
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        ui_draw(r, &g, &view, false, language);
        for (unsigned i = 0; i < SDL_arraysize(values); ++i) {
            if (SDL_RenderReadPixels(r, &values[i], SDL_PIXELFORMAT_ARGB8888, pixels, W * sizeof *pixels) != 0 ||
                (frame && memcmp(previous[i], pixels, sizeof pixels) == 0)) return false;
            memcpy(previous[i], pixels, sizeof pixels);
        }
    }
    return true;
}

static int draw_smoke_test(SDL_Renderer *r, SDL_Texture *target, SDL_Texture *ground, const char *capture,
    SceneLanguage language, const char *capture_mode, SceneInput input)
{
    if (!fit_smoke_test()) {
        fprintf(stderr, "16:9 display fit smoke test failed.\n");
        return 1;
    }
    int width, height;
    if (SDL_QueryTexture(target, NULL, NULL, &width, &height) != 0 || width != 1920 || height != 1080 ||
        !begin_frame(r, target)) return 1;
    Session menu = {.seed = 1};
    reset_run(&menu);
    if (!menu_hud_test(r, &menu)) {
        fprintf(stderr, "Menu title, start button or shortcuts did not translate, or the center was covered.\n");
        return 1;
    }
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
    for (int i = EVENT_ATE; i <= EVENT_UNSAFE; ++i) {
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
    /* Keep pose, warning and render clock identical: the rival must still look
     * angry near expiry during ordinary aiming, not only when pawing or pivoting. */
    Session rage = danger;
    rage.game.boss_rage_left = .25f;
    rage.game.boss_enraged = true;
    const SDL_FPoint foot = scene_project(danger.game.boss.pos, 0);
    SDL_Rect face = {(int)((foot.x - 65) * width / VIEW_WIDTH), (int)((foot.y - 80) * height / VIEW_HEIGHT), 195, 120};
    static Uint32 calm[195 * 120], angry[195 * 120];
    scene_draw(r, ground, &danger.game, &danger.effects, &danger.view, false, SCENE_ZH);
    if (SDL_RenderReadPixels(r, &face, SDL_PIXELFORMAT_ARGB8888, calm, face.w * sizeof(Uint32)) != 0) return 1;
    scene_draw(r, ground, &rage.game, &rage.effects, &rage.view, false, SCENE_ZH);
    if (SDL_RenderReadPixels(r, &face, SDL_PIXELFORMAT_ARGB8888, angry, face.w * sizeof(Uint32)) != 0 ||
        memcmp(calm, angry, sizeof calm) == 0) {
        fprintf(stderr, "Rage did not change the rival's appearance during a locked charge.\n");
        return 1;
    }
    Session challenge = rage, pivot = rage;
    challenge.game.boss_rage_left = BOSS_RAGE_TIME;
    pivot.game.boss_rage_left = BOSS_RAGE_TIME * .5f;
    challenge.game.boss_mode = BOSS_CHALLENGE;
    challenge.game.boss_timer = BOSS_CHALLENGE_TIME * .6f;
    pivot.game.boss_mode = BOSS_PIVOT;
    pivot.game.boss_timer = BOSS_PIVOT_TIME * .55f;
    pivot.game.boss_returning = true;
    Session melee = danger, repeat;
    melee.game.boss_mode = BOSS_MELEE_WINDUP;
    melee.game.boss.face = (Vec2){.8f, .6f};
    melee.game.boss_melee_swing = 1;
    melee.game.boss_timer = BOSS_MELEE_WINDUP_TIME * .45f;
    repeat = melee;
    repeat.game.boss_melee_swing = 2;
    repeat.game.boss_timer = BOSS_MELEE_REPEAT_TIME * .6f;
    repeat.game.player.impact = (Impact){.kind = IMPACT_MELEE, .combo = 1, .time = .5f, .energy_loss = 4};
    repeat.game.event = EVENT_HIT;
    repeat.game.event_time = .5f;
    const Session *feedback[] = {&graze, &impact, &danger, &counter, &king, &combo, &victory, &challenge, &pivot, &melee, &repeat};
    const SceneLanguage languages[] = {SCENE_EN, SCENE_ZH};
    sample = counter.game;
    sample.player.counter_window = sample.boss.counter_window;
    sample.boss.counter_window = 0;
    sample.player.impact = sample.boss.impact;
    sample.player.impact.tree = true;
    sample.boss.impact = (Impact){0};
    Game low_open = counter.game;
    low_open.player.energy = UNSAFE_ENERGY - 1;
    Game intent = challenge.game;
    intent.boss_pending = 0;
    intent.boss.impact.time = 0;
    Game apple = low_open;
    apple.boss.tree_opening = true;
    apple.food[FOOD_COUNT] = (Food){.kind = APPLE, .ripe = true};
    Game overtime = low_open;
    overtime.time = OVERTIME_START;
    overtime.boss.counter_window = 0;
    SceneView settled = victory.view;
    settled.victory_time = SCENE_VICTORY_TIME;
    for (unsigned i = 0; i < SDL_arraysize(languages); ++i) {
        for (unsigned j = 0; j < SDL_arraysize(feedback); ++j) {
            const Session *scene = feedback[j];
            scene_draw(r, ground, &scene->game, &scene->effects, &scene->view, false, languages[i]);
        }
        if (!stamina_hud_test(r, s.game, languages[i])) {
            fprintf(stderr, "Stamina HUD did not reflect current energy and weight-based capacity on both cards.\n");
            return 1;
        }
        if (!opening_hud_test(r, counter.game, languages[i], SCENE_KEYBOARD_MOUSE) ||
            !opening_hud_test(r, counter.game, languages[i], SCENE_XBOX)) {
            fprintf(stderr, "Opening HUD did not distinguish action states or keep the disabled counter shortcut in place.\n");
            return 1;
        }
        for (int mode = BOSS_FORAGE; mode <= BOSS_MELEE_WINDUP; ++mode) {
            intent.boss_mode = (BossMode)mode;
            ui_draw(r, &intent, &challenge.view, false, languages[i]);
        }
        ui_draw(r, &victory.game, &settled, false, languages[i]);
        ui_draw(r, &sample, &counter.view, false, languages[i]);
        const SceneView pad = {.time = menu.view.time, .input = SCENE_XBOX};
        const SceneView pad_result = {.victory_time = SCENE_VICTORY_TIME, .input = SCENE_XBOX};
        ui_draw(r, &menu.game, &pad, false, languages[i]);
        ui_draw(r, &s.game, &pad, true, languages[i]);
        ui_draw(r, &s.game, &s.view, true, languages[i]);
        ui_draw(r, &counter.game, &pad, false, languages[i]);
        ui_draw(r, &low_open, &pad, false, languages[i]);
        ui_draw(r, &apple, &pad, false, languages[i]);
        ui_draw(r, &overtime, &pad, false, languages[i]);
        ui_draw(r, &low_open, &counter.view, false, languages[i]);
        ui_draw(r, &king.game, &pad, false, languages[i]);
        ui_draw(r, &victory.game, &pad_result, false, languages[i]);
    }
    bool result_screen = strcmp(capture_mode, "result") == 0;
    const Session *shot = !capture || strcmp(capture_mode, "impact") == 0 ? &impact :
        strcmp(capture_mode, "graze") == 0 ? &graze : strcmp(capture_mode, "danger") == 0 ? &danger :
        strcmp(capture_mode, "rage") == 0 ? &rage : strcmp(capture_mode, "challenge") == 0 ? &challenge :
        strcmp(capture_mode, "pivot") == 0 ? &pivot : strcmp(capture_mode, "melee") == 0 ? &melee :
        strcmp(capture_mode, "melee2") == 0 ? &repeat :
        strcmp(capture_mode, "counter") == 0 ? &counter : strcmp(capture_mode, "menu") == 0 ? &menu :
        strcmp(capture_mode, "intro") == 0 ? &intro : strcmp(capture_mode, "king") == 0 ? &king :
        strcmp(capture_mode, "combo") == 0 ? &combo : result_screen || strcmp(capture_mode, "victory") == 0 ? &victory : &s;
    SceneView shot_view = result_screen ? settled : shot->view;
    shot_view.input = input;
    scene_draw(r, ground, &shot->game, &shot->effects, &shot_view, strcmp(capture_mode, "pause") == 0, language);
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

static int compare_ticks(const void *a, const void *b)
{
    Uint64 x = *(const Uint64 *)a, y = *(const Uint64 *)b;
    return (x > y) - (x < y);
}

static int render_benchmark(SDL_Renderer *r, SDL_Texture *frame, SDL_Texture *ground, bool playing, bool present)
{
    enum { WARMUP = 12, PRESENT_SAMPLES = 600 };
    const int samples = present ? PRESENT_SAMPLES : 120;
    Uint64 ticks[PRESENT_SAMPLES], total = 0;
    const double ms = 1000.0 / SDL_GetPerformanceFrequency();
    int late = 0;
    Session s = {.seed = 1, .language = SCENE_ZH};
    reset_run(&s);
    s.view.time = 1.25f;
    if (playing) begin_run(&s);
    if (!begin_frame(r, frame)) return 1;
    SDL_Rect pixel = {FRAME_WIDTH / 2, FRAME_HEIGHT / 2, 1, 1};
    Uint32 sample;
    for (int i = 0; i < WARMUP + samples; ++i) {
        Uint64 start = SDL_GetPerformanceCounter();
        if (present) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT ||
                (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE)) return 1;
            /* Reproducible movement and occasional dashes, not an idle snapshot. */
            const int leg = (i / 45) % 4;
            s.stick_x = (leg == 0) - (leg == 2);
            s.stick_y = (leg == 1) - (leg == 3);
            s.dash = i % 180 == 30;
            if (!begin_frame(r, frame)) return 1;
        }
        if (playing) {
            const int steps = present ? GAME_HZ / 60 : 1;
            view_step(&s, steps * GAME_STEP);
            for (int j = 0; j < steps; ++j) simulation_step(&s);
        }
        scene_draw(r, ground, &s.game, &s.effects, &s.view, false, s.language);
        if (present) {
            if (!present_frame(r, frame)) return 1;
        } else if (SDL_RenderReadPixels(r, &pixel, SDL_PIXELFORMAT_ARGB8888, &sample, sizeof sample) != 0) {
            fprintf(stderr, "Benchmark readback: %s\n", SDL_GetError());
            return 1;
        }
        if (i >= WARMUP) {
            Uint64 dt = SDL_GetPerformanceCounter() - start;
            ticks[i - WARMUP] = dt;
            total += dt;
            if (dt * ms > 1000.0 / 60) ++late;
        }
    }
    SDL_RendererInfo info;
    int w, h;
    if (SDL_GetRendererInfo(r, &info) != 0 || SDL_GetRendererOutputSize(r, &w, &h) != 0) return 1;
    qsort(ticks, samples, sizeof ticks[0], compare_ticks);
    double mean = total * ms / samples;
    printf("Benchmark: %dx%d, %s, %s seed %u, %d frames: %.3f ms/frame (%.1f FPS), "
        "p95 %.3f ms, p99 %.3f ms, over 16.67 ms: %d/%d\n", w, h, info.name,
        present ? ((info.flags & SDL_RENDERER_PRESENTVSYNC) ? "present-vsync" : "present") : playing ? "play" : "menu",
        (unsigned)s.seed, samples, mean, 1000 / mean,
        ticks[(samples * 95 + 99) / 100 - 1] * ms, ticks[(samples * 99 + 99) / 100 - 1] * ms, late, samples);
    return 0;
}

static int play(SDL_Renderer *renderer, SDL_Texture *frame, SDL_Texture *ground, bool vsync)
{
    Session s = {.language = SCENE_ZH, .seed = (uint32_t)SDL_GetPerformanceCounter(), .audio = open_impact_audio()};
    char log_path[LOG_PATH_CAP];
    log_session_start(&s, "boar", log_path);
    reset_run(&s);
    find_controller(&s);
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
        if (s.log.dirty && SDL_GetTicks64() >= s.log.flush_at) log_flush(&s);
        if (!begin_frame(renderer, frame)) { result = 1; break; }
        scene_draw(renderer, ground, &s.game, &s.effects, &s.view, s.paused, s.language);
        present_frame(renderer, frame);
        if (!vsync) {
            double frame_time = (double)(SDL_GetPerformanceCounter() - now) / frequency;
            if (frame_time < 0.015) SDL_Delay((Uint32)((0.016 - frame_time) * 1000.0));
        }
    }
    if (s.game.phase == GAME_RUNNING) log_match_end(&s, result ? "renderer_error" : "quit");
    log_event(&s, "session_end", NULL);
    log_close(&s, false);
    close_controller(&s);
    if (s.audio) SDL_CloseAudioDevice(s.audio);
    return result;
}

int main(int argc, char **argv)
{
    bool smoke = argc > 1 && strcmp(argv[1], "--smoke-test") == 0;
    bool input_smoke = argc > 1 && strcmp(argv[1], "--input-test") == 0;
    bool log_smoke = argc > 1 && strcmp(argv[1], "--log-test") == 0;
    bool benchmark = argc > 1 && strcmp(argv[1], "--benchmark") == 0;
    bool present_bench = benchmark && argc > 2 && strcmp(argv[2], "present") == 0;
    bool headless = smoke || benchmark;
    SceneLanguage capture_language = argc > 3 && strcmp(argv[3], "en") == 0 ? SCENE_EN : SCENE_ZH;
    SDL_SetMainReady();
#ifdef SDL_HINT_WINDOWS_DPI_SCALING
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, present_bench ? "0" : "1");
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    if (present_bench) SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        if (!(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO)) {
            fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
            return 1;
        }
    }
    SDL_StopTextInput();
    if (input_smoke || log_smoke) {
        int result = input_smoke ? !input_smoke_test() : log_smoke_test(argc > 2 && strcmp(argv[2], "project") == 0);
        if (result != 0) fprintf(stderr, "%s smoke test: %s\n", input_smoke ? "SDL input" : "Run log", SDL_GetError());
        SDL_Quit();
        return result != 0;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_Rect display;
    int window_width = FRAME_WIDTH, window_height = FRAME_HEIGHT;
    if (!headless && SDL_GetDisplayUsableBounds(0, &display) == 0) {
        SDL_Rect usable = fit_frame(SDL_max(1, display.w - 32), SDL_max(1, display.h - 64));
        window_width = SDL_min(FRAME_WIDTH, usable.w);
        window_height = SDL_min(FRAME_HEIGHT, usable.h);
    }
    SDL_Window *window = SDL_CreateWindow("野猪冲撞 / BOAR RAM", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, window_width, window_height, present_bench ? SDL_WINDOW_BORDERLESS : headless ? SDL_WINDOW_HIDDEN :
        SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI);
    if (window && !headless)
        SDL_SetWindowMinimumSize(window, SDL_min(640, window_width), SDL_min(360, window_height));
    SDL_StopTextInput();
    SDL_Renderer *renderer = NULL;
    bool vsync = false;
    if (window) {
        Uint32 flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
        if (!headless || (present_bench && argc > 3 && strcmp(argv[3], "vsync") == 0))
            flags |= SDL_RENDERER_PRESENTVSYNC;
        renderer = SDL_CreateRenderer(window, -1, flags);
        vsync = renderer && !headless;
        if (!renderer && !headless)
            renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE);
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
        SceneInput capture_input = argc > 5 && strcmp(argv[5], "xbox") == 0 ? SCENE_XBOX : SCENE_KEYBOARD_MOUSE;
        result = draw_smoke_test(renderer, frame, ground, argc > 2 ? argv[2] : NULL,
            capture_language, capture_mode, capture_input);
    } else if (benchmark) result = render_benchmark(renderer, frame, ground,
        present_bench || (argc > 2 && strcmp(argv[2], "play") == 0), present_bench);
    else result = play(renderer, frame, ground, vsync);
    if (ground) SDL_DestroyTexture(ground);
    if (frame) SDL_DestroyTexture(frame);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}

#if defined(_WIN32) && defined(SDL_MAIN_HANDLED)
#include <windows.h>

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;
    return main(__argc, __argv);
}
#endif
