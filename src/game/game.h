#ifndef PIG_GAME_H
#define PIG_GAME_H

#include <stdbool.h>
#include <stdint.h>

#define GAME_HZ 120
#define GAME_STEP (1.0f / GAME_HZ)
#define ARENA_RADIUS 6.4f
#define INNER_RADIUS 4.8f
#define OUTER_WEIGHT_LOSS 5.0f
#define START_WEIGHT 55.0f
#define GOAL_WEIGHT 200.0f
#define BOSS_START_WEIGHT 150.0f
#define BOSS_MAX_WEIGHT 180.0f
#define AIM_TIME .52f
#define BOSS_AIM_LOCK .23f
#define BOSS_CHARGE_SPEED 11.2f
#define BOSS_CHARGE_RANGE 4.35f
#define FULL_ENERGY 100.0f
#define DASH_COST 18.0f
#define LOW_ENERGY 35.0f
#define MIN_ACTIVE_ENERGY 1.0f
#define DASH_NOTICE_TIME .85f
#define IMPACT_NOTICE_TIME 1.25f
#define TERRAIN_HARD_SPEED 7.5f
#define TERRAIN_OPENING_TIME 2.2f
#define TERRAIN_COUNTER_BOOST 1.35f
#define COMBO_TAP_WINDOW .45f
#define COMBO_NOTICE_TIME 1.15f
#define PLAYER_MIN_WEIGHT 40.0f
#define BOSS_MIN_WEIGHT 120.0f
#define RECOVERY_WEIGHT_COST .25f
#define CHARGE_GRAZE .18f
#define DIGEST_RATE 2.0f
#define FOOD_COUNT 5
#define OBSTACLE_COUNT 4

typedef struct { float x, y; } Vec2;
typedef struct { Vec2 pos; float radius; bool tree, broken; } Obstacle;
typedef enum { BERRY, APPLE, ACORN } FoodKind;
typedef struct { Vec2 pos; float respawn; FoodKind kind; bool ripe; } Food;
typedef enum {
    IMPACT_NONE, IMPACT_GRAZE, IMPACT_HIT, IMPACT_WALL, IMPACT_COUNTER, IMPACT_COMBO, IMPACT_DIVINE, IMPACT_BREAK
} ImpactKind;
typedef struct {
    Vec2 pos, direction;
    float time, energy_loss, weight_loss;
    ImpactKind kind;
    unsigned combo;
    bool tree;
} Impact;
typedef struct {
    Vec2 pos, face, drive, shove;
    float energy, dash, stun, recovery_delay, counter_window;
    float dash_notice, dash_spent;
    Impact impact;
} Pig;
typedef enum { BOSS_FORAGE, BOSS_PRESS, BOSS_AIM, BOSS_DASH, BOSS_RECOVER, BOSS_EAT } BossMode;
typedef enum { GAME_READY, GAME_RUNNING, GAME_WON, GAME_LOST } GamePhase;
typedef enum { END_NONE, END_EXHAUSTED, END_RING_OUT, END_RIVAL_EXHAUSTED } GameEnd;
typedef enum {
    EVENT_NONE, EVENT_ATE, EVENT_GREW, EVENT_HIT, EVENT_SPILLED, EVENT_RIVAL_HIT,
    EVENT_DENIED, EVENT_CLASH
} GameEvent;
typedef struct { Vec2 move; bool dash, follow_up; } GameInput;
typedef struct {
    Pig player, boss;
    Food food[FOOD_COUNT];
    Obstacle obstacles[OBSTACLE_COUNT];
    GamePhase phase;
    GameEnd end;
    BossMode boss_mode;
    GameEvent event;
    uint32_t rng;
    unsigned combo_count;
    bool ascended, divine_contact;
    float time, weight, pending, boss_timer, boss_cooldown, event_time;
    float boss_weight, boss_pending, boss_aim_distance;
    float eat_progress, boss_eat_progress, combo_window, combo_notice;
    int eat_slot, boss_slot, meals, hits;
} Game;

void game_reset(Game *game, uint32_t seed);
void game_begin(Game *game);
void game_step(Game *game, GameInput input);
float game_player_radius(const Game *game);
float game_boss_radius(const Game *game);
bool game_in_outer_ring(Vec2 pos);
float game_charge_reach(const Game *game);
bool game_charge_lethal(const Game *game);
bool game_follow_up_unlocked(const Game *game);

#endif
