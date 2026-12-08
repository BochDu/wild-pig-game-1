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
    pig->energy = fminf(FULL_ENERGY, pig->energy + food_energy[food->kind]);
    if (player) {
        ++g->meals;
        g->pending = fminf(GOAL_WEIGHT - g->weight, g->pending + food_weight[food->kind]);
        signal_event(g, EVENT_ATE, 1.55f);
    } else {
        g->boss_pending = fminf(BOSS_MAX_WEIGHT - g->boss_weight, g->boss_pending + food_weight[food->kind]);
    }
    food->ripe = false;
    food->respawn = 4.5f + (float)(random_next(g) % 33) * .1f;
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

void game_reset(Game *g, uint32_t seed)
{
    *g = (Game){0};
    g->phase = GAME_READY;
    g->rng = seed ? seed : 0x405ac781u;
    g->weight = START_WEIGHT;
    g->boss_weight = BOSS_START_WEIGHT;
    g->eat_slot = g->boss_slot = -1;
    g->player = (Pig){.pos = {-3.35f, 1.3f}, .face = {1, 0}, .energy = FULL_ENERGY};
    g->boss = (Pig){.pos = {3.4f, -.4f}, .face = {-1, 0}, .energy = 82};
    g->boss_mode = BOSS_PRESS;
    g->boss_cooldown = .35f;
    for (int i = 0; i < FOOD_COUNT; ++i) place_food(g, i);
    place_obstacles(g);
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

static int nearest_food(const Game *g, Vec2 pos, float range)
{
    int best = -1;
    for (int i = 0; i < FOOD_COUNT; ++i) {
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
    g->combo_count = 0;
    g->combo_window = g->combo_notice = 0;
    p->energy = FULL_ENERGY;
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
        if (input.dash && game_dash_safe(p->energy)) {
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
}

static void boss_intent(Game *g)
{
    Pig *b = &g->boss;
    Motion motion = pig_motion(g->boss_weight);
    Vec2 to = sub(g->player.pos, b->pos);
    float distance = len(to);
    Vec2 desired = {0};
    if (b->stun > 0) {
        steer_velocity(b, desired, motion);
        return;
    }

    switch (g->boss_mode) {
    case BOSS_AIM:
        if (g->boss_timer > BOSS_AIM_LOCK && distance > .01f) {
            Vec2 lead = add(to, scale(g->player.drive, .17f));
            b->face = unit(lead);
            g->boss_aim_distance = distance;
        }
        if (g->boss_timer <= 0) {
            if (!game_dash_safe(b->energy)) {
                trace_dash(g, true, dash_stamina_reason(b->energy), 0);
                boss_recover(g, .4f);
                break;
            }
            float aim_distance = g->boss_aim_distance > 0 ? g->boss_aim_distance : distance;
            float reach = fminf(aim_distance, motion.charge_speed * motion.charge_duration);
            Vec2 end = add(b->pos, scale(b->face, fmaxf(.15f, reach - game_player_radius(g) - game_boss_radius(g) + .045f)));
            if (!route_clear(g, b->pos, end, .025f)) {
                trace_dash(g, true, TRY_BLOCKED, 0);
                g->boss_mode = BOSS_PRESS;
                g->boss_cooldown = .18f;
                break;
            }
            g->boss_mode = BOSS_DASH;
            g->boss_timer = b->dash = motion.charge_duration;
            spend_dash_energy(b);
            trace_dash(g, true, TRY_OK, b->dash_spent);
            accelerate_charge(b, motion);
            return;
        }
        break;
    case BOSS_DASH:
        if (g->boss_timer <= 0) boss_recover(g, lerp(.62f, .88f, growth_fraction(g->boss_weight)));
        else {
            accelerate_charge(b, motion);
            return;
        }
        break;
    case BOSS_RECOVER:
        if (g->boss_timer <= 0) {
            g->boss_mode = BOSS_PRESS;
            g->boss_cooldown = lerp(.28f, .55f, growth_fraction(g->boss_weight));
        }
        break;
    case BOSS_EAT:
        if (g->boss_slot >= 0 && g->food[g->boss_slot].ripe) {
            g->boss_eat_progress += eat_step(g->food[g->boss_slot].kind, g->boss_weight);
            if (g->boss_eat_progress < 1) break;
            take_food(g, g->boss_slot, false);
            g->boss_cooldown = .35f;
        }
        g->boss_mode = BOSS_PRESS;
        g->boss_eat_progress = 0;
        break;
    case BOSS_FORAGE:
    case BOSS_PRESS: {
        int slot = !g->ascended && b->energy < UNSAFE_ENERGY + 1 ? nearest_food(g, b->pos, 20) : -1;
        bool charge = g->boss_cooldown <= 0 && game_dash_safe(b->energy) && distance < BOSS_CHARGE_RANGE && distance > 1.55f &&
            clear_charge(g, b->pos, g->player.pos);
        if (charge && (slot < 0 || distance < 2.3f)) {
            g->boss_mode = BOSS_AIM;
            g->boss_timer = AIM_TIME;
            g->boss_aim_distance = distance;
            b->face = unit(to);
            trace_event(g, (GameTrace){.kind = TRACE_DASH_AIM, .rival = true, .aim_distance = distance});
        } else if (slot >= 0) {
            g->boss_slot = slot;
            g->boss_mode = BOSS_FORAGE;
            Vec2 target = g->food[slot].pos;
            if (len(sub(target, b->pos)) < .75f) {
                g->boss_mode = BOSS_EAT;
                g->boss_eat_progress = 0;
            } else desired = scale(steer(g, target, false), motion.run_speed);
        } else {
            g->boss_mode = BOSS_PRESS;
            desired = scale(steer(g, g->player.pos, true), motion.run_speed);
        }
        if (len(desired) > .01f) b->face = unit(desired);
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
        pig->pos = add(ob->pos, scale(normal, space));
        if (impact < 0) pig->drive = sub(pig->drive, scale(normal, impact));
        float push = dot(normal, pig->shove);
        if (push < 0) pig->shove = sub(pig->shove, scale(normal, push));
        if (pig->dash > 0 && -impact > fmaxf(3.3f, crash.speed))
            crash = (TerrainImpact){ob, add(ob->pos, scale(normal, ob->radius)), normal, -impact};
    }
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
        pending_loss = *pending;
        *pending = 0;
        pig->drive = (Vec2){0};
        pig->shove = scale(hit.normal, lerp(1.5f, 3.0f, mass));
        pig->stun = lerp(.36f, .90f, mass) * lerp(.85f, 1, speed);
        opening = pig->counter_window = TERRAIN_OPENING_TIME;
        impact.kind = IMPACT_COUNTER;
        impact.tree = hit.obstacle->tree;
        impact.weight_loss = before - *weight;
        if (player) {
            clear_eating(g);
            signal_event(g, EVENT_NONE, 0);
        }
    } else pig->stun = fmaxf(pig->stun, .12f);
    if (!player) boss_recover(g, pig->stun);
    pig->impact = impact;
    trace_event(g, (GameTrace){.kind = TRACE_TERRAIN, .rival = !player,
        .terrain = {(int)(hit.obstacle - g->obstacles), impact.kind, hit.speed, impact.weight_loss, pending_loss, opening}});
}

static float impact_damage(float strength, float attacker_weight, float defender_weight)
{
    float advantage = fmaxf(0, 1 - defender_weight / attacker_weight);
    return 1.10f * (4 + strength * (3.6f + 2.4f * advantage));
}

static float impact_strength(float speed, float attacker_weight, float defender_weight)
{
    return speed * charge_impact_scale * sqrtf(attacker_weight / defender_weight);
}

float game_charge_reach(const Game *g)
{
    if (g->boss_mode == BOSS_AIM) return BOSS_CHARGE_RANGE;
    if (g->boss_mode == BOSS_DASH)
        return fminf(BOSS_CHARGE_RANGE, pig_motion(g->boss_weight).charge_speed * g->boss_timer + .46f);
    return 0;
}

bool game_charge_lethal(const Game *g)
{
    float reach = game_charge_reach(g);
    if (g->phase != GAME_RUNNING || g->ascended || reach <= 0) return false;
    Vec2 offset = sub(g->player.pos, g->boss.pos), face = g->boss.face;
    float along = dot(offset, face);
    float lane = game_player_radius(g) + game_boss_radius(g) + CHARGE_GRAZE;
    if (along < 0 || along > reach + lane || fabsf(dot(offset, (Vec2){-face.y, face.x})) > lane) return false;
    float strength = impact_strength(pig_motion(g->boss_weight).charge_speed, g->boss_weight, g->weight);
    if (g->player.counter_window > 0) strength *= TERRAIN_COUNTER_BOOST;
    return g->player.energy <= fmaxf(DASH_RETURN, impact_damage(strength, g->boss_weight, g->weight));
}

static float charge_damage(float strength, float head_on_strength, float attacker_weight, float defender_weight,
    float dash_spent)
{
    float damage = impact_damage(strength, attacker_weight, defender_weight);
    if (head_on_strength > 0)
        damage = fmaxf(damage, .5f * impact_damage(head_on_strength, attacker_weight, defender_weight));
    return fmaxf(damage, DASH_DAMAGE_MULTIPLIER * dash_spent);
}

static void ram_recoil(Pig *pig, Vec2 direction, float strength, float stun)
{
    pig->dash = 0;
    pig->drive = (Vec2){0};
    pig->shove = scale(direction, strength);
    pig->stun = fmaxf(pig->stun, stun);
}

static void take_hit_energy(Game *g, Pig *pig, Impact impact, float damage, float strength, bool clash)
{
    float before = pig->energy;
    pig->energy = fmaxf(0, before - damage);
    impact.energy_loss = before - pig->energy;
    impact.time = IMPACT_NOTICE_TIME;
    pig->impact = impact;
    bool rival = pig == &g->boss;
    float pending_loss = clash ? 0 : rival ? g->boss_pending : g->pending;
    trace_event(g, (GameTrace){.kind = TRACE_HIT, .rival = rival, .hit = {impact, damage, strength, pending_loss, clash}});
}

static void player_hit(Game *g, Impact impact, float strength, float head_on_strength)
{
    Pig *p = &g->player;
    ++g->hits;
    ram_recoil(p, impact.direction, strength, .36f);
    float damage = charge_damage(strength, head_on_strength, g->boss_weight, g->weight, g->boss.dash_spent);
    take_hit_energy(g, p, impact, damage, strength, false);
    if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
    clear_eating(g);
    bool spilled = g->pending > 0;
    g->pending = 0;
    signal_event(g, spilled ? EVENT_SPILLED : EVENT_HIT, 1.65f);
}

static void boss_hit(Game *g, Impact impact, float strength, float head_on_strength)
{
    Pig *b = &g->boss;
    Vec2 dir = impact.direction;
    bool ram = impact.kind == IMPACT_HIT || impact.kind == IMPACT_GRAZE;
    float damage_strength = impact.kind == IMPACT_DIVINE ? strength * .70f : strength;
    float damage = charge_damage(damage_strength, head_on_strength, g->weight, g->boss_weight,
        ram ? g->player.dash_spent : 0);
    if (impact.kind == IMPACT_COMBO) damage += 4.0f;
    take_hit_energy(g, b, impact, damage, strength, false);
    g->boss_pending = 0;
    if (ram) ram_recoil(b, dir, strength, .36f);
    else {
        b->shove = scale(dir, strength);
        b->drive = sub(b->drive, scale(dir, fminf(0, dot(b->drive, dir))));
        b->stun = fmaxf(b->stun, impact.combo ? .16f : .36f);
    }
    if (g->boss_mode == BOSS_AIM) trace_dash(g, true, TRY_INTERRUPTED, 0);
    boss_recover(g, ram ? b->stun : fmaxf(impact.combo ? .35f : .92f, b->stun));
}

static bool follow_up_hit(Game *g, Vec2 dir, float distance, float contact)
{
    Pig *p = &g->player, *b = &g->boss;
    bool ascended = g->ascended;
    TraceResult result = TRY_OK;
    if (p->stun > 0) result = TRY_STUNNED;
    else if (distance > contact + (ascended ? .95f : .68f)) result = TRY_OUT_OF_RANGE;
    else if (!route_clear(g, p->pos, b->pos, -.32f)) result = TRY_BLOCKED;
    if (result != TRY_OK) {
        trace_event(g, (GameTrace){.kind = TRACE_COMBO_REJECTED, .combo_rejection = result});
        return false;
    }
    if (g->combo_window <= 0) g->combo_count = 0;
    if (g->combo_count < 99) ++g->combo_count;
    g->combo_window = COMBO_TAP_WINDOW;
    g->combo_notice = COMBO_NOTICE_TIME;
    if (p->dash <= 0) p->face = dir;
    clear_eating(g);
    Impact impact = {.pos = add(b->pos, scale(dir, -game_boss_radius(g))), .direction = dir,
        .kind = ascended ? IMPACT_DIVINE : IMPACT_COMBO, .combo = g->combo_count};
    float build = fminf((float)g->combo_count, 4);
    float strength = ascended ? (g->combo_count % 3 == 0 ? 12.0f : 3.1f + .48f * build) :
        (.70f + .24f * build) * sqrtf(g->weight / g->boss_weight) * TERRAIN_COUNTER_BOOST;
    boss_hit(g, impact, strength, 0);
    if (ascended && distance < contact + CHARGE_GRAZE) g->divine_contact = true;
    return true;
}

static float charge_contact(const Pig *pig, Vec2 normal, float distance, float contact, ImpactKind *kind)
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
    float player_speed = charge_contact(p, dir, distance, contact, &on_boss.kind);
    float boss_speed = charge_contact(b, on_player.direction, distance, contact, &on_player.kind);
    if (ascended) {
        if (!g->divine_contact && player_speed > 0) {
            on_boss.kind = IMPACT_DIVINE;
            boss_hit(g, on_boss, 5.2f + .55f * player_speed, 0);
            g->divine_contact = true;
        } else if (boss_speed > 0) {
            b->drive = sub(b->drive, scale(dir, fminf(0, dot(b->drive, dir))));
            b->shove = scale(dir, 2);
            boss_recover(g, .46f);
        }
        return;
    }
    float player_boost = b->counter_window > 0 && on_boss.kind == IMPACT_HIT ? TERRAIN_COUNTER_BOOST : 1;
    float boss_boost = p->counter_window > 0 && on_player.kind == IMPACT_HIT ? TERRAIN_COUNTER_BOOST : 1;
    float player_strength = impact_strength(player_speed, g->weight, g->boss_weight) * player_boost;
    float boss_strength = impact_strength(boss_speed, g->boss_weight, g->weight) * boss_boost;
    bool mutual = player_speed > 0 && boss_speed > 0 &&
        player_strength >= boss_strength * .71f && boss_strength >= player_strength * .71f;
    if (mutual) {
        float to_player = boss_strength * .45f, to_boss = player_strength * .45f;
        float player_damage = charge_damage(to_player, 0, g->boss_weight, g->weight, b->dash_spent);
        float boss_damage = charge_damage(to_boss, 0, g->weight, g->boss_weight, p->dash_spent);
        ram_recoil(p, on_player.direction, to_player, .19f);
        ram_recoil(b, on_boss.direction, to_boss, .19f);
        take_hit_energy(g, p, on_player, player_damage, to_player, true);
        take_hit_energy(g, b, on_boss, boss_damage, to_boss, true);
        if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
        boss_recover(g, b->stun);
        signal_event(g, EVENT_CLASH, 1.5f);
    } else if (boss_strength > player_strength) {
        player_hit(g, on_player, boss_strength,
            impact_strength(len(b->drive), g->boss_weight, g->weight) * boss_boost);
        b->drive = scale(b->drive, .24f);
        boss_recover(g, lerp(.54f, .73f, growth_fraction(g->boss_weight)));
    } else if (player_speed > 0) {
        boss_hit(g, on_boss, player_strength,
            impact_strength(len(p->drive), g->weight, g->boss_weight) * player_boost);
        p->dash = 0;
        p->drive = scale(p->drive, .24f);
        signal_event(g, EVENT_RIVAL_HIT, 1.15f);
    }
}

static void recover_energy(Pig *pig, float *weight, float minimum, bool still)
{
    if (pig->dash > 0 || pig->stun > 0) pig->recovery_delay = 1.25f;
    else pig->recovery_delay = tick(pig->recovery_delay);
    bool allowed = still && len(pig->drive) == 0 && len(pig->shove) == 0;
    if (!allowed || pig->recovery_delay > 0) return;
    float gain = fminf(RECOVERY_RATE * GAME_STEP, fminf(FULL_ENERGY - pig->energy,
        fmaxf(0, *weight - minimum) / RECOVERY_WEIGHT_COST));
    if (gain <= 0) return;
    pig->energy = fminf(FULL_ENERGY, pig->energy + gain);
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
    g->boss_timer = tick(g->boss_timer);
    g->boss_cooldown = tick(g->boss_cooldown);
    g->combo_window = tick(g->combo_window);
    g->combo_notice = tick(g->combo_notice);
    if (g->combo_notice <= 0) g->combo_count = 0;
    Pig *p = &g->player, *b = &g->boss;
    p->counter_window = tick(p->counter_window);
    b->counter_window = tick(b->counter_window);
    if (!game_follow_up_unlocked(g)) {
        if (input.follow_up)
            trace_event(g, (GameTrace){.kind = TRACE_COMBO_REJECTED, .combo_rejection = TRY_NO_OPENING});
        input.follow_up = false;
        g->combo_window = 0;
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
    player_intent(g, input);
    boss_intent(g);
    TerrainImpact player_crash = move_pig(g, p, game_player_radius(g), g->ascended);
    TerrainImpact boss_crash = move_pig(g, b, game_boss_radius(g), false);
    if (player_crash.obstacle && !g->ascended) terrain_hit(g, p, player_crash);
    if (boss_crash.obstacle) terrain_hit(g, b, boss_crash);
    clash(g, input.follow_up);
    if (g->phase != GAME_RUNNING) return;
    if (b->energy <= 0) {
        g->phase = GAME_WON;
        g->end = END_RIVAL_EXHAUSTED;
        return;
    }
    bool player_still = !input.dash && dot(input.move, input.move) == 0;
    bool boss_still = g->boss_mode != BOSS_DASH && g->boss_mode != BOSS_PRESS &&
        g->boss_mode != BOSS_FORAGE;
    if (!g->ascended) {
        recover_energy(p, &g->weight, PLAYER_MIN_WEIGHT, player_still);
        if (digest_food(&g->weight, &g->pending, GOAL_WEIGHT)) signal_event(g, EVENT_GREW, 1.8f);
    }
    recover_energy(b, &g->boss_weight, BOSS_MIN_WEIGHT, boss_still);
    digest_food(&g->boss_weight, &g->boss_pending, BOSS_MAX_WEIGHT);
    keep_in_arena(b, ARENA_RADIUS - .13f);
    if (game_in_outer_ring(b->pos)) g->boss_weight = fmaxf(BOSS_MIN_WEIGHT, g->boss_weight - OUTER_WEIGHT_LOSS * GAME_STEP);
    if (g->ascended) keep_in_arena(p, ARENA_RADIUS - .13f);
    else if (dot(p->pos, p->pos) > ARENA_RADIUS * ARENA_RADIUS) {
        g->phase = GAME_LOST;
        g->end = END_RING_OUT;
    } else if (game_in_outer_ring(p->pos)) g->weight = fmaxf(PLAYER_MIN_WEIGHT, g->weight - OUTER_WEIGHT_LOSS * GAME_STEP);
}
