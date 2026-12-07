#include "game.h"

#include <math.h>

static const Obstacle obstacle_sites[OBSTACLE_COUNT] = {
    {{-3.10f, -2.45f}, .63f, true}, {{2.55f, -2.85f}, .71f, true},
    {{2.10f, 2.65f}, .50f, false}, {{-3.95f, 2.70f}, .62f, false}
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
static const Motion boss_motion = {
    .acceleration = 25, .brake = 31, .turn = 22,
    .charge_speed = BOSS_CHARGE_SPEED, .charge_acceleration = 46, .charge_duration = .49f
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

static Motion player_motion(float weight)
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

static void place_food(Game *g, int i)
{
    uint32_t pick = random_next(g);
    g->food[i] = (Food){forage_sites[i][pick % 3], 0, (FoodKind)((pick >> 6) % 3), true};
}

static void take_food(Game *g, int slot, bool player)
{
    Food *food = &g->food[slot];
    Pig *pig = player ? &g->player : &g->boss;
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
}

static void place_obstacles(Game *g)
{
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g->obstacles[i] = obstacle_sites[i];
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        Obstacle o = g->obstacles[i];
        for (int attempt = 0; attempt < 32; ++attempt) {
            float dx = ((float)(random_next(g) & 65535u) / 65535 - .5f) * 1.5f;
            float dy = ((float)(random_next(g) & 65535u) / 65535 - .5f) * 1.5f;
            Vec2 p = add(o.pos, (Vec2){dx, dy});
            float clearance = o.radius + .85f;
            bool valid = len(p) < ARENA_RADIUS - clearance &&
                len(sub(p, g->player.pos)) > clearance && len(sub(p, g->boss.pos)) > clearance;
            for (int j = 0; j < FOOD_COUNT; ++j)
                for (int k = 0; k < 3; ++k)
                    if (len(sub(p, forage_sites[j][k])) < clearance) valid = false;
            for (int j = 0; j < OBSTACLE_COUNT; ++j)
                if (j != i && len(sub(p, g->obstacles[j].pos)) < o.radius + g->obstacles[j].radius + 1.7f) valid = false;
            if (valid) { o.pos = p; break; }
        }
        g->obstacles[i] = o;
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

static void player_intent(Game *g, GameInput input)
{
    Pig *p = &g->player;
    Vec2 move = unit(input.move);
    Motion motion = player_motion(g->weight);
    if (p->stun > 0) {
        steer_velocity(p, (Vec2){0}, motion);
        clear_eating(g);
        return;
    }
    if (p->dash <= 0) {
        if (len(move) > 0) p->face = move;
        if (input.dash && p->energy >= DASH_COST) {
            p->energy = fmaxf(MIN_ACTIVE_ENERGY, p->energy - DASH_COST);
            p->dash = motion.charge_duration;
        } else if (input.dash) signal_event(g, EVENT_DENIED, 1.1f);
    }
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
    Vec2 to = sub(g->player.pos, b->pos);
    float distance = len(to);
    Vec2 desired = {0};
    bool heavy = g->duel;
    if (b->stun > 0) {
        steer_velocity(b, desired, boss_motion);
        return;
    }

    switch (g->boss_mode) {
    case BOSS_AIM:
        if (g->boss_timer > .23f && distance > .01f) {
            Vec2 lead = add(to, scale(g->player.drive, .17f));
            b->face = unit(lead);
        }
        if (g->boss_timer <= 0) {
            if (b->energy < DASH_COST) { boss_recover(g, .4f); break; }
            float reach = fminf(distance, boss_motion.charge_speed * boss_motion.charge_duration);
            Vec2 end = add(b->pos, scale(b->face, fmaxf(.15f, reach - game_player_radius(g) - game_boss_radius(g) + .045f)));
            if (!route_clear(g, b->pos, end, .025f)) {
                g->boss_mode = BOSS_PRESS;
                g->boss_cooldown = .18f;
                break;
            }
            g->boss_mode = BOSS_DASH;
            g->boss_timer = b->dash = boss_motion.charge_duration;
            b->energy = fmaxf(MIN_ACTIVE_ENERGY, b->energy - DASH_COST);
            accelerate_charge(b, boss_motion);
            return;
        }
        break;
    case BOSS_DASH:
        if (g->boss_timer <= 0) boss_recover(g, lerp(.62f, .88f, growth_fraction(g->weight)));
        else {
            accelerate_charge(b, boss_motion);
            return;
        }
        break;
    case BOSS_RECOVER:
        if (g->boss_timer <= 0) {
            g->boss_mode = BOSS_PRESS;
            g->boss_cooldown = lerp(.28f, .55f, growth_fraction(g->weight));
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
        int slot = b->energy < (heavy ? 28.0f : 52.0f) ? nearest_food(g, b->pos, 20) : -1;
        bool charge = g->boss_cooldown <= 0 && b->energy >= DASH_COST + 2 && distance < BOSS_CHARGE_RANGE && distance > 1.55f &&
            clear_charge(g, b->pos, g->player.pos);
        if (charge && (slot < 0 || distance < 2.3f)) {
            g->boss_mode = BOSS_AIM;
            g->boss_timer = AIM_TIME;
            b->face = unit(to);
        } else if (slot >= 0) {
            g->boss_slot = slot;
            g->boss_mode = BOSS_FORAGE;
            Vec2 target = g->food[slot].pos;
            if (len(sub(target, b->pos)) < .75f) {
                g->boss_mode = BOSS_EAT;
                g->boss_eat_progress = 0;
            } else desired = scale(steer(g, target, false), 3.60f);
        } else {
            g->boss_mode = BOSS_PRESS;
            desired = scale(steer(g, g->player.pos, true), heavy ? 4.10f : 4.30f);
        }
        if (len(desired) > .01f) b->face = unit(desired);
        break;
    }
    }
    steer_velocity(b, desired, boss_motion);
}

static bool move_pig(const Game *g, Pig *pig, float radius)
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
    bool crash = false;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *ob = &g->obstacles[i];
        Vec2 delta = sub(pig->pos, ob->pos);
        float distance = len(delta), space = radius + ob->radius;
        if (distance >= space) continue;
        Vec2 normal = distance > .001f ? scale(delta, 1.0f / distance) : (Vec2){1, 0};
        pig->pos = add(ob->pos, scale(normal, space));
        float impact = dot(normal, pig->drive);
        if (impact < 0) pig->drive = sub(pig->drive, scale(normal, impact));
        float push = dot(normal, pig->shove);
        if (push < 0) pig->shove = sub(pig->shove, scale(normal, push));
        if (pig->dash > 0 && impact < -3.3f) crash = true;
    }
    return crash;
}

static float impact_damage(float strength, float attacker_weight, float defender_weight)
{
    float advantage = fmaxf(0, 1 - defender_weight / attacker_weight);
    return 1.10f * (4 + strength * (3.6f + 2.4f * advantage));
}

static float charge_damage(float strength, float head_on_strength, float attacker_weight, float defender_weight)
{
    float damage = impact_damage(strength, attacker_weight, defender_weight);
    if (head_on_strength > 0)
        damage = fmaxf(damage, .5f * impact_damage(head_on_strength, attacker_weight, defender_weight));
    return damage;
}

static void player_hit(Game *g, Vec2 dir, float strength, float head_on_strength)
{
    Pig *p = &g->player;
    ++g->hits;
    p->shove = scale(dir, strength);
    p->drive = (Vec2){0};
    p->stun = .36f;
    p->hit = .23f;
    p->dash = 0;
    p->energy = fmaxf(0, p->energy - charge_damage(strength, head_on_strength, g->boss_weight, g->weight));
    if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
    clear_eating(g);
    bool spilled = g->pending > 0;
    g->pending = 0;
    signal_event(g, spilled ? EVENT_SPILLED : EVENT_HIT, 1.65f);
}

static void boss_hit(Game *g, Vec2 dir, float strength, float head_on_strength)
{
    Pig *b = &g->boss;
    b->drive = sub(b->drive, scale(dir, fminf(0, dot(b->drive, dir))));
    b->shove = scale(dir, strength);
    b->stun = .36f;
    b->hit = .25f;
    b->energy = fmaxf(0, b->energy - charge_damage(strength, head_on_strength, g->weight, g->boss_weight));
    if (g->duel && b->energy <= 0) {
        g->phase = g->phase == GAME_LOST ? GAME_DRAW : GAME_WON;
        g->end = END_EXHAUSTED;
    }
    g->boss_pending = 0;
    boss_recover(g, .92f);
}

static float charge_contact(const Pig *pig, Vec2 normal, float distance, float contact)
{
    if (pig->dash <= 0) return 0;
    float speed = len(pig->drive), closing = dot(pig->drive, normal);
    if (speed <= 3 || closing <= .01f) return 0;
    if (distance < contact) return fmaxf(closing, speed * .25f);
    float lateral = distance * sqrtf(fmaxf(0, 1 - (closing / speed) * (closing / speed)));
    if (lateral < contact) return 0;
    return speed * .25f * clamp((contact + CHARGE_GRAZE - lateral) / CHARGE_GRAZE, 0, 1);
}

static void clash(Game *g)
{
    Pig *p = &g->player, *b = &g->boss;
    Vec2 delta = sub(b->pos, p->pos);
    float distance = len(delta), contact = game_player_radius(g) + game_boss_radius(g);
    if (distance >= contact + CHARGE_GRAZE) return;
    Vec2 dir = distance > .001f ? scale(delta, 1.0f / distance) : (Vec2){1, 0};
    bool duel = g->duel;
    float mass_ratio = g->weight / g->boss_weight;
    if (distance < contact) {
        float player_share = 1.0f / (1.0f + mass_ratio);
        p->pos = sub(p->pos, scale(dir, (contact - distance) * player_share));
        b->pos = add(b->pos, scale(dir, (contact - distance) * (1 - player_share)));
    }
    if (g->pair_lock > 0) return;
    float player_speed = charge_contact(p, dir, distance, contact);
    float boss_speed = charge_contact(b, scale(dir, -1), distance, contact);
    float player_momentum = player_speed * mass_ratio;
    float player_strength = player_momentum * charge_impact_scale;
    float boss_factor = charge_impact_scale * .95f / sqrtf(mass_ratio);
    float boss_strength = boss_speed * boss_factor;
    bool counter = player_speed > 3 && player_momentum >= boss_speed * (duel ? 1.12f : .71f);
    bool mutual = duel && player_speed > 3 && boss_speed > 3 &&
        player_momentum >= boss_speed * .88f && player_momentum <= boss_speed * 1.12f;
    if (mutual) {
        player_hit(g, scale(dir, -1), boss_strength * .60f, 0);
        boss_hit(g, dir, player_strength * .60f, 0);
        signal_event(g, EVENT_CLASH, 1.5f);
    } else if (boss_speed > 3 && counter && !duel && growth_fraction(g->weight) >= .55f) {
        p->dash = 0;
        p->drive = (Vec2){0};
        p->shove = scale(dir, -boss_strength * .45f);
        p->stun = .19f;
        p->hit = .15f;
        p->energy = fmaxf(0, p->energy - impact_damage(boss_strength * .45f, g->boss_weight, g->weight));
        if (p->energy <= 0) { g->phase = GAME_LOST; g->end = END_EXHAUSTED; }
        boss_hit(g, dir, player_strength * .65f, 0);
        signal_event(g, EVENT_CLASH, 1.5f);
    } else if (boss_speed > 0 && !(duel && counter)) {
        player_hit(g, scale(dir, -1), boss_strength, len(b->drive) * boss_factor);
        boss_recover(g, lerp(.54f, .73f, growth_fraction(g->weight)));
    } else if (player_speed > 0) {
        float follow_through = duel ? lerp(.84f, 1.38f, growth_fraction(g->weight)) : .84f;
        boss_hit(g, dir, player_strength * follow_through, len(p->drive) * mass_ratio * charge_impact_scale * follow_through);
        p->dash = 0;
        p->drive = scale(p->drive, .24f);
        signal_event(g, EVENT_RIVAL_HIT, 1.15f);
    } else return;
    g->pair_lock = .45f;
}

static void recover_energy(Pig *pig, float *weight, float minimum, float rate, bool allowed)
{
    if (pig->dash > 0 || pig->stun > 0) pig->recovery_delay = 1.25f;
    else pig->recovery_delay = tick(pig->recovery_delay);
    if (!allowed || pig->recovery_delay > 0) return;
    float gain = fminf(rate * GAME_STEP, fminf(FULL_ENERGY - pig->energy,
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

void game_step(Game *g, GameInput input)
{
    if (g->phase != GAME_RUNNING) return;
    if (g->weight >= GOAL_WEIGHT) g->duel = true;
    g->time += GAME_STEP;
    g->pair_lock = tick(g->pair_lock);
    g->event_time = tick(g->event_time);
    g->boss_timer = tick(g->boss_timer);
    g->boss_cooldown = tick(g->boss_cooldown);
    Pig *p = &g->player, *b = &g->boss;
    p->dash = tick(p->dash);
    b->dash = tick(b->dash);
    p->stun = tick(p->stun);
    b->stun = tick(b->stun);
    p->hit = tick(p->hit);
    b->hit = tick(b->hit);
    for (int i = 0; i < FOOD_COUNT; ++i) {
        if (g->food[i].ripe) continue;
        g->food[i].respawn = tick(g->food[i].respawn);
        if (g->food[i].respawn <= 0) place_food(g, i);
    }
    player_intent(g, input);
    boss_intent(g);
    if (move_pig(g, p, game_player_radius(g))) { p->dash = 0; p->stun = .12f; }
    if (move_pig(g, b, game_boss_radius(g))) boss_recover(g, 1.2f);
    clash(g);
    if (g->phase != GAME_RUNNING) return;
    recover_energy(p, &g->weight, PLAYER_MIN_WEIGHT, 1.6f,
        !input.dash && dot(input.move, input.move) == 0 && dot(p->drive, p->drive) == 0 && dot(p->shove, p->shove) == 0);
    recover_energy(b, &g->boss_weight, BOSS_MIN_WEIGHT, 3.1f, g->boss_mode != BOSS_DASH);
    digest_food(&g->boss_weight, &g->boss_pending, BOSS_MAX_WEIGHT);
    if (digest_food(&g->weight, &g->pending, GOAL_WEIGHT)) {
        bool unlocked = !g->duel && g->weight >= GOAL_WEIGHT;
        if (unlocked) g->duel = true;
        signal_event(g, unlocked ? EVENT_200 : EVENT_GREW, unlocked ? 4.5f : 1.8f);
    }
    const float edge2 = ARENA_RADIUS * ARENA_RADIUS;
    bool player_out = dot(p->pos, p->pos) > edge2;
    bool boss_out = g->duel && dot(b->pos, b->pos) > edge2;
    if (player_out || boss_out) {
        g->phase = player_out ? (boss_out ? GAME_DRAW : GAME_LOST) : GAME_WON;
        g->end = END_RING_OUT;
        return;
    }
    if (!g->duel) {
        const float edge = ARENA_RADIUS - .13f;
        float distance = len(b->pos);
        if (distance > edge) b->pos = scale(b->pos, edge / distance);
    }
    if (game_in_outer_ring(p->pos)) g->weight = fmaxf(PLAYER_MIN_WEIGHT, g->weight - OUTER_WEIGHT_LOSS * GAME_STEP);
    if (game_in_outer_ring(b->pos)) g->boss_weight = fmaxf(BOSS_MIN_WEIGHT, g->boss_weight - OUTER_WEIGHT_LOSS * GAME_STEP);
}
