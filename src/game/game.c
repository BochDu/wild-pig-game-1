#include "game.h"

#include <math.h>

static const Obstacle safe_layout[OBSTACLE_COUNT] = {
    {{-2.30f, -2.60f}, .63f, true, false}, {{1.75f, -2.80f}, .71f, true, false},
    {{2.90f, 1.70f}, .50f, false, false}, {{-.40f, 3.25f}, .62f, false, false}
};

static const Vec2 forage_sites[FOOD_COUNT][3] = {
    {{-5.3f, -1.6f}, {-5.5f, -.6f}, {-4.75f, -.65f}},
    {{-1.0f, -4.9f}, {.2f, -5.2f}, {-1.7f, -4.45f}},
    {{5.05f, -1.45f}, {5.5f, -.2f}, {4.8f, -2.9f}},
    {{4.15f, 2.8f}, {4.3f, 3.5f}, {3.15f, 4.45f}},
    {{-2.0f, 3.15f}, {-1.4f, 4.5f}, {-.15f, 1.65f}}
};

static const float food_energy[] = {9, 13, 6};
static const float food_weight[] = {10, 13, 17};
static const float eat_duration[] = {.32f, .50f, .61f};

typedef struct {
    float run_speed, acceleration, brake, turn;
    float charge_speed, charge_acceleration, charge_duration;
} Motion;

static const Motion light_motion = {
    .run_speed = 5.15f, .acceleration = 44, .brake = 54, .turn = 47,
    .charge_speed = 10.2f, .charge_acceleration = 62, .charge_duration = .32f
};
static const Motion heavy_motion = {
    .run_speed = 4.5f, .acceleration = 23, .brake = 26, .turn = 19,
    .charge_speed = 11.1f, .charge_acceleration = 41, .charge_duration = .49f
};
static const Motion ascended_motion = {
    .run_speed = 7.2f, .acceleration = 66, .brake = 62, .turn = 78,
    .charge_speed = 16.5f, .charge_acceleration = 96, .charge_duration = .36f
};
static const float charge_impact_scale = .85f;

static Vec2 add(Vec2 a, Vec2 b) { return (Vec2){a.x + b.x, a.y + b.y}; }
static Vec2 sub(Vec2 a, Vec2 b) { return (Vec2){a.x - b.x, a.y - b.y}; }
static Vec2 scale(Vec2 a, float s) { return (Vec2){a.x * s, a.y * s}; }
static float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
static float len(Vec2 a) { return sqrtf(dot(a, a)); }
static Vec2 unit(Vec2 a) { float l = len(a); return l > .0001f ? scale(a, 1.0f / l) : (Vec2){0}; }
static float clamp(float x, float low, float high) { return fminf(high, fmaxf(low, x)); }
static float tick(float value) { return fmaxf(0.0f, value - GAME_STEP); }

static Vec2 approach(Vec2 curr, Vec2 target, float amount)
{
    Vec2 delta = sub(target, curr);
    float distance = len(delta);
    return distance > amount ? add(curr, scale(delta, amount / distance)) : target;
}

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

static float growth_fraction(float weight)
{
    return clamp((weight - START_WEIGHT) / (GOAL_WEIGHT - START_WEIGHT), 0, 1);
}

float game_max_energy(float weight)
{
    return FULL_ENERGY + ENERGY_PER_JIN * (clamp(weight, MIN_WEIGHT, MAX_WEIGHT) - START_WEIGHT);
}

static float eat_step(FoodKind kind, float weight)
{
    return GAME_STEP / (eat_duration[kind] * lerp(2.1f, .65f, growth_fraction(weight)));
}

static Motion pig_motion(float weight)
{
    float t = growth_fraction(weight);
    return (Motion){
        .run_speed = lerp(light_motion.run_speed, heavy_motion.run_speed, t),
        .acceleration = lerp(light_motion.acceleration, heavy_motion.acceleration, t),
        .brake = lerp(light_motion.brake, heavy_motion.brake, t),
        .turn = lerp(light_motion.turn, heavy_motion.turn, t),
        .charge_speed = lerp(light_motion.charge_speed, heavy_motion.charge_speed, t),
        .charge_acceleration = lerp(light_motion.charge_acceleration, heavy_motion.charge_acceleration, t),
        .charge_duration = lerp(light_motion.charge_duration, heavy_motion.charge_duration, t)
    };
}

/* Straight charge from rest: integrate the ramp, then cruise. Its inverse
 * lets rage cover the original stroke in less time without doubling range. */
static float charge_distance(Motion m, float time)
{
    float ramp = fminf(time, m.charge_speed / m.charge_acceleration);
    return .5f * m.charge_acceleration * ramp * ramp + m.charge_speed * (time - ramp);
}

static float charge_flight(Motion m, float distance)
{
    float ramp = m.charge_speed / m.charge_acceleration;
    float ramp_distance = .5f * m.charge_speed * ramp;
    return distance < ramp_distance ? sqrtf(2 * fmaxf(0, distance) / m.charge_acceleration) :
        ramp + (distance - ramp_distance) / m.charge_speed;
}

static Motion boss_motion(const Game *g)
{
    Motion m = pig_motion(g->boss_weight);
    if (g->boss_returning) m.charge_duration *= BOSS_RETURN_SCALE;
    if (g->boss_enraged) {
        float stroke = charge_distance(m, m.charge_duration);
        m.run_speed *= BOSS_RAGE_MOBILITY;
        m.acceleration *= BOSS_RAGE_MOBILITY;
        m.brake *= BOSS_RAGE_MOBILITY;
        m.turn *= BOSS_RAGE_MOBILITY;
        m.charge_speed *= BOSS_RAGE_MOBILITY;
        m.charge_acceleration *= BOSS_RAGE_MOBILITY;
        m.charge_duration = charge_flight(m, stroke);
    }
    return m;
}

static void steer_velocity(Pig *pig, Vec2 target, Motion motion)
{
    float rate = motion.acceleration;
    if (dot(target, target) == 0) rate = motion.brake;
    else if (dot(pig->drive, pig->drive) > .01f && dot(unit(pig->drive), unit(target)) < .96f) rate = motion.turn;
    else if (len(pig->drive) > len(target)) rate = motion.brake;
    pig->drive = approach(pig->drive, target, rate * GAME_STEP);
}

static void accelerate_charge(Pig *pig, Motion motion)
{
    pig->drive = approach(pig->drive, scale(pig->face, motion.charge_speed), motion.charge_acceleration * GAME_STEP);
}

static uint32_t random_next(Game *g)
{
    uint32_t n = g->rng;
    n ^= n << 13;
    n ^= n >> 17;
    n ^= n << 5;
    return g->rng = n;
}

static void signal_event(Game *g, GameEvent event, float seconds)
{
    g->event = event;
    g->event_time = seconds;
}

static void trace_event(Game *g, GameTrace event)
{
    if (g->trace) g->trace(g->trace_context, &event);
}

static void place_food(Game *g, int i)
{
    uint32_t pick = random_next(g);
    g->food[i] = (Food){forage_sites[i][pick % 3], 0, (FoodKind)((pick >> 6) % 3), true};
}

static void take_food(Game *g, int slot, bool player)
{
    Food *food = &g->food[slot];
    Pig *pig = player ? &g->player : &g->boss;
    float energy_before = pig->energy, pending_before = player ? g->pending : g->boss_pending;
    float capacity = game_max_energy(player ? g->weight : g->boss_weight);
    if (g->time < OVERTIME_START) pig->energy = fminf(capacity, pig->energy + food_energy[food->kind]);
    if (player) {
        ++g->meals;
        g->pending = fminf(GOAL_WEIGHT - g->weight, g->pending + food_weight[food->kind]);
        signal_event(g, EVENT_ATE, 1.55f);
    } else {
        g->boss_pending = fminf(BOSS_MAX_WEIGHT - g->boss_weight, g->boss_pending + food_weight[food->kind]);
    }
    food->ripe = false;
    /* Picking the same patch repeatedly makes its next crop take longer. */
    if (slot < FOOD_COUNT)
        food->respawn = 11.0f + fminf(45.0f, 4.5f * g->harvests[slot]++) + (float)(random_next(g) % 41) * .1f;
    else food->respawn = TREE_APPLE_REGROW;
    trace_event(g, (GameTrace){.kind = TRACE_MEAL, .rival = !player,
        .meal = {slot, food->kind, pig->energy - energy_before, (player ? g->pending : g->boss_pending) - pending_before}});
}

static bool obstacle_fits(const Game *g, int index, Vec2 p, float radius)
{
    float clearance = radius + .85f, distance = len(p);
    if (distance + radius + .35f > INNER_RADIUS || distance < radius + 1.05f ||
        len(sub(p, g->player.pos)) < clearance || len(sub(p, g->boss.pos)) < clearance) return false;
    for (int j = 0; j < FOOD_COUNT; ++j)
        for (int k = 0; k < 3; ++k)
            if (len(sub(p, forage_sites[j][k])) < clearance) return false;
    for (int j = 0; j < OBSTACLE_COUNT; ++j) {
        const Obstacle *other = &g->obstacles[j];
        if (j != index && len(sub(p, other->pos)) < radius + other->radius + 1.7f) return false;
    }
    return true;
}

static void place_obstacles(Game *g)
{
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g->obstacles[i] = safe_layout[i];
    int start = (int)(random_next(g) % OBSTACLE_COUNT);
    for (int k = 0; k < 2 * OBSTACLE_COUNT; ++k) {
        int i = (start + k) % OBSTACLE_COUNT;
        Obstacle *o = &g->obstacles[i];
        for (int attempt = 0; attempt < 80; ++attempt) {
            float x = ((random_next(g) >> 8) / 16777216.0f * 2 - 1) * INNER_RADIUS;
            float y = ((random_next(g) >> 8) / 16777216.0f * 2 - 1) * INNER_RADIUS;
            Vec2 p = {x, y};
            if (obstacle_fits(g, i, p, o->radius)) { o->pos = p; break; }
        }
    }
}

static bool bush_fits(const Game *g, int index, Vec2 pos)
{
    if (len(pos) + BUSH_RADIUS > INNER_RADIUS || len(sub(pos, g->player.pos)) < BUSH_RADIUS + .65f ||
        len(sub(pos, g->boss.pos)) < BUSH_RADIUS + .85f) return false;
    for (int i = 0; i < index; ++i)
        if (len(sub(pos, g->bushes[i])) < 2 * BUSH_RADIUS + .6f) return false;
    for (int i = 0; i < FOOD_COUNT; ++i)
        for (int j = 0; j < 3; ++j)
            if (len(sub(pos, forage_sites[i][j])) < BUSH_RADIUS + 1.1f) return false;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *o = &g->obstacles[i];
        /* Reserve all possible tree-apple landing positions as well. */
        if (len(sub(pos, o->pos)) < BUSH_RADIUS + o->radius + (o->tree ? 1.05f : .25f)) return false;
    }
    return true;
}

static void place_bushes(Game *g)
{
    uint32_t saved_rng = g->rng; /* New scenery doesn't reroll later crops or aim choices. */
    for (int i = 0; i < BUSH_COUNT; ++i) {
        bool placed = false;
        for (int n = 0; n < 96 && !placed; ++n) {
            float x = ((random_next(g) >> 8) / 8388608.0f - 1) * INNER_RADIUS;
            float y = ((random_next(g) >> 8) / 8388608.0f - 1) * INNER_RADIUS;
            Vec2 p = {x, y};
            if ((placed = bush_fits(g, i, p))) g->bushes[i] = p;
        }
        for (int y = -16; y <= 16 && !placed; ++y)
            for (int x = -16; x <= 16 && !placed; ++x) {
                Vec2 p = {x * .25f, y * .25f};
                if ((placed = bush_fits(g, i, p))) g->bushes[i] = p;
            }
        if (!placed) {
            /* Guaranteed joint fallback, not an unchecked point in the random layout. */
            for (int j = 0; j < OBSTACLE_COUNT; ++j) g->obstacles[j] = safe_layout[j];
            g->bushes[0] = (Vec2){0, -.4f};
            g->bushes[1] = (Vec2){-2.5f, 0};
            break;
        }
    }
    g->rng = saved_rng;
}

void game_reset(Game *g, uint32_t seed)
{
    *g = (Game){0};
    g->phase = GAME_READY;
    g->rng = seed ? seed : 0x405ac781u;
    g->weight = START_WEIGHT;
    g->boss_weight = BOSS_START_WEIGHT;
    g->eat_slot = g->boss_slot = -1;
    g->player = (Pig){.pos = {-3.35f, 1.3f}, .face = {1, 0}, .energy = game_max_energy(g->weight)};
    g->boss = (Pig){.pos = {3.4f, -.4f}, .face = {-1, 0}, .energy = game_max_energy(g->boss_weight)};
    g->boss_mode = BOSS_PRESS;
    g->boss_cooldown = .35f;
    for (int i = 0; i < FOOD_COUNT; ++i) place_food(g, i);
    place_obstacles(g);
    place_bushes(g);
    g->bush_index = -1;
}

void game_begin(Game *g) { if (g->phase == GAME_READY) g->phase = GAME_RUNNING; }
float game_player_radius(const Game *g) { return .37f + .29f * growth_fraction(g->weight); }
float game_boss_radius(const Game *g) { return .37f + .29f * growth_fraction(g->boss_weight); }

bool game_in_outer_ring(Vec2 pos)
{
    float radius2 = dot(pos, pos);
    return radius2 > INNER_RADIUS * INNER_RADIUS && radius2 <= ARENA_RADIUS * ARENA_RADIUS;
}

bool game_dash_safe(float energy) { return energy >= UNSAFE_ENERGY; }

static int bush_at(const Game *g, Vec2 pos)
{
    for (int i = 0; i < BUSH_COUNT; ++i) {
        Vec2 delta = sub(pos, g->bushes[i]);
        if (dot(delta, delta) <= BUSH_RADIUS * BUSH_RADIUS) return i;
    }
    return -1;
}

bool game_bush_exposed(const Game *g) { return g->bush_alert; }
bool game_player_hidden(const Game *g)
{
    return g->phase == GAME_RUNNING && !g->ascended && g->bush_index >= 0 && g->bush_quiet && !g->bush_alert;
}

static void disturb_cover(Game *g)
{
    if (g->bush_index < 0) return;
    if (!g->bush_alert && g->bush_time == 0) g->bush_cooldown = BUSH_COOLDOWN;
    g->bush_alert = true;
    g->bush_quiet = false;
    g->bush_rest_time = 0;
}

/* One shared visit per player, never per bush. Arriving at a run is visible;
 * only begin the two-second budget once the feet actually stop. */
static void sense_cover(Game *g, GameInput input)
{
    int previous = g->bush_index;
    g->bush_index = bush_at(g, g->player.pos);
    g->bush_cooldown = tick(g->bush_cooldown);
    g->bush_quiet = false;
    if (g->bush_index < 0 || g->ascended) {
        g->bush_outside_time = fminf(BUSH_REARM_OUTSIDE, g->bush_outside_time + GAME_STEP);
        g->bush_rest_time = 0;
        if (g->bush_cooldown <= 0 && g->bush_outside_time >= BUSH_REARM_OUTSIDE - .0001f) {
            g->bush_time = 0;
            g->bush_alert = g->bush_rest_awarded = false;
        }
        return;
    }
    g->bush_outside_time = 0;
    if (g->bush_index != previous) g->bush_rest_time = 0;
    if (input.dash || input.follow_up || g->player.dash > 0 || g->player.stun > 0 ||
        len(sub(g->player.pos, g->boss.pos)) <= game_boss_melee_reach(g)) disturb_cover(g);
    if (g->bush_time >= BUSH_MAX_TIME - .0001f) g->bush_alert = true;
    g->bush_quiet = !g->bush_alert && dot(input.move, input.move) == 0 && len(g->player.drive) == 0 &&
        len(g->player.shove) == 0 && g->eat_slot < 0;
    if (!g->bush_alert && (g->bush_quiet || g->bush_time > 0)) {
        if (g->bush_time == 0) g->bush_cooldown = BUSH_COOLDOWN;
        g->bush_time = fminf(BUSH_MAX_TIME, g->bush_time + GAME_STEP);
    }
    g->bush_rest_time = g->bush_quiet ? fminf(BUSH_MAX_TIME, g->bush_rest_time + GAME_STEP) : 0;
}

/* Contacts have the last word, including at the exact reward frame. */
static void settle_cover(Game *g, GameInput input)
{
    int now = bush_at(g, g->player.pos);
    if (now != g->bush_index) {
        g->bush_index = now;
        g->bush_quiet = false;
        g->bush_rest_time = 0;
    }
    if (now < 0 || g->ascended) return;
    if (input.dash || input.follow_up || g->player.dash > 0 || g->player.stun > 0 ||
        len(sub(g->player.pos, g->boss.pos)) <= game_boss_melee_reach(g)) disturb_cover(g);
    if (!game_player_hidden(g) || g->bush_rest_awarded || g->time >= OVERTIME_START ||
        g->bush_rest_time < BUSH_MAX_TIME - .0001f) return;
    g->bush_rest_awarded = true; /* Consume even at full capacity; never bank a heal. */
    g->player.energy = fminf(game_max_energy(g->weight), g->player.energy + BUSH_ENERGY);
}

static int nearest_food(const Game *g, Vec2 pos, float range)
{
    int best = -1;
    for (int i = 0; i < FOOD_SLOT_COUNT; ++i) {
        float distance = len(sub(g->food[i].pos, pos));
        if (g->food[i].ripe && distance < range) {
            best = i;
            range = distance;
        }
    }
    return best;
}

static bool route_clear(const Game *g, Vec2 from, Vec2 to, float margin)
{
    Vec2 travel = sub(to, from);
    float length2 = dot(travel, travel);
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *o = &g->obstacles[i];
        if (o->broken) continue;
        Vec2 offset = sub(from, o->pos);
        float radius = o->radius + game_boss_radius(g) + margin;
        float t = length2 > .00001f ? clamp(-dot(offset, travel) / length2, 0, 1) : 0;
        if (len(add(offset, scale(travel, t))) >= radius) continue;
        if (len(offset) < radius && dot(offset, travel) > 0 && len(sub(to, o->pos)) > radius) continue;
        return false;
    }
    return true;
}

static bool inside_arena(Vec2 p)
{
    const float limit = ARENA_RADIUS - .35f;
    return dot(p, p) <= limit * limit;
}

static bool clear_charge(const Game *g, Vec2 from, Vec2 target)
{
    Vec2 delta = sub(target, from);
    float contact = game_player_radius(g) + game_boss_radius(g);
    float distance = len(delta);
    if (distance <= contact) return false;
    Vec2 end = add(from, scale(unit(delta), distance - contact + .045f));
    return route_clear(g, from, end, .025f);
}

static Vec2 steer(const Game *g, Vec2 target, bool attack)
{
    Vec2 pos = g->boss.pos;
    if (!attack && route_clear(g, pos, target, .10f)) return unit(sub(target, pos));
    if (attack && len(sub(pos, target)) > 1.55f && clear_charge(g, pos, target))
        return unit(sub(target, pos));

    enum { SIDES = 12, APPROACH_SIDES = 32, MAX_NODES = 1 + OBSTACLE_COUNT * SIDES + 3 * APPROACH_SIDES };
    static const float approach_radii[] = {1.63f, 1.85f, 2.35f};
    Vec2 nodes[MAX_NODES];
    float costs[MAX_NODES];
    int first[MAX_NODES];
    bool visited[MAX_NODES] = {0};
    int count = 1;
    nodes[0] = pos;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *o = &g->obstacles[i];
        if (o->broken) continue;
        float radius = o->radius + game_boss_radius(g) + .28f;
        for (int j = 0; j < SIDES; ++j) {
            float angle = 6.2831853f * j / SIDES;
            Vec2 p = add(o->pos, scale((Vec2){cosf(angle), sinf(angle)}, radius));
            if (inside_arena(p) && route_clear(g, p, p, .10f)) nodes[count++] = p;
        }
    }
    int goal_start = count;
    if (attack) {
        for (int j = 0; j < APPROACH_SIDES; ++j) {
            float angle = 6.2831853f * j / APPROACH_SIDES;
            Vec2 direction = {cosf(angle), sinf(angle)};
            for (int ring = 0; ring < 3; ++ring) {
                Vec2 p = add(target, scale(direction, approach_radii[ring]));
                if (inside_arena(p) && route_clear(g, p, p, .10f) && clear_charge(g, p, target))
                    nodes[count++] = p;
            }
        }
    } else nodes[count++] = target;
    for (int i = 0; i < count; ++i) { costs[i] = 1e9f; first[i] = -1; }
    costs[0] = 0;
    for (int i = 0; i < count; ++i) {
        int u = -1;
        for (int j = 0; j < count; ++j)
            if (!visited[j] && (u < 0 || costs[j] < costs[u])) u = j;
        if (u < 0 || costs[u] >= 1e9f) break;
        if (u >= goal_start && first[u] >= 0) return unit(sub(nodes[first[u]], pos));
        visited[u] = true;
        for (int j = 1; j < count; ++j) {
            if (visited[j] || !route_clear(g, nodes[u], nodes[j], .10f)) continue;
            float cost = costs[u] + len(sub(nodes[u], nodes[j]));
            if (cost < costs[j]) { costs[j] = cost; first[j] = u == 0 ? j : first[u]; }
        }
    }
    return (Vec2){0};
}

/* Circle into a clear lane between charges. A short local probe also gets us
 * moving when the full route has no reachable goal (e.g. against a tree). */
static Vec2 circle_opponent(const Game *g, Vec2 toward, float distance)
{
    Vec2 normal = distance > .01f ? scale(toward, 1 / distance) : g->boss.face;
    Vec2 side = {-normal.y, normal.x};
    Vec2 ideal = unit(add(side, scale(normal, clamp(distance - 2.75f, -2, 2))));
    Vec2 best = ideal;
    float best_score = -1e9f;
    for (int i = 0; i < 16; ++i) {
        float a = i * (6.2831853f / 16);
        Vec2 dir = {cosf(a), sinf(a)}, end = add(g->boss.pos, scale(dir, .90f));
        float score = dot(dir, ideal) + .26f * dot(dir, unit(g->boss.drive));
        score -= 3 * fmaxf(0, len(end) - INNER_RADIUS);
        if (!route_clear(g, g->boss.pos, end, -.02f)) score -= 10;
        if (score > best_score) { best_score = score; best = dir; }
    }
    return best;
}

static void clear_eating(Game *g)
{
    g->eat_slot = -1;
    g->eat_progress = 0;
}

static void begin_ascension(Game *g)
{
    Pig *p = &g->player;
    g->ascended = true;
    g->weight = GOAL_WEIGHT;
    g->pending = 0;
    g->opening_hits = g->combo_count = 0;
    g->boss.counter_window = 0;
    g->boss.tree_opening = false;
    g->combo_window = g->combo_notice = 0;
    p->energy = game_max_energy(g->weight);
    p->stun = p->recovery_delay = p->dash_notice = p->dash_spent = p->counter_window = 0;
    p->shove = (Vec2){0};
    p->impact = (Impact){0};
    clear_eating(g);
    signal_event(g, EVENT_NONE, 0);
    trace_event(g, (GameTrace){.kind = TRACE_ASCENDED});
}

static void try_ascension(Game *g)
{
    if (!g->ascended && g->weight + fminf(g->pending, DIGEST_RATE * GAME_STEP) >= GOAL_WEIGHT)
        begin_ascension(g);
}

static void spend_dash_energy(Pig *pig)
{
    float before = pig->energy;
    pig->energy = fmaxf(MIN_ACTIVE_ENERGY, before - DASH_COST);
    pig->dash_cooldown = DASH_COOLDOWN;
    pig->dash_spent = before - pig->energy;
    pig->dash_notice = DASH_NOTICE_TIME;
}

static TraceResult dash_stamina_reason(float energy)
{
    return energy >= DASH_COST ? TRY_UNSAFE : TRY_STAMINA;
}

static void trace_dash(Game *g, bool rival, TraceResult result, float cost)
{
    trace_event(g, (GameTrace){.kind = TRACE_DASH, .rival = rival,
        .dash = {result, rival ? g->boss.energy : g->player.energy, cost}});
}

static void player_intent(Game *g, GameInput input)
{
    Pig *p = &g->player;
    Vec2 move = unit(input.move);
    if (g->ascended) {
        if (dot(move, move) > 0) p->face = move;
        if (input.dash) {
            if (p->dash <= 0) {
                p->dash = ascended_motion.charge_duration;
                g->divine_contact = false;
                trace_dash(g, false, TRY_OK, 0);
            } else trace_dash(g, false, TRY_DASHING, 0);
        }
        if (p->dash > 0) accelerate_charge(p, ascended_motion);
        else steer_velocity(p, scale(move, ascended_motion.run_speed), ascended_motion);
        return;
    }
    Motion motion = pig_motion(g->weight);
    if (p->stun > 0) {
        if (input.dash) trace_dash(g, false, TRY_STUNNED, 0);
        steer_velocity(p, (Vec2){0}, motion);
        clear_eating(g);
        return;
    }
    if (p->dash <= 0) {
        if (len(move) > 0) p->face = move;
        if (input.dash && p->dash_cooldown > 0) {
            trace_dash(g, false, TRY_COOLDOWN, 0);
        } else if (input.dash && game_dash_safe(p->energy)) {
            spend_dash_energy(p);
            p->dash = motion.charge_duration;
            trace_dash(g, false, TRY_OK, p->dash_spent);
        } else if (input.dash) {
            TraceResult result = dash_stamina_reason(p->energy);
            signal_event(g, result == TRY_UNSAFE ? EVENT_UNSAFE : EVENT_DENIED, 1.1f);
            trace_dash(g, false, result, 0);
        }
    } else if (input.dash) trace_dash(g, false, TRY_DASHING, 0);
    if (p->dash > 0) {
        accelerate_charge(p, motion);
        clear_eating(g);
        return;
    }
    steer_velocity(p, scale(move, motion.run_speed), motion);
    bool stopped = !input.dash && len(move) == 0 && len(p->drive) == 0 && len(p->shove) == 0;
    int slot = stopped ? nearest_food(g, p->pos, .93f + game_player_radius(g) * .22f) : -1;
    if (slot < 0) {
        clear_eating(g);
        return;
    }
    if (g->eat_slot != slot) g->eat_progress = 0;
    g->eat_slot = slot;
    g->eat_progress += eat_step(g->food[slot].kind, g->weight);
    Vec2 to_food = unit(sub(g->food[slot].pos, p->pos));
    if (len(to_food) > 0) p->face = to_food;
    if (g->eat_progress >= 1) {
        take_food(g, slot, true);
        clear_eating(g);
        try_ascension(g);
    }
}

static void boss_recover(Game *g, float seconds)
{
    g->boss_mode = BOSS_RECOVER;
    g->boss_timer = seconds;
    g->boss_eat_progress = 0;
    g->boss.dash = 0;
    g->boss_returning = false;
}

float game_boss_melee_reach(const Game *g)
{
    return game_player_radius(g) + game_boss_radius(g) + .65f;
}

static Vec2 aim_line(Vec2 dir, float offset)
{
    if (offset == 0) return dir;
    float c = cosf(offset), s = sinf(offset);
    return (Vec2){dir.x * c - dir.y * s, dir.x * s + dir.y * c};
}

/* Estimate the first contact of a committed charge from rest. This selects a
 * tell, not a hit: movement and the actual normal speed still decide openings. */
static float bait_impact(const Game *g, Vec2 dir, Vec2 to, float distance, Motion m, float reach)
{
    float first = reach, speed = 0;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *o = &g->obstacles[i];
        if (o->broken) continue;
        Vec2 rel = sub(o->pos, g->boss.pos);
        float along = dot(rel, dir), side = rel.x * dir.y - rel.y * dir.x;
        float radius = o->radius + game_boss_radius(g);
        if (along <= 0 || fabsf(side) >= radius) continue;
        float chord = sqrtf(radius * radius - side * side);
        float entry = along - chord;
        if (entry > first) continue;
        first = entry;
        speed = 0;
        if (entry <= 0 || dot(rel, to) <= distance * distance ||
            entry < distance - game_player_radius(g) - game_boss_radius(g) + .05f) continue;
        speed = fminf(m.charge_speed, sqrtf(2 * m.charge_acceleration * entry)) * chord / radius;
    }
    return speed;
}

static float choose_aim_offset(Game *g, Vec2 to, float distance)
{
    if (!g->ascended && !g->boss_enraged && !g->boss_returning && distance > .01f) {
        Motion m = pig_motion(g->boss_weight);
        float reach = m.charge_speed * (m.charge_duration - .5f * m.charge_speed / m.charge_acceleration);
        Vec2 dir = unit(to);
        /* Never roll away from an existing bait line. Allow some tolerance for
         * the physics timestep; only new lines need a positive impact margin. */
        if (bait_impact(g, dir, to, distance, m, reach + m.charge_speed * GAME_STEP) >= BOSS_SOFT_SPEED - .5f) return 0;
        float left = bait_impact(g, aim_line(dir, -BOSS_AIM_DEVIATION), to, distance, m, reach);
        float right = bait_impact(g, aim_line(dir, BOSS_AIM_DEVIATION), to, distance, m, reach);
        if (fmaxf(left, right) >= BOSS_SOFT_SPEED + .5f) {
            /* Even the opener can reveal the mechanic in this particular lane. */
            return ((random_next(g) >> 8) % 3 != 0) ? (left > right ? -BOSS_AIM_DEVIATION : BOSS_AIM_DEVIATION) : 0;
        }
    }
    unsigned roll = g->boss_has_charged ? (random_next(g) >> 8) % 12 : 2;
    return roll == 0 ? -BOSS_AIM_DEVIATION : roll == 1 ? BOSS_AIM_DEVIATION : 0;
}

static void boss_aim(Game *g, Vec2 to, float distance)
{
    g->boss_lock_time = game_aim_lock(g); /* Don't unlock the visible lane if rage expires mid-windup. */
    g->boss_mode = BOSS_AIM;
    g->boss_timer = AIM_TIME;
    g->boss_aim_distance = distance;
    g->boss_aim_offset = choose_aim_offset(g, to, distance);
    if (distance > .01f) g->boss.face = aim_line(unit(to), g->boss_aim_offset);
    trace_event(g, (GameTrace){.kind = TRACE_DASH_AIM, .rival = true, .aim_distance = distance});
}

static void boss_intent(Game *g)
{
    Pig *b = &g->boss;
    Motion motion = boss_motion(g);
    Vec2 to = sub(g->player.pos, b->pos);
    float distance = len(to);
    Vec2 desired = {0};
    float reserve = b->energy / game_max_energy(g->boss_weight);
    if (b->stun > 0) {
        steer_velocity(b, desired, motion);
        return;
    }

    if (g->boss_challenge_pending) {
        g->boss_challenge_pending = false;
        g->boss_mode = BOSS_CHALLENGE;
        g->boss_timer = BOSS_CHALLENGE_TIME;
    }
    if (g->boss_mode == BOSS_EAT && (g->ascended || b->counter_window > 0 || g->time >= OVERTIME_START)) {
        g->boss_mode = BOSS_PRESS;
        g->boss_eat_progress = 0;
    }
    bool hidden = game_player_hidden(g);
    if (hidden && (g->boss_mode == BOSS_PRESS || g->boss_mode == BOSS_FORAGE || g->boss_mode == BOSS_PIVOT ||
                   (g->boss_mode == BOSS_AIM && g->boss_timer > game_aim_lock(g)))) {
        /* Lost sight: brake instead of tracking. Already locked lanes, swings and
         * physical charges still complete, with ordinary contact resolution. */
        g->boss_mode = BOSS_PRESS;
        g->boss_returning = false;
        steer_velocity(b, desired, motion);
        return;
    }
    switch (g->boss_mode) {
    case BOSS_MELEE_WINDUP:
        /* Both swings keep the shown facing. Resolve after movement/contact so
         * a last-step dodge or interrupt counts before the swing lands. */
        break;
    case BOSS_CHALLENGE:
        if (!hidden && distance > .01f) b->face = unit(to);
        if (g->boss_timer <= 0) g->boss_mode = BOSS_PRESS;
        break;
    case BOSS_PIVOT:
        /* Plant the front feet first, then turn along the shortest arc. */
        if (distance > .01f && g->boss_timer < BOSS_PIVOT_TIME * .8f) {
            float cross = b->face.x * to.y - b->face.y * to.x;
            float turn = atan2f(cross, dot(b->face, to));
            float step = GAME_STEP * 9.0f;
            float angle = atan2f(b->face.y, b->face.x) + clamp(turn, -step, step);
            b->face = (Vec2){cosf(angle), sinf(angle)};
        }
        if (g->boss_timer <= 0) boss_aim(g, to, distance);
        break;
    case BOSS_AIM:
        if (g->boss_timer > game_aim_lock(g) && distance > .01f) {
            /* Lead using the visible movement, not the player's future input. */
            float gap = distance - game_player_radius(g) - game_boss_radius(g);
            float flight = game_aim_lock(g) + clamp(g->boss_enraged ? charge_flight(motion, gap) : gap / motion.charge_speed, 0, .28f);
            Vec2 lead = add(to, scale(g->player.drive, flight));
            if (len(lead) > .01f) b->face = aim_line(unit(lead), g->boss_aim_offset);
            g->boss_aim_distance = distance;
            /* Reject cover in front before showing a committed lane, not a rock behind the target. */
            if (!g->boss_enraged && !g->boss_returning && g->boss_timer <= game_aim_lock(g) + GAME_STEP) {
                float run = fmaxf(.15f, distance - game_player_radius(g) - game_boss_radius(g) + .045f);
                if (!route_clear(g, b->pos, add(b->pos, scale(b->face, run)), .025f)) {
                    trace_dash(g, true, TRY_BLOCKED, 0);
                    g->boss_mode = BOSS_PRESS;
                    g->boss_cooldown = .18f;
                    break;
                }
            }
        }
        if (g->boss_timer <= 0) {
            if (!game_dash_safe(b->energy)) {
                trace_dash(g, true, dash_stamina_reason(b->energy), 0);
                boss_recover(g, .4f);
                break;
            }
            float aim_distance = g->boss_aim_distance > 0 ? g->boss_aim_distance : distance;
            float duration = motion.charge_duration;
            float reach = fminf(aim_distance, charge_distance(motion, duration));
            Vec2 end = add(b->pos, scale(b->face, fmaxf(.15f, reach - game_player_radius(g) - game_boss_radius(g) + .045f)));
            float lane = game_player_radius(g) + game_boss_radius(g) + CHARGE_GRAZE;
            Vec2 arrival = add(to, scale(g->player.drive, clamp(charge_flight(motion, distance - lane), 0, .25f)));
            bool dodged = dot(arrival, b->face) < 0 || fabsf(arrival.x * b->face.y - arrival.y * b->face.x) > lane + .35f;
            /* Only the more agile enraged opener can decline a missed line. */
            if (g->boss_enraged && !g->boss_returning && ((!hidden && dodged) || !route_clear(g, b->pos, end, .025f))) {
                trace_dash(g, true, TRY_BLOCKED, 0);
                g->boss_mode = BOSS_PRESS;
                g->boss_cooldown = .18f;
                break;
            }
            g->boss_mode = BOSS_DASH;
            g->boss_has_charged = true;
            g->boss_timer = b->dash = duration;
            spend_dash_energy(b);
            trace_dash(g, true, TRY_OK, b->dash_spent);
            accelerate_charge(b, motion);
            return;
        }
        break;
    case BOSS_DASH:
        if (g->boss_timer <= 0) {
            if (!hidden && g->boss_enraged && !g->boss_returning && dot(to, b->face) <= 0 &&
                distance <= BOSS_CHARGE_RANGE && game_dash_safe(b->energy)) {
                g->boss_returning = true;
                g->boss_mode = BOSS_PIVOT;
                g->boss_timer = BOSS_PIVOT_TIME;
            } else boss_recover(g, lerp(.62f, .88f, growth_fraction(g->boss_weight)));
        } else {
            accelerate_charge(b, motion);
            return;
        }
        break;
    case BOSS_RECOVER:
        if (g->boss_timer <= 0) {
            g->boss_mode = BOSS_PRESS;
            g->boss_cooldown = .20f;
        }
        break;
    case BOSS_EAT:
        if (g->boss_slot >= 0 && g->food[g->boss_slot].ripe) {
            g->boss_eat_progress += eat_step(g->food[g->boss_slot].kind, g->boss_weight);
            if (g->boss_eat_progress < 1) break;
            take_food(g, g->boss_slot, false);
            g->boss_meal_cooldown = 7.0f;
            g->boss_cooldown = .35f;
        }
        g->boss_mode = BOSS_PRESS;
        g->boss_eat_progress = 0;
        break;
    case BOSS_FORAGE:
    case BOSS_PRESS: {
        /* Don't walk off the punish window to start another move or eat the drop. */
        if (!g->ascended && b->counter_window > 0) { g->boss_mode = BOSS_PRESS; break; }
        bool refuel = reserve < (g->boss_mode == BOSS_FORAGE ? .65f : .55f);
        bool snack = game_max_energy(g->boss_weight) - b->energy >= 3.5f && distance > 2.1f;
        if (g->boss_mode == BOSS_FORAGE && g->boss_timer <= 0) g->boss_meal_cooldown = 3.0f;
        bool may_eat = !g->ascended && g->time < OVERTIME_START && g->boss_meal_cooldown <= 0;
        int slot = may_eat && (refuel || snack) ? nearest_food(g, b->pos, refuel ? 5.0f : 1.9f) : -1;
        bool close_attack = !g->ascended && g->player.stun <= 0 &&
            g->boss_melee_cooldown <= 0 && b->dash_cooldown > 1.2f && reserve >= .32f && distance < 2.8f;
        bool charge = g->boss_cooldown <= 0 && b->dash_cooldown <= 0 && game_dash_safe(b->energy) &&
            distance < BOSS_CHARGE_RANGE && (distance < 1.55f || clear_charge(g, b->pos, g->player.pos));
        if (charge && (!refuel || slot < 0 || (distance < 2.5f && reserve > .32f))) {
            boss_aim(g, to, distance);
        } else if (close_attack && distance <= game_boss_melee_reach(g) - .10f &&
                   route_clear(g, b->pos, g->player.pos, -.32f)) {
            b->face = unit(to);
            g->boss_mode = BOSS_MELEE_WINDUP;
            g->boss_melee_swing = 1;
            g->boss_timer = BOSS_MELEE_WINDUP_TIME;
            g->boss_melee_cooldown = BOSS_MELEE_COOLDOWN;
        } else if (slot >= 0) {
            g->boss_slot = slot;
            if (g->boss_mode != BOSS_FORAGE) g->boss_timer = refuel ? 2.2f : 1.1f;
            g->boss_mode = BOSS_FORAGE;
            Vec2 food = g->food[slot].pos;
            Vec2 target = sub(food, scale(unit(food), .66f));
            if (len(sub(food, b->pos)) < .85f && (!game_in_outer_ring(b->pos) || len(sub(target, b->pos)) < .24f)) {
                g->boss_mode = BOSS_EAT;
                g->boss_eat_progress = 0;
                if (len(sub(food, b->pos)) > .01f) b->face = unit(sub(food, b->pos));
            } else {
                desired = steer(g, target, false);
                if (len(desired) < .01f) desired = circle_opponent(g, to, distance);
                desired = scale(desired, motion.run_speed);
            }
        } else {
            g->boss_mode = BOSS_PRESS;
            /* Close straight after a charge, then make room for a run-up. Side
             * steps are for blocked routes, not the default way to wait. */
            bool navigate = false;
            if (b->dash_cooldown > .35f && game_in_outer_ring(g->player.pos)) {
                Vec2 guard = scale(unit(g->player.pos), INNER_RADIUS - .85f);
                float gap = len(sub(guard, b->pos));
                if (gap > .18f) {
                    navigate = true;
                    desired = scale(steer(g, guard, false), fminf(1, gap));
                }
            } else if (distance > 1.55f && !clear_charge(g, b->pos, g->player.pos)) {
                navigate = true;
                desired = steer(g, g->player.pos, true);
            } else {
                float spacing = close_attack ? game_boss_melee_reach(g) - .44f :
                    lerp(3.15f, 1.35f, clamp(b->dash_cooldown / DASH_COOLDOWN, 0, 1));
                float pace = clamp((distance - spacing) * 1.25f, -.50f, 1);
                desired = scale(unit(to), pace);
                Vec2 step = add(b->pos, scale(desired, .65f));
                if ((!inside_arena(step) && dot(step, step) >= dot(b->pos, b->pos)) ||
                    !route_clear(g, b->pos, step, -.02f)) desired = (Vec2){0};
            }
            if (navigate && len(desired) < .01f) desired = circle_opponent(g, to, distance);
            desired = scale(desired, motion.run_speed);
            if (distance > .01f) b->face = unit(to);
        }
        if (g->boss_mode == BOSS_FORAGE && len(desired) > .01f) b->face = unit(desired);
        break;
    }
    }
    steer_velocity(b, desired, motion);
}

typedef struct {
    const Obstacle *obstacle;
    Vec2 pos, normal;
    float speed;
} TerrainImpact;

static TerrainImpact move_pig(Game *g, Pig *pig, float radius, bool smash)
{
    const float edge = ARENA_RADIUS - .25f;
    float limit2 = fmaxf(edge * edge, dot(pig->pos, pig->pos));
    Vec2 next = add(pig->pos, scale(pig->drive, GAME_STEP));
    float next2 = dot(next, next);
    if (next2 > limit2) {
        Vec2 normal = scale(next, 1 / sqrtf(next2));
        next = scale(normal, sqrtf(limit2));
        pig->drive = sub(pig->drive, scale(normal, fmaxf(0, dot(normal, pig->drive))));
    }
    pig->pos = add(next, scale(pig->shove, GAME_STEP));
    bool player = pig == &g->player;
    bool ring_out = player && !g->ascended && g->ring_out_shove &&
        dot(next, pig->shove) > 0 && dot(pig->pos, pig->pos) > ARENA_RADIUS * ARENA_RADIUS;
    pig->shove = approach(pig->shove, (Vec2){0}, 19 * GAME_STEP);
    TerrainImpact crash = {0};
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        Obstacle *ob = &g->obstacles[i];
        if (ob->broken) continue;
        Vec2 delta = sub(pig->pos, ob->pos);
        float distance = len(delta), space = radius + ob->radius;
        if (distance >= space) continue;
        Vec2 normal = distance > .001f ? scale(delta, 1.0f / distance) : scale(pig->face, -1);
        float impact = dot(normal, pig->drive);
        if (smash && pig->dash > 0 && impact < -.05f) {
            ob->broken = true;
            pig->impact = (Impact){.pos = add(ob->pos, scale(normal, ob->radius)), .direction = scale(normal, -1),
                .time = IMPACT_NOTICE_TIME, .kind = IMPACT_BREAK, .tree = ob->tree};
            trace_event(g, (GameTrace){.kind = TRACE_TERRAIN, .terrain = {.slot = i, .kind = IMPACT_BREAK, .speed = -impact}});
            continue;
        }
        if (player) g->ring_out_shove = ring_out = false;
        pig->pos = add(ob->pos, scale(normal, space));
        if (impact < 0) pig->drive = sub(pig->drive, scale(normal, impact));
        float push = dot(normal, pig->shove);
        if (push < 0) pig->shove = sub(pig->shove, scale(normal, push));
        if (pig->dash > 0 && -impact > fmaxf(3.3f, crash.speed))
            crash = (TerrainImpact){ob, add(ob->pos, scale(normal, ob->radius)), normal, -impact};
    }
    if (player && dot(pig->shove, pig->shove) == 0) g->ring_out_shove = false;
    if (ring_out) { g->phase = GAME_LOST; g->end = END_RING_OUT; }
    return crash;
}

static void terrain_hit(Game *g, Pig *pig, TerrainImpact hit)
{
    bool player = pig == &g->player;
    float pending_loss = 0, opening = 0;
    Impact impact = {.pos = hit.pos, .direction = hit.normal, .time = IMPACT_NOTICE_TIME, .kind = IMPACT_WALL};
    pig->dash = 0;
    if (hit.speed >= TERRAIN_HARD_SPEED) {
        float *weight = player ? &g->weight : &g->boss_weight;
        float *pending = player ? &g->pending : &g->boss_pending;
        float floor = player ? PLAYER_MIN_WEIGHT : BOSS_MIN_WEIGHT;
        float speed = clamp((hit.speed - TERRAIN_HARD_SPEED) /
            (pig_motion(*weight).charge_speed - TERRAIN_HARD_SPEED), 0, 1);
        float before = *weight, mass = clamp(before / GOAL_WEIGHT, 0, 1);
        *weight = fmaxf(floor, before * (1 - lerp(.12f, .16f, speed)));
        pig->energy = fminf(pig->energy, game_max_energy(*weight));
        pending_loss = *pending;
        *pending = 0;
        pig->drive = (Vec2){0};
        pig->shove = scale(hit.normal, lerp(1.5f, 3.0f, mass));
        pig->stun = lerp(.36f, .90f, mass) * lerp(.85f, 1, speed);
        opening = player ? TERRAIN_OPENING_TIME : BOSS_HARD_OPENING_TIME;
        int slot = (int)(hit.obstacle - g->obstacles);
        if (hit.obstacle->tree && g->fruit_dropped_at[slot] == 0) {
            g->fruit_dropped_at[slot] = g->time;
            g->food[FOOD_COUNT + slot] = (Food){.pos = add(hit.pos, scale(hit.normal, .72f)), .kind = APPLE, .ripe = true};
        }
        impact.weight_loss = before - *weight;
        if (player) {
            clear_eating(g);
            signal_event(g, EVENT_NONE, 0);
        }
    } else {
        pig->stun = fmaxf(pig->stun, .12f);
        if (!player && !g->ascended && !g->boss_enraged && !g->boss_returning && hit.speed >= BOSS_SOFT_SPEED)
            opening = BOSS_SOFT_OPENING_TIME;
    }
    if (opening > 0) {
        if (player) pig->counter_window = fmaxf(pig->counter_window, opening);
        else if (pig->counter_window <= 0) {
            g->opening_hits = 0;
            pig->counter_window = opening;
        } else pig->counter_window = fminf(pig->counter_window, opening);
        pig->tree_opening = impact.tree = hit.obstacle->tree;
        impact.kind = IMPACT_COUNTER;
    }
    if (!player) boss_recover(g, fmaxf(pig->stun, opening * .5f));
    pig->impact = impact;
    trace_event(g, (GameTrace){.kind = TRACE_TERRAIN, .rival = !player,
        .terrain = {(int)(hit.obstacle - g->obstacles), impact.kind, hit.speed, impact.weight_loss, pending_loss, opening}});
}

/* Strength already includes closing speed and the square root of the mass ratio. */
static float impact_damage(ImpactKind kind, float strength, float mass_ratio)
{
    if (kind == IMPACT_GRAZE) return .16f * strength;
    if (kind == IMPACT_DIVINE) return 3.0f + 1.8f * strength;
    if (kind == IMPACT_COMBO) return 4.0f + fminf(2.0f, .8f * strength);
    /* Only solid contact transfers the extra load of the heavier body. Limit
     * leverage, not damage: a faster or more direct hit still matters. */
    float leverage = clamp(1 + 1.20f * (mass_ratio - 1), 1, 3.2f);
    return 1.43f * strength * leverage;
}

static float impact_strength(float speed, float attacker_weight, float defender_weight)
{
    return speed * charge_impact_scale * sqrtf(attacker_weight / defender_weight);
}

static float terrain_boost(const Pig *defender)
{
    return defender->counter_window > 0 && !defender->tree_opening ? TERRAIN_COUNTER_BOOST : 1.0f;
}

float game_charge_reach(const Game *g)
{
    if (g->boss_mode != BOSS_AIM && g->boss_mode != BOSS_DASH) return 0;
    Motion m = boss_motion(g);
    float time = g->boss_mode == BOSS_AIM ? m.charge_duration : g->boss_timer;
    float speed = g->boss_mode == BOSS_AIM ? 0 : fmaxf(0, dot(g->boss.drive, g->boss.face));
    float ramp = fminf(time, fabsf(m.charge_speed - speed) / m.charge_acceleration);
    float end_speed = speed + copysignf(m.charge_acceleration * ramp, m.charge_speed - speed);
    /* Fixed-step movement uses the end-of-step speed. Include one step of margin. */
    return .5f * (speed + end_speed) * ramp + m.charge_speed * (time - ramp) + end_speed * GAME_STEP;
}

bool game_charge_lethal(const Game *g)
{
    bool aiming = g->boss_mode == BOSS_AIM;
    if (g->phase != GAME_RUNNING || g->ascended || (!aiming && g->boss_mode != BOSS_DASH)) return false;
    Motion m = boss_motion(g);
    Vec2 face = g->boss.face, offset = sub(g->player.pos, g->boss.pos);
    Vec2 drive = aiming ? (Vec2){0} : g->boss.drive;
    Vec2 drift = sub(g->boss.shove, add(g->player.drive, g->player.shove));
    float contact = game_player_radius(g) + game_boss_radius(g), lane = contact + CHARGE_GRAZE;
    /* Hold the visible lane and target velocity constant. Sample the same
     * acceleration steps as the charge, not a full-speed hit at any distance. */
    for (float t = aiming ? m.charge_duration : tick(g->boss_timer); t > 0; t = tick(t)) {
        drive = approach(drive, scale(face, m.charge_speed), m.charge_acceleration * GAME_STEP);
        Vec2 relative = add(drive, drift);
        offset = sub(offset, scale(relative, GAME_STEP));
        float distance = len(offset);
        if (distance >= lane || dot(face, offset) <= 0) continue;
        float speed = len(relative), closing = dot(relative, unit(offset));
        if (speed <= 3 || closing <= 0) continue;
        float transfer = 1;
        if (distance > contact) {
            float lateral = fabsf(offset.x * relative.y - offset.y * relative.x) / speed;
            if (lateral < contact) continue;
            transfer = .25f * clamp((lane - lateral) / CHARGE_GRAZE, 0, 1);
        }
        ImpactKind kind = distance <= contact && closing >= .65f * speed ? IMPACT_HIT : IMPACT_GRAZE;
        float strength = impact_strength(closing * transfer, g->boss_weight, g->weight);
        if (kind == IMPACT_HIT) strength *= terrain_boost(&g->player);
        return g->player.energy <= impact_damage(kind, strength, g->boss_weight / g->weight);
    }
    return false;
}

/* Consume any drive into the hit first; the rest is external knockback.
 * Their sum changes by exactly delta_speed along normal, never tangentially. */
static void apply_contact_impulse(Pig *pig, Vec2 normal, float delta_speed)
{
    float brake = fminf(delta_speed, fmaxf(0, -dot(pig->drive, normal)));
    pig->drive = add(pig->drive, scale(normal, brake));
    pig->shove = add(pig->shove, scale(normal, delta_speed - brake));
}

static void ram_stun(Pig *pig, float strength, float weight)
{
    float brace = clamp(pig->energy / game_max_energy(weight), 0, 1);
    float duration = strength / (strength + 8) * lerp(.72f, .52f, brace);
    pig->dash = 0;
    pig->stun = fmaxf(pig->stun, duration);
}

static void take_hit_energy(Game *g, Pig *pig, Impact impact, float damage, float strength, bool clash)
{
    bool rival = pig == &g->boss;
    bool counter = rival && !g->ascended && pig->counter_window > 0 &&
        (impact.kind == IMPACT_HIT || impact.kind == IMPACT_COMBO);
    if (counter && g->opening_hits == 0) damage += OPENING_FIRST_BONUS;
    float before = pig->energy;
    pig->energy = fmaxf(0, before - damage);
    impact.energy_loss = before - pig->energy;
    impact.time = IMPACT_NOTICE_TIME;
    if (counter && impact.energy_loss > 0) {
        impact.opening_hit = ++g->opening_hits;
        if (g->opening_hits == OPENING_HIT_LIMIT) {
            pig->counter_window = 0;
            pig->tree_opening = false;
            g->combo_window = 0;
        }
        if (g->opening_hits == 1 && !g->boss_enraged) {
            g->boss_enraged = true;
            g->boss_rage_left = BOSS_RAGE_TIME;
            g->boss_challenge_pending = true;
        }
    }
    pig->impact = impact;
    if (!rival && impact.energy_loss > 0) disturb_cover(g);
    float pending_loss = clash || impact.kind == IMPACT_GRAZE || impact.kind == IMPACT_MELEE ? 0 :
        rival ? g->boss_pending : g->pending;
    trace_event(g, (GameTrace){.kind = TRACE_HIT, .rival = rival, .hit = {impact, damage, strength, pending_loss, clash}});
}

static void resolve_boss_melee(Game *g)
{
    Pig *p = &g->player, *b = &g->boss;
    if (g->boss_mode != BOSS_MELEE_WINDUP || g->boss_timer > 0) return;
    Vec2 to = sub(p->pos, b->pos);
    bool hit = !g->ascended && b->counter_window <= 0 && b->stun <= 0 && p->stun <= 0 &&
        len(to) <= game_boss_melee_reach(g) && dot(unit(to), b->face) >= cosf(BOSS_MELEE_HALF_ANGLE) &&
        route_clear(g, b->pos, p->pos, -.32f);
    if (hit) {
        /* A tap costs stamina only: no ram impulse, stun, dash interruption or spilled food. */
        float damage = g->boss_melee_swing == 1 ? 4.0f : 3.0f;
        Impact impact = {.pos = sub(p->pos, scale(unit(to), game_player_radius(g))),
            .direction = b->face, .kind = IMPACT_MELEE, .combo = g->boss_melee_swing};
        take_hit_energy(g, p, impact, damage, 0, false);
        ++g->hits;
        p->recovery_delay = fmaxf(p->recovery_delay, 1);
        clear_eating(g);
        signal_event(g, EVENT_HIT, 1.0f);
        if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
        if (g->boss_melee_swing == 1 && p->energy > 0) {
            g->boss_melee_swing = 2;
            g->boss_timer = BOSS_MELEE_REPEAT_TIME;
            return;
        }
    }
    boss_recover(g, .42f);
}

static void player_hit(Game *g, Impact impact, float strength)
{
    Pig *p = &g->player;
    ++g->hits;
    ram_stun(p, strength, g->weight);
    float damage = impact_damage(impact.kind, strength, g->boss_weight / g->weight);
    take_hit_energy(g, p, impact, damage, strength, false);
    if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
    clear_eating(g);
    bool spilled = impact.kind != IMPACT_GRAZE && g->pending > 0;
    if (spilled) g->pending = 0;
    signal_event(g, spilled ? EVENT_SPILLED : EVENT_HIT, 1.65f);
}

static void boss_hit(Game *g, Impact impact, float strength)
{
    Pig *b = &g->boss;
    Vec2 dir = impact.direction;
    bool ram = impact.kind == IMPACT_HIT || impact.kind == IMPACT_GRAZE;
    if (ram) ram_stun(b, strength, g->boss_weight);
    take_hit_energy(g, b, impact, impact_damage(impact.kind, strength, g->weight / g->boss_weight), strength, false);
    if (impact.kind != IMPACT_GRAZE) g->boss_pending = 0;
    if (!ram) {
        b->shove = scale(dir, strength);
        b->drive = sub(b->drive, scale(dir, fminf(0, dot(b->drive, dir))));
        b->stun = fmaxf(b->stun, impact.combo ? .16f : .36f);
    }
    if (g->boss_mode == BOSS_AIM) trace_dash(g, true, TRY_INTERRUPTED, 0);
    boss_recover(g, ram ? b->stun : fmaxf(impact.combo ? .35f : .92f, b->stun));
}

TraceResult game_follow_up_status(const Game *g)
{
    if (!game_follow_up_unlocked(g)) return TRY_NO_OPENING;
    if (g->player.stun > 0) return TRY_STUNNED;
    if (!g->ascended && g->opening_tap_cooldown > 0) return TRY_COOLDOWN;
    float reach = game_player_radius(g) + game_boss_radius(g) + (g->ascended ? .95f : .90f);
    if (len(sub(g->boss.pos, g->player.pos)) > reach) return TRY_OUT_OF_RANGE;
    return route_clear(g, g->player.pos, g->boss.pos, -.32f) ? TRY_OK : TRY_BLOCKED;
}

static bool follow_up_hit(Game *g, Vec2 dir, float distance, float contact)
{
    Pig *p = &g->player, *b = &g->boss;
    bool ascended = g->ascended;
    TraceResult result = game_follow_up_status(g);
    if (result != TRY_OK) {
        trace_event(g, (GameTrace){.kind = TRACE_COMBO_REJECTED, .combo_rejection = result});
        return false;
    }
    if (g->combo_window <= 0) g->combo_count = 0;
    if (g->combo_count < 99) ++g->combo_count;
    if (!ascended) g->opening_tap_cooldown = OPENING_TAP_COOLDOWN;
    g->combo_window = COMBO_TAP_WINDOW;
    g->combo_notice = COMBO_NOTICE_TIME;
    if (p->dash <= 0) p->face = dir;
    clear_eating(g);
    Impact impact = {.pos = add(b->pos, scale(dir, -game_boss_radius(g))), .direction = dir,
        .kind = ascended ? IMPACT_DIVINE : IMPACT_COMBO, .combo = g->combo_count};
    float build = fminf((float)g->combo_count, 4);
    float strength = ascended ? (g->combo_count % 3 == 0 ? 12.0f : 3.1f + .48f * build) :
        (.70f + .24f * build) * sqrtf(g->weight / g->boss_weight) * terrain_boost(b);
    boss_hit(g, impact, strength);
    if (ascended && distance < contact + CHARGE_GRAZE) g->divine_contact = true;
    return true;
}

static float divine_charge_contact(const Pig *pig, Vec2 normal, float distance, float contact, ImpactKind *kind)
{
    *kind = IMPACT_GRAZE;
    if (pig->dash <= 0) return 0;
    float speed = len(pig->drive), closing = dot(pig->drive, normal);
    if (speed <= 3 || closing <= .01f) return 0;
    if (distance < contact) {
        if (closing >= .65f * speed) *kind = IMPACT_HIT;
        return fmaxf(closing, speed * .25f);
    }
    float lateral = distance * sqrtf(fmaxf(0, 1 - (closing / speed) * (closing / speed)));
    if (lateral < contact) return 0;
    return speed * .25f * clamp((contact + CHARGE_GRAZE - lateral) / CHARGE_GRAZE, 0, 1);
}

static void clash(Game *g, bool follow_up)
{
    Pig *p = &g->player, *b = &g->boss;
    Vec2 delta = sub(b->pos, p->pos);
    float player_radius = game_player_radius(g);
    float distance = len(delta), contact = player_radius + game_boss_radius(g);
    Vec2 dir = distance > .001f ? scale(delta, 1.0f / distance) : (Vec2){1, 0};
    bool ascended = g->ascended;
    bool near = distance < contact + CHARGE_GRAZE;
    if (!near) g->divine_contact = false;
    float mass_ratio = g->weight / g->boss_weight;
    bool vulnerable_at_edge = g->weight < g->boss_weight && game_in_outer_ring(p->pos) && dot(p->pos, dir) < 0;
    if (distance < contact) {
        float player_share = ascended ? 0 : 1.0f / (1.0f + mass_ratio);
        p->pos = sub(p->pos, scale(dir, (contact - distance) * player_share));
        b->pos = add(b->pos, scale(dir, (contact - distance) * (1 - player_share)));
    }
    if (follow_up && follow_up_hit(g, dir, distance, contact)) return;
    if (!near) return;
    Vec2 point = add(p->pos, scale(dir, player_radius + .5f * fmaxf(0, distance - contact)));
    Impact on_player = {.pos = point, .direction = scale(dir, -1)};
    Impact on_boss = {.pos = point, .direction = dir};
    if (ascended) {
        float player_speed = divine_charge_contact(p, dir, distance, contact, &on_boss.kind);
        float boss_speed = divine_charge_contact(b, on_player.direction, distance, contact, &on_player.kind);
        if (!g->divine_contact && player_speed > 0) {
            on_boss.kind = IMPACT_DIVINE;
            boss_hit(g, on_boss, 5.2f + .55f * player_speed);
            g->divine_contact = true;
        } else if (boss_speed > 0) {
            b->drive = sub(b->drive, scale(dir, fminf(0, dot(b->drive, dir))));
            b->shove = scale(dir, 2);
            boss_recover(g, .46f);
        }
        return;
    }
    Vec2 vp = add(p->drive, p->shove), vb = add(b->drive, b->shove);
    Vec2 relative = sub(vp, vb);
    float closing = dot(relative, dir), speed = len(relative);
    if (closing <= .0001f) return;
    float p_in = p->dash > 0 && dot(p->face, dir) > 0 ? fmaxf(0, dot(vp, dir)) : 0;
    float b_in = b->dash > 0 && dot(b->face, dir) < 0 ? fmaxf(0, -dot(vb, dir)) : 0;
    float transfer = 1;
    bool solid = distance <= contact;
    if (!solid) {
        if (p_in + b_in <= 0 || speed <= 3) return;
        /* Only a trajectory that misses the actual body can clip the graze
         * margin. A future solid hit must not be consumed a frame early. */
        float lateral = distance * sqrtf(fmaxf(0, 1 - (closing / speed) * (closing / speed)));
        if (lateral < contact) return;
        transfer = .25f * clamp((contact + CHARGE_GRAZE - lateral) / CHARGE_GRAZE, 0, 1);
    }
    /* J = (1+e) * v_close / (1/m1+1/m2), e=.10. No impulse if separating;
     * same J for both bodies, including gentle, non-attacking contact. */
    float impulse = 1.10f * closing * transfer / (1 / g->weight + 1 / g->boss_weight);
    apply_contact_impulse(p, on_player.direction, impulse / g->weight);
    apply_contact_impulse(b, dir, impulse / g->boss_weight);
    g->ring_out_shove = false;
    if (p_in + b_in <= 0 || speed <= 3) return;
    on_player.kind = on_boss.kind = solid && closing >= .65f * speed ? IMPACT_HIT : IMPACT_GRAZE;
    /* Allocate the closing speed once between committed attackers. A fleeing
     * target reduces it; an opposing charge contributes its own share. */
    float effective_speed = closing * transfer;
    float player_speed = effective_speed * (p_in / (p_in + b_in));
    float boss_speed = effective_speed * (b_in / (p_in + b_in));
    float player_boost = on_boss.kind == IMPACT_HIT ? terrain_boost(b) : 1;
    float boss_boost = on_player.kind == IMPACT_HIT ? terrain_boost(p) : 1;
    float player_strength = impact_strength(player_speed, g->weight, g->boss_weight) * player_boost;
    float boss_strength = impact_strength(boss_speed, g->boss_weight, g->weight) * boss_boost;
    bool matched = player_strength >= boss_strength * .71f && boss_strength >= player_strength * .71f;
    bool head_on = on_boss.kind == IMPACT_HIT && on_player.kind == IMPACT_HIT &&
        fminf(player_speed, boss_speed) >= .70f * fmaxf(player_speed, boss_speed);
    bool trade = player_speed > 0 && boss_speed > 0 && (matched || head_on);
    if (trade || boss_strength > player_strength)
        g->ring_out_shove = vulnerable_at_edge && on_player.kind == IMPACT_HIT;
    if (trade) {
        /* Both committed charges count. A lighter boar can trade without
         * erasing the heavier boar's advantage simply by touching Dash. */
        float to_player = boss_strength * lerp(.45f, .78f, clamp(boss_strength / player_strength - 1, 0, 1));
        float to_boss = player_strength * lerp(.45f, .78f, clamp(player_strength / boss_strength - 1, 0, 1));
        float player_damage = impact_damage(on_player.kind, to_player, 1 / mass_ratio);
        float boss_damage = impact_damage(on_boss.kind, to_boss, mass_ratio);
        ram_stun(p, to_player, g->weight);
        ram_stun(b, to_boss, g->boss_weight);
        take_hit_energy(g, p, on_player, player_damage, to_player, true);
        take_hit_energy(g, b, on_boss, boss_damage, to_boss, true);
        if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
        boss_recover(g, b->stun);
        signal_event(g, EVENT_CLASH, 1.5f);
    } else if (boss_strength > player_strength) {
        player_hit(g, on_player, boss_strength);
        boss_recover(g, lerp(.54f, .73f, growth_fraction(g->boss_weight)));
    } else if (player_speed > 0) {
        boss_hit(g, on_boss, player_strength);
        p->dash = 0;
        signal_event(g, EVENT_RIVAL_HIT, 1.15f);
    }
}

static void recover_energy(Pig *pig, float *weight, float minimum, bool still)
{
    if (pig->dash > 0 || pig->stun > 0) pig->recovery_delay = 1.25f;
    else pig->recovery_delay = tick(pig->recovery_delay);
    bool allowed = still && len(pig->drive) == 0 && len(pig->shove) == 0;
    if (!allowed || pig->recovery_delay > 0) return;
    /* Paying for one point also reduces capacity by COST * ENERGY_PER_JIN. */
    float room = (game_max_energy(*weight) - pig->energy) / (1 + RECOVERY_WEIGHT_COST * ENERGY_PER_JIN);
    float gain = fminf(RECOVERY_RATE * GAME_STEP, fminf(room, fmaxf(0, *weight - minimum) / RECOVERY_WEIGHT_COST));
    if (gain <= 0) return;
    pig->energy += gain;
    *weight = fmaxf(minimum, *weight - gain * RECOVERY_WEIGHT_COST);
}

static bool digest_food(float *weight, float *pending, float limit)
{
    if (*pending <= 0) return false;
    float target = fminf(limit, *weight + *pending);
    *weight = fminf(target, *weight + DIGEST_RATE * GAME_STEP);
    *pending = target - *weight;
    return *pending <= 0;
}

static void keep_in_arena(Pig *pig, float edge)
{
    float distance = len(pig->pos);
    if (distance > edge) pig->pos = scale(pig->pos, edge / distance);
}

bool game_follow_up_unlocked(const Game *g)
{
    return g->phase == GAME_RUNNING && (g->ascended || g->boss.counter_window > 0);
}

void game_step(Game *g, GameInput input)
{
    if (g->phase != GAME_RUNNING) return;
    try_ascension(g);
    g->time += GAME_STEP;
    g->event_time = tick(g->event_time);
    if (g->boss_enraged) {
        g->boss_rage_left = tick(g->boss_rage_left);
        if (g->boss_rage_left <= 0) {
            g->boss_enraged = g->boss_challenge_pending = false;
            /* Finish a return already telegraphed, but never start another. */
        }
    }
    g->boss_timer = tick(g->boss_timer);
    g->boss_cooldown = tick(g->boss_cooldown);
    g->boss_melee_cooldown = tick(g->boss_melee_cooldown);
    g->boss_meal_cooldown = tick(g->boss_meal_cooldown);
    g->opening_tap_cooldown = tick(g->opening_tap_cooldown);
    g->combo_window = tick(g->combo_window);
    g->combo_notice = tick(g->combo_notice);
    if (g->combo_notice <= 0) g->combo_count = 0;
    Pig *p = &g->player, *b = &g->boss;
    p->dash_cooldown = tick(p->dash_cooldown);
    b->dash_cooldown = tick(b->dash_cooldown);
    p->counter_window = tick(p->counter_window);
    b->counter_window = tick(b->counter_window);
    if (p->counter_window <= 0) p->tree_opening = false;
    if (b->counter_window <= 0) {
        b->tree_opening = false;
        g->opening_hits = 0;
        if (!g->ascended) g->combo_window = 0;
    }
    p->dash = tick(p->dash);
    b->dash = tick(b->dash);
    p->stun = tick(p->stun);
    b->stun = tick(b->stun);
    p->dash_notice = tick(p->dash_notice);
    b->dash_notice = tick(b->dash_notice);
    p->impact.time = tick(p->impact.time);
    b->impact.time = tick(b->impact.time);
    for (int i = 0; i < FOOD_COUNT; ++i) {
        if (g->food[i].ripe) continue;
        g->food[i].respawn = tick(g->food[i].respawn);
        if (g->food[i].respawn <= 0) place_food(g, i);
    }
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        Food *drop = &g->food[FOOD_COUNT + i];
        if (g->fruit_dropped_at[i] == 0 || drop->ripe || g->obstacles[i].broken) continue;
        drop->respawn = tick(drop->respawn);
        if (drop->respawn <= 0) g->fruit_dropped_at[i] = 0;
    }
    player_intent(g, input);
    sense_cover(g, input);
    boss_intent(g);
    TerrainImpact player_crash = move_pig(g, p, game_player_radius(g), g->ascended);
    if (g->phase != GAME_RUNNING) return;
    TerrainImpact boss_crash = move_pig(g, b, game_boss_radius(g), false);
    if (player_crash.obstacle && !g->ascended) terrain_hit(g, p, player_crash);
    if (boss_crash.obstacle) terrain_hit(g, b, boss_crash);
    clash(g, input.follow_up);
    resolve_boss_melee(g);
    if (g->phase != GAME_RUNNING) return;
    if (b->energy <= 0) {
        g->phase = GAME_WON;
        g->end = END_RIVAL_EXHAUSTED;
        return;
    }
    settle_cover(g, input);
    bool player_still = g->bush_index < 0 && !input.dash && dot(input.move, input.move) == 0;
    bool boss_still = g->boss_mode != BOSS_DASH && g->boss_mode != BOSS_FORAGE;
    if (!g->ascended) {
        if (g->time < OVERTIME_START) recover_energy(p, &g->weight, PLAYER_MIN_WEIGHT, player_still);
        if (digest_food(&g->weight, &g->pending, GOAL_WEIGHT)) signal_event(g, EVENT_GREW, 1.8f);
    }
    if (g->time < OVERTIME_START) recover_energy(b, &g->boss_weight, BOSS_MIN_WEIGHT, boss_still);
    digest_food(&g->boss_weight, &g->boss_pending, BOSS_MAX_WEIGHT);
    keep_in_arena(b, ARENA_RADIUS - .13f);
    if (game_in_outer_ring(b->pos)) g->boss_weight = fmaxf(BOSS_MIN_WEIGHT, g->boss_weight - OUTER_WEIGHT_LOSS * GAME_STEP);
    keep_in_arena(p, ARENA_RADIUS - (g->ascended ? .13f : .001f));
    if (!g->ascended && game_in_outer_ring(p->pos)) g->weight = fmaxf(PLAYER_MIN_WEIGHT, g->weight - OUTER_WEIGHT_LOSS * GAME_STEP);
    p->energy = fminf(p->energy, game_max_energy(g->weight));
    b->energy = fminf(b->energy, game_max_energy(g->boss_weight));
    if (g->phase == GAME_RUNNING && g->time >= OVERTIME_START) {
        if (!g->ascended) p->energy = fmaxf(0, p->energy - OVERTIME_DRAIN * GAME_STEP);
        b->energy = fmaxf(0, b->energy - OVERTIME_DRAIN * GAME_STEP);
        if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
        else if (b->energy <= 0) { g->phase = GAME_WON; g->end = END_RIVAL_EXHAUSTED; }
    }
}
