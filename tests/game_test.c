#include "game/game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(EXIT_FAILURE); } } while (0)

static void run(Game *g, float seconds, GameInput input)
{
    int frames = (int)ceilf(seconds / GAME_STEP);
    while (frames-- > 0) game_step(g, input);
}

static Game setup(void)
{
    Game g;
    game_reset(&g, 1);
    CHECK(g.phase == GAME_READY && g.weight == 55 && g.player.energy == FULL_ENERGY);
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.time == 0);
    game_begin(&g);
    return g;
}

static void test_food_and_growth(void)
{
    Game g = setup();
    g.boss.stun = 60;
    g.player.pos = g.food[0].pos;
    g.food[0].kind = ACORN;
    g.player.energy = 30;
    g.player.recovery_delay = 60;
    game_step(&g, (GameInput){.move = {1, 0}});
    CHECK(g.eat_progress == 0 && g.food[0].ripe);
    run(&g, .30f, (GameInput){0});
    CHECK(g.eat_progress > 0 && g.food[0].ripe);
    Game dashing = g;
    game_step(&dashing, (GameInput){.dash = true});
    CHECK(dashing.player.dash > 0 && dashing.eat_progress == 0 && dashing.food[0].ripe);
    game_step(&g, (GameInput){.move = {1, 0}});
    CHECK(g.eat_progress == 0 && g.food[0].ripe);
    run(&g, .65f, (GameInput){0});
    CHECK(g.pending == 17 && g.weight == 55 && !g.food[0].ripe && g.meals == 1);
    CHECK(g.player.energy == 36);
    g.player.pos = (Vec2){0, 0};
    run(&g, 1, (GameInput){0});
    CHECK(g.weight == 55 && g.pending == 17);
    run(&g, 7, (GameInput){0});
    CHECK(g.weight == 72 && g.pending == 0 && g.food[0].ripe);
    CHECK(game_player_radius(&g) > .37f);

    g.weight = 193;
    g.player.pos = g.food[1].pos;
    g.food[1].kind = ACORN;
    run(&g, .65f, (GameInput){0});
    CHECK(g.pending == 7 && g.weight == 193);
    g.player.pos = (Vec2){0, 0};
    run(&g, 7.1f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT && g.phase == GAME_RUNNING && g.event == EVENT_200);
}

static void test_hit_and_loss(void)
{
    Game g = setup();
    g.weight = 83;
    g.pending = 13;
    g.digest = 4;
    g.player.pos = (Vec2){-8.0f, .5f};
    g.boss.pos = (Vec2){-4.35f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = .04f;
    run(&g, .9f, (GameInput){0});
    CHECK(g.hits == 1 && g.event == EVENT_SPILLED);
    CHECK(g.weight == 83 && g.pending == 0 && g.player.energy < FULL_ENERGY);
    CHECK(g.phase == GAME_LOST);
    game_reset(&g, 7);
    CHECK(g.hits == 0 && g.meals == 0 && g.weight == 55 && g.phase == GAME_READY);
}

static void test_charge_and_ring_out(void)
{
    for (int heavy = 0; heavy < 2; ++heavy) {
        Game g = setup();
        g.weight = heavy ? GOAL_WEIGHT : 190;
        g.player.pos = (Vec2){3.8f, .5f};
        g.boss.pos = (Vec2){7.0f, .5f};
        g.boss_mode = BOSS_RECOVER;
        g.boss_timer = 2;
        g.player.energy = DASH_COST - 3;
        game_step(&g, (GameInput){.move = {1,0}, .dash = true});
        CHECK(g.player.dash == 0 && g.event == EVENT_DENIED);
        g.player.energy = FULL_ENERGY;
        game_step(&g, (GameInput){.move = {1,0}, .dash = true});
        CHECK(g.player.dash > 0 && g.player.energy == FULL_ENERGY - DASH_COST);
        run(&g, .8f, (GameInput){.move = {1,0}});
        CHECK(g.event == EVENT_RIVAL_HIT);
        CHECK(g.boss.energy < 82);
        CHECK(g.phase == (heavy ? GAME_WON : GAME_RUNNING));
    }
}

static void test_comeback_clash(void)
{
    const float weights[] = {55, 145, GOAL_WEIGHT};
    const GameEvent results[] = {EVENT_HIT, EVENT_CLASH, EVENT_RIVAL_HIT};
    for (int i = 0; i < 3; ++i) {
        Game g = setup();
        g.weight = weights[i];
        g.player.pos = (Vec2){-1.25f, .5f};
        g.boss.pos = (Vec2){1.25f, .5f};
        g.boss.face = (Vec2){-1, 0};
        g.boss_mode = BOSS_AIM;
        g.boss_timer = GAME_STEP;
        game_step(&g, (GameInput){.move = {1,0}, .dash = true});
        run(&g, .25f, (GameInput){0});
        CHECK(g.event == results[i]);
        CHECK(g.hits == (i == 0 ? 1 : 0));
    }
}

static void test_weighted_movement(void)
{
    Game light = setup();
    light.player.pos = (Vec2){-2, 0};
    light.boss.stun = 60;
    Game middle = light, heavy = light;
    middle.weight = 125;
    heavy.weight = GOAL_WEIGHT;
    const GameInput right = {.move = {1, 0}}, left = {.move = {-1, 0}};
    run(&light, .08f, right);
    run(&middle, .08f, right);
    run(&heavy, .08f, right);
    CHECK(heavy.player.drive.x > 0 && heavy.player.drive.x < middle.player.drive.x);
    CHECK(middle.player.drive.x < light.player.drive.x);
    run(&light, .20f, right);
    run(&heavy, .20f, right);
    CHECK(light.player.drive.x > heavy.player.drive.x);

    Game light_brake = light, heavy_brake = heavy;
    run(&light_brake, .15f, (GameInput){0});
    run(&heavy_brake, .15f, (GameInput){0});
    CHECK(light_brake.player.drive.x == 0 && heavy_brake.player.drive.x > 0);
    CHECK(heavy_brake.player.pos.x - heavy.player.pos.x > light_brake.player.pos.x - light.player.pos.x);
    run(&heavy_brake, .15f, (GameInput){0});
    CHECK(heavy_brake.player.drive.x == 0);

    Game at_food = heavy;
    at_food.food[0] = (Food){.pos = heavy.player.pos, .kind = BERRY, .ripe = true};
    run(&at_food, .15f, (GameInput){0});
    CHECK(at_food.eat_progress == 0 && at_food.food[0].ripe);
    run(&at_food, .40f, (GameInput){0});
    CHECK(at_food.meals == 1 && !at_food.food[0].ripe);

    run(&light, .13f, left);
    run(&heavy, .13f, left);
    CHECK(light.player.drive.x < 0 && heavy.player.drive.x > 0);
}

static void test_charge_acceleration(void)
{
    Game light = setup();
    light.player.pos = (Vec2){-3, 0};
    light.boss.stun = 60;
    Game heavy = light;
    heavy.weight = GOAL_WEIGHT;
    Game running = heavy;
    running.player.drive = (Vec2){3.8f, 0};
    const GameInput charge = {.move = {1, 0}, .dash = true};
    game_step(&light, charge);
    game_step(&heavy, charge);
    game_step(&running, charge);
    CHECK(heavy.player.drive.x > 0 && light.player.drive.x > heavy.player.drive.x);
    CHECK(light.player.drive.x < 1 && running.player.drive.x > 3.8f && running.player.drive.x < 5);
    run(&light, .19f, (GameInput){0});
    run(&heavy, .19f, (GameInput){.move = {0, -1}});
    CHECK(heavy.player.drive.x > 4 && light.player.drive.x > heavy.player.drive.x);
    CHECK(heavy.player.drive.y == 0 && heavy.player.face.x == 1);
    const float light_peak = light.player.drive.x;
    run(&light, .18f, (GameInput){0});
    run(&heavy, .18f, (GameInput){0});
    CHECK(light.player.dash == 0 && light.player.drive.x < light_peak);
    CHECK(heavy.player.dash > 0 && heavy.player.drive.x > light_peak);
}

static void test_late_counter(void)
{
    Game g = setup();
    g.weight = GOAL_WEIGHT;
    g.player.pos = (Vec2){-1.25f, .5f};
    g.boss.pos = (Vec2){1.25f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = GAME_STEP;
    game_step(&g, (GameInput){0});
    CHECK(g.boss.drive.x < 0 && g.boss.drive.x > -1);
    run(&g, .20f, (GameInput){0});
    game_step(&g, (GameInput){.move = {1, 0}, .dash = true});
    run(&g, .15f, (GameInput){0});
    CHECK(g.hits == 1 && g.event == EVENT_HIT && g.phase == GAME_RUNNING);
}

static void test_boss_forages(void)
{
    Game g = setup();
    g.boss.energy = 20;
    g.boss.pos = g.food[1].pos;
    g.player.pos = (Vec2){7, 3};
    run(&g, .9f, (GameInput){0});
    CHECK(!g.food[1].ripe && g.boss.energy >= 26 && g.boss.energy < 37 && g.meals == 0);
}

static Game incoming_charge(float weight, float boss_weight, float energy, float speed)
{
    Game g = setup();
    g.weight = weight;
    g.boss_weight = boss_weight;
    g.player.energy = energy;
    g.player.pos = (Vec2){0, .5f};
    g.boss.pos = (Vec2){game_player_radius(&g) + game_boss_radius(&g) + .03f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss.drive = (Vec2){-speed, 0};
    g.boss_mode = BOSS_DASH;
    g.boss_timer = g.boss.dash = .3f;
    game_step(&g, (GameInput){0});
    CHECK(g.hits == 1);
    return g;
}

static void test_weighted_damage(void)
{
    Game light = incoming_charge(START_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, 8);
    Game middle = incoming_charge(125, BOSS_START_WEIGHT, FULL_ENERGY, 8);
    Game heavy = incoming_charge(GOAL_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, 8);
    CHECK(light.player.energy < 35 && light.player.energy > 0);
    CHECK(light.player.energy < middle.player.energy && middle.player.energy < heavy.player.energy);
    CHECK(light.player.shove.x < middle.player.shove.x && middle.player.shove.x < heavy.player.shove.x);
    Game grown_rival = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, 8);
    CHECK(grown_rival.player.energy < light.player.energy);
    CHECK(grown_rival.player.shove.x < light.player.shove.x);
    Game twice_mass = incoming_charge(75, 150, FULL_ENERGY, 8);
    Game slower = incoming_charge(75, 150, FULL_ENERGY, 4);
    Game equal = incoming_charge(150, 150, FULL_ENERGY, 8);
    CHECK(twice_mass.player.energy < 45 && twice_mass.player.energy > 25);
    CHECK(slower.player.energy > 60 && equal.player.energy > 60);
    CHECK(slower.player.energy > twice_mass.player.energy);
    Game after_recovery = incoming_charge(75, 150, twice_mass.player.energy + 6, 8);
    CHECK(after_recovery.phase == GAME_LOST && after_recovery.player.energy == 0);
    Game lost = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, 10, 8);
    CHECK(lost.phase == GAME_LOST && lost.player.energy == 0);
    CHECK(fabsf(lost.player.pos.x) < ARENA_X && fabsf(lost.player.pos.y) < ARENA_Y);
    float time = lost.time;
    run(&lost, 2, (GameInput){0});
    CHECK(lost.player.energy == 0 && lost.time == time);
}

static void test_boss_growth_cap(void)
{
    Game g = setup();
    CHECK(g.boss_weight == BOSS_START_WEIGHT);
    g.boss_weight = 177;
    g.boss.energy = 20;
    g.boss.recovery_delay = 60;
    g.boss.pos = g.food[1].pos;
    g.player.pos = (Vec2){7, 3};
    run(&g, .9f, (GameInput){0});
    CHECK(g.boss_weight == 177 && g.boss_pending == 3);
    g.boss.stun = 60;
    run(&g, DIGEST_TIME + .1f, (GameInput){0});
    CHECK(g.boss_weight == BOSS_MAX_WEIGHT && g.boss_pending == 0);
    g.boss.stun = 0;
    g.boss_mode = BOSS_EAT;
    g.boss_slot = 2;
    g.boss_timer = GAME_STEP;
    g.boss.pos = g.food[2].pos;
    g.boss.energy = 10;
    game_step(&g, (GameInput){0});
    CHECK(!g.food[2].ripe && g.boss_weight == BOSS_MAX_WEIGHT && g.boss_pending == 0);
}

static void test_recovery_cost(void)
{
    Game g = setup();
    g.player.pos = (Vec2){0, 0};
    g.boss_mode = BOSS_RECOVER;
    g.boss_timer = 60;
    g.player.energy = g.boss.energy = 50;
    run(&g, 2, (GameInput){0});
    CHECK(fabsf(g.player.energy - 53.2f) < .01f);
    CHECK(fabsf(g.weight - (START_WEIGHT - 3.2f * RECOVERY_WEIGHT_COST)) < .01f);
    CHECK(fabsf(g.boss.energy - 56.2f) < .02f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 6.2f * RECOVERY_WEIGHT_COST)) < .01f);
    float energy = g.player.energy, weight = g.weight;
    run(&g, .5f, (GameInput){.move = {1, 0}});
    CHECK(g.player.energy == energy && g.weight == weight);
    g.player.drive = (Vec2){0};
    g.player.pos = (Vec2){0, 0};
    g.weight = PLAYER_MIN_WEIGHT + .1f;
    g.boss_weight = BOSS_MIN_WEIGHT + .1f;
    run(&g, 1, (GameInput){0});
    CHECK(g.weight == PLAYER_MIN_WEIGHT && g.boss_weight == BOSS_MIN_WEIGHT);
    CHECK(fabsf(g.player.energy - energy - .4f) < .01f);
    energy = g.player.energy;
    run(&g, 1, (GameInput){0});
    CHECK(g.player.energy == energy);
    g.weight = GOAL_WEIGHT;
    g.player.energy = 99.99f;
    run(&g, 1, (GameInput){0});
    CHECK(g.player.energy == FULL_ENERGY && fabsf(g.weight - (GOAL_WEIGHT - .01f * RECOVERY_WEIGHT_COST)) < .001f);
    g.weight = GOAL_WEIGHT;
    g.player.energy = FULL_ENERGY;
    game_step(&g, (GameInput){.dash = true});
    run(&g, .8f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT && g.player.energy == FULL_ENERGY - DASH_COST);
}

static void test_food_energy(void)
{
    const float gains[] = {9, 13, 6};
    for (int kind = 0; kind < 3; ++kind) {
        Game g = setup();
        g.boss.stun = 60;
        g.player.pos = g.food[0].pos;
        g.player.energy = 30;
        g.player.recovery_delay = 60;
        g.food[0].kind = (FoodKind)kind;
        run(&g, .7f, (GameInput){0});
        CHECK(g.meals == 1 && g.player.energy == 30 + gains[kind]);
    }
}

static Game passing_charge(float offset, float energy)
{
    Game g = setup();
    g.player.energy = energy;
    g.player.pos = (Vec2){0, .5f};
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g.obstacles[i].pos = (Vec2){6, -3 + i * 2};
    g.boss.pos = (Vec2){1.3f, .5f + contact + offset};
    g.boss.face = (Vec2){-1, 0};
    g.boss.drive = (Vec2){-8, 0};
    g.boss_mode = BOSS_DASH;
    g.boss_timer = g.boss.dash = .3f;
    run(&g, .25f, (GameInput){0});
    return g;
}

static void test_glancing_charge(void)
{
    Game direct = incoming_charge(START_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, 8);
    Game side = passing_charge(-.02f, FULL_ENERGY);
    Game near = passing_charge(CHARGE_GRAZE * .5f, FULL_ENERGY);
    Game safe = passing_charge(CHARGE_GRAZE + .08f, FULL_ENERGY);
    CHECK(side.hits == 1 && near.hits == 1);
    CHECK(side.player.energy > direct.player.energy && side.player.energy < FULL_ENERGY);
    CHECK(near.player.energy > side.player.energy && near.player.energy < FULL_ENERGY);
    CHECK(safe.hits == 0 && safe.player.energy == FULL_ENERGY);
}

static void test_active_floor(void)
{
    Game g = setup();
    g.player.pos = (Vec2){-3, 0};
    g.boss.stun = 60;
    g.player.energy = DASH_COST;
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.player.dash > 0 && g.player.energy == MIN_ACTIVE_ENERGY && g.phase == GAME_RUNNING);
    run(&g, .65f, (GameInput){0});
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.player.dash == 0 && g.player.energy == MIN_ACTIVE_ENERGY && g.phase == GAME_RUNNING);
    CHECK(g.event == EVENT_DENIED && g.end == END_NONE);

    g = setup();
    g.weight = GOAL_WEIGHT;
    g.player.pos = (Vec2){-1.8f, .5f};
    g.boss.pos = (Vec2){1.6f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss.energy = DASH_COST;
    g.boss_mode = BOSS_AIM;
    g.boss_timer = GAME_STEP;
    game_step(&g, (GameInput){0});
    CHECK(g.boss.dash > 0 && g.boss.energy == MIN_ACTIVE_ENERGY && g.phase == GAME_RUNNING);
    CHECK(g.end == END_NONE);

    Game missed = passing_charge(CHARGE_GRAZE + .08f, MIN_ACTIVE_ENERGY);
    CHECK(missed.phase == GAME_RUNNING && missed.hits == 0 && missed.player.energy >= MIN_ACTIVE_ENERGY);
    Game grazed = passing_charge(CHARGE_GRAZE * .5f, MIN_ACTIVE_ENERGY);
    CHECK(grazed.phase == GAME_LOST && grazed.end == END_EXHAUSTED && grazed.player.energy == 0 && grazed.hits == 1);
}

static Game charge_pair(Game g, float player_speed, float boss_speed)
{
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    g.player.pos = (Vec2){0, .5f};
    g.boss.pos = (Vec2){contact + .03f, .5f};
    g.player.face = (Vec2){1, 0};
    g.boss.face = (Vec2){-1, 0};
    g.player.drive = (Vec2){player_speed, 0};
    g.boss.drive = (Vec2){-boss_speed, 0};
    g.player.shove = g.boss.shove = (Vec2){0};
    g.player.stun = g.boss.stun = g.pair_lock = 0;
    g.player.dash = player_speed > 0 ? .3f : 0;
    g.boss.dash = boss_speed > 0 ? .3f : 0;
    g.boss_mode = boss_speed > 0 ? BOSS_DASH : BOSS_RECOVER;
    g.boss_timer = .3f;
    game_step(&g, (GameInput){0});
    return g;
}

static void test_duel_finish(void)
{
    Game g = setup();
    g.weight = 190;
    g.boss_weight = BOSS_MAX_WEIGHT;
    g.boss.energy = MIN_ACTIVE_ENERGY;
    Game early = charge_pair(g, 8, 0);
    CHECK(!early.duel && early.boss.energy == 0 && early.phase == GAME_RUNNING && early.end == END_NONE);

    g.weight = 199;
    g.pending = 1;
    g.digest = GAME_STEP;
    g.boss.stun = 60;
    g.player.pos = (Vec2){0, 0};
    game_step(&g, (GameInput){0});
    CHECK(g.duel && g.weight == GOAL_WEIGHT && g.event == EVENT_200);
    g.player.energy = 80;
    run(&g, .5f, (GameInput){0});
    CHECK(g.duel && g.weight < GOAL_WEIGHT && g.phase == GAME_RUNNING);
    Game won = charge_pair(g, 8, 0);
    CHECK(won.phase == GAME_WON && won.end == END_EXHAUSTED && won.boss.energy == 0);
    float time = won.time;
    run(&won, 2, (GameInput){0});
    CHECK(won.time == time && won.boss.energy == 0 && won.end == END_EXHAUSTED);

    Game lost = incoming_charge(GOAL_WEIGHT, BOSS_MAX_WEIGHT, MIN_ACTIVE_ENERGY, 8);
    CHECK(lost.duel && lost.phase == GAME_LOST && lost.end == END_EXHAUSTED);
    game_reset(&won, 1);
    CHECK(!won.duel && won.end == END_NONE && won.phase == GAME_READY);
}

static void test_mutual_finish(void)
{
    const GamePhase expected[] = {GAME_RUNNING, GAME_WON, GAME_LOST, GAME_DRAW};
    for (int i = 0; i < 4; ++i) {
        Game g = setup();
        g.weight = GOAL_WEIGHT;
        g.boss_weight = BOSS_MAX_WEIGHT;
        g.player.energy = i & 2 ? 10 : FULL_ENERGY;
        g.boss.energy = i & 1 ? 10 : FULL_ENERGY;
        g = charge_pair(g, 7.2f, 8);
        CHECK(g.event == EVENT_CLASH && g.player.hit > 0 && g.boss.hit > 0);
        CHECK(g.player.energy < FULL_ENERGY && g.boss.energy < FULL_ENERGY);
        CHECK(g.phase == expected[i] && g.end == (i == 0 ? END_NONE : END_EXHAUSTED));
    }
}

static void test_duel_ring_out(void)
{
    for (int i = 0; i < 4; ++i) {
        Game g = setup();
        g.duel = i != 0;
        g.weight = 195;
        g.boss_mode = BOSS_RECOVER;
        g.boss_timer = 10;
        if (i != 2) g.boss.pos = (Vec2){ARENA_X + .5f, 0};
        if (i >= 2) g.player.pos = (Vec2){-ARENA_X - .5f, 0};
        game_step(&g, (GameInput){0});
        const GamePhase expected[] = {GAME_RUNNING, GAME_WON, GAME_LOST, GAME_DRAW};
        CHECK(g.phase == expected[i]);
        CHECK(g.end == (i == 0 ? END_NONE : END_RING_OUT));
        if (i == 0) CHECK(g.boss.pos.x < ARENA_X);
    }
}

static float distance_between(Vec2 a, Vec2 b)
{
    return hypotf(a.x - b.x, a.y - b.y);
}

static void test_random_obstacles(void)
{
    Game reference;
    game_reset(&reference, 1);
    int varied = 0;
    for (uint32_t seed = 1; seed <= 128; ++seed) {
        Game g, repeat;
        game_reset(&g, seed);
        game_reset(&repeat, seed);
        for (int i = 0; i < OBSTACLE_COUNT; ++i) {
            Obstacle o = g.obstacles[i];
            CHECK(distance_between(o.pos, repeat.obstacles[i].pos) == 0);
            if (distance_between(o.pos, reference.obstacles[i].pos) > .05f) ++varied;
            CHECK(fabsf(o.pos.x) + o.radius + .8f < ARENA_X);
            CHECK(fabsf(o.pos.y) + o.radius + .8f < ARENA_Y);
            CHECK(distance_between(o.pos, g.player.pos) > o.radius + .8f);
            CHECK(distance_between(o.pos, g.boss.pos) > o.radius + .8f);
            for (int j = 0; j < FOOD_COUNT; ++j)
                CHECK(distance_between(o.pos, g.food[j].pos) > o.radius + .8f);
            for (int j = 0; j < i; ++j)
                CHECK(distance_between(o.pos, g.obstacles[j].pos) > o.radius + g.obstacles[j].radius + 1.6f);
        }
    }
    CHECK(varied > 100);
}

static void test_rock_cover(void)
{
    for (uint32_t seed = 1; seed <= 24; ++seed) {
        for (int rock = 2; rock < OBSTACLE_COUNT; ++rock) {
            for (int side = 0; side < 8; ++side) {
                Game g;
                game_reset(&g, seed);
                Obstacle o = g.obstacles[rock];
                float angle = side * .78539816f;
                Vec2 dir = {cosf(angle), sinf(angle)};
                float touch = o.radius + game_player_radius(&g) + .03f;
                g.player.pos = (Vec2){o.pos.x + dir.x * touch, o.pos.y + dir.y * touch};
                g.boss.pos = (Vec2){o.pos.x - dir.x * 2.4f, o.pos.y - dir.y * 2.4f};
                if (fabsf(g.boss.pos.x) > ARENA_X - .4f || fabsf(g.boss.pos.y) > ARENA_Y - .4f ||
                    fabsf(g.player.pos.x) > ARENA_X - .4f || fabsf(g.player.pos.y) > ARENA_Y - .4f) continue;
                game_begin(&g);
                g.boss_cooldown = 0;
                game_step(&g, (GameInput){0});
                CHECK(g.boss_mode != BOSS_AIM && g.boss_mode != BOSS_DASH);
                for (int frame = 1; frame < 1800 && g.hits == 0; ++frame) game_step(&g, (GameInput){0});
                if (g.hits == 0) fprintf(stderr, "Cover seed=%u rock=%d side=%d boss=(%.2f,%.2f) player=(%.2f,%.2f) mode=%d\n",
                    (unsigned)seed, rock, side, g.boss.pos.x, g.boss.pos.y, g.player.pos.x, g.player.pos.y, g.boss_mode);
                CHECK(g.hits > 0);
            }
        }
    }
}

int main(void)
{
    test_food_and_growth();
    test_hit_and_loss();
    test_charge_and_ring_out();
    test_comeback_clash();
    test_weighted_movement();
    test_charge_acceleration();
    test_late_counter();
    test_boss_forages();
    test_weighted_damage();
    test_boss_growth_cap();
    test_recovery_cost();
    test_food_energy();
    test_glancing_charge();
    test_active_floor();
    test_duel_finish();
    test_mutual_finish();
    test_duel_ring_out();
    test_random_obstacles();
    test_rock_cover();
    puts("Gameplay tests passed.");
    return 0;
}
