#ifndef PIG_GAME_H
#define PIG_GAME_H

#include <stdbool.h>
#include <stdint.h>

#define GAME_HZ 120
#define GAME_STEP (1.0f / GAME_HZ)
#define ARENA_RADIUS 6.4f
#define INNER_RADIUS 4.8f
#define OUTER_WEIGHT_LOSS 1.0f
#define START_WEIGHT 55.0f
#define MAX_WEIGHT 200.0f
#define MIN_WEIGHT 40.0f
#define GOAL_WEIGHT MAX_WEIGHT
#define BOSS_START_WEIGHT 150.0f
#define BOSS_MAX_WEIGHT MAX_WEIGHT
#define AIM_TIME .52f
#define BOSS_AIM_LOCK .16f
#define BOSS_RAGE_AIM_LOCK .24f /* Faster charge, but give the locked lane time to read. */
#define BOSS_RAGE_MOBILITY 2.0f
#define BOSS_CHARGE_SPEED 11.1f
#define BOSS_CHARGE_RANGE 4.35f
#define BOSS_AIM_DEVIATION .085f /* Radians; sampled once per eligible windup. */
#define BOSS_MELEE_HALF_ANGLE .55f /* Radians either side of the locked facing. */
#define BOSS_MELEE_WINDUP_TIME .44f
#define BOSS_MELEE_REPEAT_TIME .33f
#define BOSS_MELEE_COOLDOWN 3.2f
#define BOSS_CHALLENGE_TIME .95f
#define BOSS_RAGE_TIME 30.0f
#define TREE_APPLE_REGROW 25.0f
#define BOSS_PIVOT_TIME .48f
#define BOSS_RETURN_SCALE .76f /* Shorter second stroke of the same attack. */
#define FULL_ENERGY 100.0f /* Reference capacity at START_WEIGHT. */
#define ENERGY_PER_JIN 1.0f
#define DASH_COST 5.0f
#define DASH_COOLDOWN 4.0f /* Both ordinary pigs must reset their footing between charges. */
/* Legacy logging constants; damage no longer has a multiple-of-cost floor. */
#define DASH_DAMAGE_MULTIPLIER 0.0f
#define DASH_RETURN (DASH_COST * DASH_DAMAGE_MULTIPLIER)
#define LOW_ENERGY 8.0f
#define UNSAFE_ENERGY (DASH_COST + LOW_ENERGY)
#define MIN_ACTIVE_ENERGY 1.0f
#define DASH_NOTICE_TIME .85f
#define IMPACT_NOTICE_TIME 1.25f
#define TERRAIN_HARD_SPEED 7.5f
#define TERRAIN_OPENING_TIME 3.0f /* Hard terrain crashes for both pigs. */
#define BOSS_SOFT_SPEED 5.0f /* Inward normal speed, not total speed. */
#define BOSS_HARD_OPENING_TIME TERRAIN_OPENING_TIME
#define BOSS_SOFT_OPENING_TIME 5.0f
#define OPENING_FIRST_BONUS 18.0f
#define TERRAIN_COUNTER_BOOST 1.35f
#define OPENING_HIT_LIMIT 10
#define OPENING_TAP_COOLDOWN .24f
#define COMBO_TAP_WINDOW .45f
#define COMBO_NOTICE_TIME 1.15f
#define PLAYER_MIN_WEIGHT MIN_WEIGHT
#define BOSS_MIN_WEIGHT MIN_WEIGHT
#define RECOVERY_RATE 1.6f
#define RECOVERY_WEIGHT_COST .25f
#define CHARGE_GRAZE .18f
#define DIGEST_RATE 1.95f
#define OVERTIME_START 180.0f /* No healing; ordinary pigs lose energy each second. */
#define OVERTIME_DRAIN 1.0f
#define BUSH_COUNT 2
#define BUSH_RADIUS .66f
#define BUSH_MAX_TIME 2.0f
#define BUSH_ENERGY 4.0f
#define BUSH_COOLDOWN 12.0f
#define BUSH_REARM_OUTSIDE 3.0f
#define FOOD_COUNT 5
#define OBSTACLE_COUNT 4
#define FOOD_SLOT_COUNT (FOOD_COUNT + OBSTACLE_COUNT) /* Regular patches, then one drop per obstacle. */

typedef struct { float x, y; } Vec2;
typedef struct { Vec2 pos; float radius; bool tree, broken; } Obstacle;
typedef enum { BERRY, APPLE, ACORN } FoodKind;
typedef struct { Vec2 pos; float respawn; FoodKind kind; bool ripe; } Food;
typedef enum {
    IMPACT_NONE, IMPACT_GRAZE, IMPACT_HIT, IMPACT_WALL, IMPACT_COUNTER, IMPACT_COMBO, IMPACT_DIVINE, IMPACT_BREAK, IMPACT_MELEE
} ImpactKind;
typedef struct {
    Vec2 pos, direction;
    float time, energy_loss, weight_loss;
    ImpactKind kind;
    unsigned combo, opening_hit; /* Actual ordinary hit number in this opening; zero otherwise. */
    bool tree;
} Impact;
typedef struct {
    Vec2 pos, face, drive, shove;
    float energy, dash, stun, recovery_delay, counter_window;
    float dash_notice, dash_spent, dash_cooldown;
    Impact impact;
    bool tree_opening;
} Pig;
typedef enum { BOSS_FORAGE, BOSS_PRESS, BOSS_AIM, BOSS_DASH, BOSS_RECOVER, BOSS_EAT, BOSS_CHALLENGE, BOSS_PIVOT, BOSS_MELEE_WINDUP } BossMode;
typedef enum { GAME_READY, GAME_RUNNING, GAME_WON, GAME_LOST } GamePhase;
typedef enum { END_NONE, END_EXHAUSTED, END_RING_OUT, END_RIVAL_EXHAUSTED } GameEnd;
typedef enum {
    EVENT_NONE, EVENT_ATE, EVENT_GREW, EVENT_HIT, EVENT_SPILLED, EVENT_RIVAL_HIT,
    EVENT_DENIED, EVENT_CLASH, EVENT_UNSAFE
} GameEvent;
typedef struct { Vec2 move; bool dash, follow_up; } GameInput;

typedef enum {
    TRACE_DASH_AIM, TRACE_DASH, TRACE_HIT, TRACE_TERRAIN, TRACE_MEAL, TRACE_COMBO_REJECTED, TRACE_ASCENDED
} TraceKind;
typedef enum {
    TRY_OK, TRY_STUNNED, TRY_DASHING, TRY_STAMINA, TRY_UNSAFE, TRY_BLOCKED, TRY_NO_OPENING, TRY_OUT_OF_RANGE,
    TRY_INTERRUPTED, TRY_COOLDOWN
} TraceResult;
typedef struct {
    TraceKind kind;
    bool rival;
    union {
        struct { TraceResult result; float energy, cost; } dash;
        struct { Impact impact; float requested, strength, pending_loss; bool clash; } hit;
        struct { int slot; ImpactKind kind; float speed, weight_loss, pending_loss, opening; } terrain;
        struct { int slot; FoodKind kind; float energy_gain, pending_gain; } meal;
        float aim_distance;
        TraceResult combo_rejection;
    };
} GameTrace;
typedef void (*GameTraceSink)(void *context, const GameTrace *event);

typedef struct {
    Pig player, boss;
    Food food[FOOD_SLOT_COUNT];
    float fruit_dropped_at[OBSTACLE_COUNT]; /* Zero while the apple is on its branch. */
    Obstacle obstacles[OBSTACLE_COUNT];
    Vec2 bushes[BUSH_COUNT]; /* Cover only; no collision geometry. */
    int bush_index; /* -1 outside; player's centre determines membership. */
    float bush_time, bush_rest_time, bush_cooldown, bush_outside_time;
    bool bush_quiet, bush_alert, bush_rest_awarded;
    GamePhase phase;
    GameEnd end;
    BossMode boss_mode;
    GameEvent event;
    uint32_t rng;
    unsigned combo_count, opening_hits, boss_melee_swing;
    bool boss_has_charged;
    float boss_aim_offset, boss_melee_cooldown, boss_meal_cooldown;
    bool ascended, divine_contact;
    bool ring_out_shove; /* Current player recoil came from a qualifying outward ram. */
    bool boss_challenge_pending, boss_enraged, boss_returning;
    float time, weight, pending, boss_timer, boss_cooldown, event_time;
    float boss_weight, boss_pending, boss_aim_distance, boss_rage_left;
    float boss_lock_time, opening_tap_cooldown;
    float eat_progress, boss_eat_progress, combo_window, combo_notice;
    int eat_slot, boss_slot, meals, hits;
    unsigned harvests[FOOD_COUNT];
    GameTraceSink trace;
    void *trace_context;
} Game;

static inline float game_aim_lock(const Game *g)
{
    if (g->boss_mode == BOSS_AIM && g->boss_lock_time > 0) return g->boss_lock_time;
    return g->boss_enraged || g->boss_returning ? BOSS_RAGE_AIM_LOCK : BOSS_AIM_LOCK;
}

void game_reset(Game *game, uint32_t seed);
void game_begin(Game *game);
void game_step(Game *game, GameInput input);
float game_max_energy(float weight);
float game_player_radius(const Game *game);
float game_boss_radius(const Game *game);
bool game_in_outer_ring(Vec2 pos);
bool game_player_hidden(const Game *game);
bool game_bush_exposed(const Game *game);
bool game_dash_safe(float energy);
float game_charge_reach(const Game *game);
float game_boss_melee_reach(const Game *game);
bool game_charge_lethal(const Game *game);
bool game_follow_up_unlocked(const Game *game);
TraceResult game_follow_up_status(const Game *g);

#endif
