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
    g.player.pos = g.food[0].pos = (Vec2){-2, 0};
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
    run(&g, 1, (GameInput){0});
    CHECK(g.food[0].ripe && g.meals == 0 && g.pending == 0);
    run(&g, .30f, (GameInput){0});
    CHECK(g.pending > 16.8f && g.weight > START_WEIGHT && !g.food[0].ripe && g.meals == 1);
    CHECK(g.player.energy == 36);
    g.player.pos = (Vec2){0, 0};
    float before = g.weight;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.weight - before - 2) < .01f);

    g.food[1] = (Food){.pos = g.player.pos, .kind = BERRY, .ripe = true};
    before = g.weight;
    run(&g, 1, (GameInput){0});
    CHECK(g.meals == 2 && fabsf(g.weight - before - 2) < .01f);
    CHECK(fabsf(g.weight + g.pending - (START_WEIGHT + 27)) < .01f);
    run(&g, 7, (GameInput){0});
    CHECK(g.pending > 0 && g.weight < START_WEIGHT + 27 && g.food[0].ripe);
    run(&g, 5, (GameInput){0});
    CHECK(g.weight == START_WEIGHT + 27 && g.pending == 0 && g.event == EVENT_GREW);
    CHECK(game_player_radius(&g) > .37f);
}

static void test_growth_to_duel(void)
{
    Game g = setup();
    g.boss.stun = 90;
    g.player.pos = (Vec2){0, 0};
    for (int i = 0; i < 9; ++i) {
        g.food[0] = (Food){.pos = g.player.pos, .kind = ACORN, .ripe = true};
        run(&g, 4, (GameInput){0});
    }
    CHECK(g.meals == 9 && !g.duel);
    CHECK(fabsf(g.weight + g.pending - GOAL_WEIGHT) < .01f);
    run(&g, 35, (GameInput){0});
    CHECK(!g.duel && g.weight > 193 && g.weight < 195 && g.pending > 5);
    run(&g, 3.5f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT && g.pending == 0 && g.duel && g.event == EVENT_200);
}

static void test_hit_and_loss(void)
{
    Game g = setup();
    g.weight = 83;
    g.pending = 13;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g.obstacles[i].pos = (Vec2){0, 12 + i * 2};
    g.player.pos = (Vec2){-5.65f, .5f};
    g.boss.pos = (Vec2){-2.0f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = .04f;
    for (int frame = 0; frame < 108 && g.hits == 0; ++frame) game_step(&g, (GameInput){0});
    CHECK(g.hits == 1 && g.event == EVENT_SPILLED && g.pending == 0);
    float after_hit = 83 + DIGEST_RATE * (g.time - GAME_STEP) - OUTER_WEIGHT_LOSS * g.time;
    CHECK(fabsf(g.weight - after_hit) < .01f && g.player.energy < FULL_ENERGY);
    run(&g, .9f, (GameInput){0});
    CHECK(g.phase == GAME_LOST && g.end == END_RING_OUT);
    game_reset(&g, 7);
    CHECK(g.hits == 0 && g.meals == 0 && g.weight == 55 && g.phase == GAME_READY);
}

static void test_charge_and_ring_out(void)
{
    for (int heavy = 0; heavy < 2; ++heavy) {
        Game g = setup();
        g.weight = heavy ? GOAL_WEIGHT : 190;
        g.player.pos = (Vec2){2.6f, .5f};
        g.boss.pos = (Vec2){5.8f, .5f};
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
        CHECK(82 - g.boss.energy > DASH_COST);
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
    CHECK(light.player.drive.x > 5 && heavy.player.drive.x > 4.4f);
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

static void test_boss_pace_and_dodge(void)
{
    Game g = setup();
    g.player.pos = (Vec2){-3, 0};
    g.boss.pos = (Vec2){4, 0};
    g.boss_cooldown = 2;
    run(&g, .2f, (GameInput){0});
    CHECK(g.boss.drive.x < -4.2f);

    g = setup();
    g.player.pos = (Vec2){-1.8f, .55f};
    g.boss.pos = (Vec2){1.6f, .55f};
    g.boss_cooldown = 0;
    g.boss.energy = FULL_ENERGY;
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && g.boss_timer == AIM_TIME);
    run(&g, .31f, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && g.boss.dash == 0);
    GameInput dodge = {.move = {0, 1}};
    run(&g, .22f, dodge);
    CHECK(g.boss_mode == BOSS_DASH && g.boss.face.y == 0);
    CHECK(g.boss.energy == FULL_ENERGY - DASH_COST);
    run(&g, .25f, dodge);
    CHECK(g.boss.drive.x < -10.5f && g.hits == 0);
    run(&g, .30f, (GameInput){0});
    CHECK(g.boss_mode == BOSS_RECOVER && g.boss_timer < .65f);
    CHECK(g.hits == 0 && g.player.energy == FULL_ENERGY && g.phase == GAME_RUNNING);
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
    g.player.pos = (Vec2){4, 1};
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
    const float fast = 9.4f;
    Game light = incoming_charge(START_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    Game middle = incoming_charge(125, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    Game heavy = incoming_charge(GOAL_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    CHECK(light.player.energy < 35 && light.player.energy > 0);
    CHECK(light.player.energy < middle.player.energy && middle.player.energy < heavy.player.energy);
    CHECK(light.player.shove.x < middle.player.shove.x && middle.player.shove.x < heavy.player.shove.x);
    Game grown_rival = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, fast);
    CHECK(grown_rival.player.energy < light.player.energy);
    CHECK(grown_rival.player.shove.x < light.player.shove.x);
    Game peak = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, BOSS_CHARGE_SPEED);
    CHECK(peak.phase == GAME_RUNNING && peak.player.energy > 0 && peak.player.energy < grown_rival.player.energy);
    Game twice_mass = incoming_charge(75, 150, FULL_ENERGY, fast);
    Game slower = incoming_charge(75, 150, FULL_ENERGY, fast * .5f);
    Game equal = incoming_charge(150, 150, FULL_ENERGY, fast);
    CHECK(twice_mass.player.energy < 45 && twice_mass.player.energy > 25);
    CHECK(slower.player.energy > 60 && equal.player.energy > 60);
    CHECK(slower.player.energy > twice_mass.player.energy);
    Game after_recovery = incoming_charge(75, 150, twice_mass.player.energy + 6, fast);
    CHECK(after_recovery.phase == GAME_LOST && after_recovery.player.energy == 0);
    Game lost = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, 10, 8);
    CHECK(lost.phase == GAME_LOST && lost.player.energy == 0);
    CHECK(hypotf(lost.player.pos.x, lost.player.pos.y) < ARENA_RADIUS);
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
    g.boss.pos = g.food[1].pos = (Vec2){0, -2};
    g.food[1].kind = ACORN;
    g.food[2].pos = (Vec2){2, 0};
    g.player.pos = (Vec2){4, 1};
    run(&g, .57f, (GameInput){0});
    CHECK(g.boss_weight > 177 && g.boss_pending > 2.5f);
    CHECK(fabsf(g.boss_weight + g.boss_pending - BOSS_MAX_WEIGHT) < .01f);
    g.boss.stun = 60;
    float before = g.boss_weight;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.boss_weight - before - 2) < .01f);
    run(&g, .6f, (GameInput){0});
    CHECK(g.boss_weight == BOSS_MAX_WEIGHT && g.boss_pending == 0);
    g.boss.stun = 0;
    g.boss_mode = BOSS_EAT;
    g.boss_slot = 2;
    g.boss.pos = g.food[2].pos;
    g.food[2].kind = BERRY;
    g.boss.energy = 10;
    run(&g, .3f, (GameInput){0});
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

static int meal_frames(FoodKind kind, float weight, bool boss, float energy_gain)
{
    Game g = setup();
    g.player.pos = (Vec2){-1.6f, 0};
    g.boss.pos = (Vec2){1.6f, 0};
    g.boss_cooldown = 60;
    Pig *eater = boss ? &g.boss : &g.player;
    eater->energy = 30;
    eater->recovery_delay = 60;
    if (boss) {
        g.boss_weight = weight;
        g.player.stun = 60;
    } else {
        g.weight = weight;
        g.boss.stun = 60;
    }
    g.food[0] = (Food){.pos = eater->pos, .kind = kind, .ripe = true};
    int frames = 0;
    while (frames < 180 && g.food[0].ripe) {
        game_step(&g, (GameInput){0});
        ++frames;
    }
    CHECK(!g.food[0].ripe && g.meals == (boss ? 0 : 1));
    CHECK(eater->energy == 30 + energy_gain);
    CHECK(g.eat_progress == 0 && g.boss_eat_progress == 0);
    return frames;
}

static void test_weighted_eating(void)
{
    const float gains[] = {9, 13, 6};
    const float light_seconds[] = {.67f, 1.05f, 1.28f};
    const float boss_seconds[] = {.37f, .58f, .70f};
    int previous_light = 0, previous_boss = 0;
    for (int kind = BERRY; kind <= ACORN; ++kind) {
        int light = meal_frames((FoodKind)kind, START_WEIGHT, false, gains[kind]);
        int middle = meal_frames((FoodKind)kind, BOSS_START_WEIGHT, false, gains[kind]);
        int heavy = meal_frames((FoodKind)kind, GOAL_WEIGHT, false, gains[kind]);
        int rival = meal_frames((FoodKind)kind, BOSS_START_WEIGHT, true, gains[kind]);
        CHECK(fabsf(light * GAME_STEP - light_seconds[kind]) < .02f);
        CHECK(fabsf(rival * GAME_STEP - boss_seconds[kind]) < .02f);
        CHECK(light > previous_light && rival > previous_boss);
        CHECK(light > middle && middle > heavy && rival == middle + 1);
        CHECK(meal_frames((FoodKind)kind, BOSS_MIN_WEIGHT, true, gains[kind]) > rival);
        CHECK(meal_frames((FoodKind)kind, BOSS_MAX_WEIGHT, true, gains[kind]) < rival);
        previous_light = light;
        previous_boss = rival;
    }

    Game race = setup();
    race.player.pos = (Vec2){-.68f, 0};
    race.boss.pos = (Vec2){.68f, 0};
    race.food[0] = (Food){.pos = {0, 0}, .kind = ACORN, .ripe = true};
    race.boss.energy = 20;
    run(&race, .4f, (GameInput){0});
    CHECK(race.food[0].ripe && race.boss_mode == BOSS_EAT);
    CHECK(race.boss_eat_progress > race.eat_progress && race.eat_progress > 0);
    run(&race, .35f, (GameInput){0});
    CHECK(!race.food[0].ripe && race.meals == 0 && race.boss_pending > 0);
    CHECK(race.eat_progress == 0 && race.boss_eat_progress == 0);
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
    g.boss.drive = (Vec2){-BOSS_CHARGE_SPEED, 0};
    g.boss_mode = BOSS_DASH;
    g.boss_timer = g.boss.dash = .3f;
    run(&g, .25f, (GameInput){0});
    return g;
}

static Game outgoing_charge(bool graze)
{
    Game g = setup();
    g.weight = GOAL_WEIGHT;
    g.boss.energy = FULL_ENERGY;
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    g.player.pos = (Vec2){0, 0};
    g.player.drive = (Vec2){8, 0};
    g.player.dash = .3f;
    g.boss.pos = graze ? (Vec2){.16f, contact + CHARGE_GRAZE * .5f} : (Vec2){contact + .03f, 0};
    g.boss.stun = 60;
    game_step(&g, (GameInput){0});
    return g;
}

static void test_glancing_charge(void)
{
    Game direct = incoming_charge(START_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, BOSS_CHARGE_SPEED);
    Game side = passing_charge(-.02f, FULL_ENERGY);
    Game near = passing_charge(CHARGE_GRAZE * .5f, FULL_ENERGY);
    Game safe = passing_charge(CHARGE_GRAZE + .08f, FULL_ENERGY);
    CHECK(side.hits == 1 && near.hits == 1);
    float half_damage = (FULL_ENERGY - direct.player.energy) * .5f;
    CHECK(fabsf(FULL_ENERGY - side.player.energy - half_damage) < .01f);
    CHECK(fabsf(FULL_ENERGY - near.player.energy - half_damage) < .01f);
    CHECK(hypotf(near.player.shove.x, near.player.shove.y) < fabsf(direct.player.shove.x) * .25f);
    CHECK(safe.hits == 0 && safe.player.energy == FULL_ENERGY);

    Game player_direct = outgoing_charge(false), player_graze = outgoing_charge(true);
    CHECK(player_direct.event == EVENT_RIVAL_HIT && player_graze.event == EVENT_RIVAL_HIT);
    CHECK(player_direct.boss.energy < FULL_ENERGY);
    CHECK(fabsf(FULL_ENERGY - player_graze.boss.energy - (FULL_ENERGY - player_direct.boss.energy) * .5f) < .01f);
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
    g.boss.stun = 60;
    g.player.pos = (Vec2){0, 0};
    run(&g, .55f, (GameInput){0});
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
        const float diagonal = (ARENA_RADIUS + .02f) * .70710678f;
        if (i != 2) g.boss.pos = (Vec2){diagonal, diagonal};
        if (i >= 2) g.player.pos = (Vec2){-diagonal, -diagonal};
        game_step(&g, (GameInput){0});
        const GamePhase expected[] = {GAME_RUNNING, GAME_WON, GAME_LOST, GAME_DRAW};
        CHECK(g.phase == expected[i]);
        CHECK(g.end == (i == 0 ? END_NONE : END_RING_OUT));
        if (i == 0) CHECK(hypotf(g.boss.pos.x, g.boss.pos.y) < ARENA_RADIUS);
    }
}

static float distance_between(Vec2 a, Vec2 b)
{
    return hypotf(a.x - b.x, a.y - b.y);
}

static void test_outer_ring_weight(void)
{
    Game g = setup();
    const float band = (ARENA_RADIUS + INNER_RADIUS) * .5f;
    CHECK(!game_in_outer_ring((Vec2){INNER_RADIUS, 0}));
    CHECK(game_in_outer_ring((Vec2){0, ARENA_RADIUS}));
    CHECK(!game_in_outer_ring((Vec2){ARENA_RADIUS + .1f, 0}));
    g.player.pos = (Vec2){-band * .70710678f, -band * .70710678f};
    g.boss.pos = (Vec2){band, 0};
    g.boss.stun = 60;
    g.weight = GOAL_WEIGHT;
    run(&g, 1, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && g.duel);
    CHECK(fabsf(g.weight - (GOAL_WEIGHT - 5)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 5)) < .01f);
    CHECK(g.player.energy == FULL_ENERGY && g.boss.energy == 82);

    g.pending = g.boss_pending = 5;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.weight - (GOAL_WEIGHT - 8)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 8)) < .01f);
    CHECK(fabsf(g.pending - 3) < .01f && fabsf(g.boss_pending - 3) < .01f);
    CHECK(g.player.energy == FULL_ENERGY && g.boss.energy == 82 && g.duel);

    g.pending = g.boss_pending = 0;
    g.weight = PLAYER_MIN_WEIGHT + .1f;
    g.boss_weight = BOSS_MIN_WEIGHT + .1f;
    run(&g, 1, (GameInput){0});
    CHECK(g.weight == PLAYER_MIN_WEIGHT && g.boss_weight == BOSS_MIN_WEIGHT && g.duel);
    g.player.pos = (Vec2){0, 0};
    g.boss.pos = (Vec2){2, 0};
    g.weight = 100;
    g.boss_weight = 150;
    run(&g, 1, (GameInput){0});
    CHECK(g.weight == 100 && g.boss_weight == 150);
}

static void test_circular_movement(void)
{
    Game g = setup();
    g.boss.stun = 60;
    g.player.pos = (Vec2){4.2f, 4.2f};
    run(&g, .5f, (GameInput){.move = {1,1}, .dash = true});
    CHECK(g.phase == GAME_RUNNING && game_in_outer_ring(g.player.pos));
    float distance = hypotf(g.player.pos.x, g.player.pos.y);
    CHECK(fabsf(distance - (ARENA_RADIUS - .25f)) < .01f);
    Vec2 previous = g.player.pos;
    run(&g, .35f, (GameInput){.move = {1,-1}});
    CHECK(g.player.pos.x > previous.x + .2f && g.player.pos.y < previous.y - .2f);
    CHECK(hypotf(g.player.pos.x, g.player.pos.y) <= ARENA_RADIUS - .24f);
    g.player.drive = (Vec2){0};
    g.player.shove = (Vec2){7, 7};
    run(&g, .3f, (GameInput){0});
    CHECK(g.phase == GAME_LOST && g.end == END_RING_OUT);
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
        for (int i = 0; i < FOOD_COUNT; ++i)
            CHECK(hypotf(g.food[i].pos.x, g.food[i].pos.y) < ARENA_RADIUS - .5f);
        for (int i = 0; i < OBSTACLE_COUNT; ++i) {
            Obstacle o = g.obstacles[i];
            CHECK(distance_between(o.pos, repeat.obstacles[i].pos) == 0);
            if (distance_between(o.pos, reference.obstacles[i].pos) > .05f) ++varied;
            CHECK(hypotf(o.pos.x, o.pos.y) + o.radius + .85f < ARENA_RADIUS);
            CHECK(distance_between(o.pos, g.player.pos) > o.radius + .85f);
            CHECK(distance_between(o.pos, g.boss.pos) > o.radius + .85f);
            for (int j = 0; j < FOOD_COUNT; ++j)
                CHECK(distance_between(o.pos, g.food[j].pos) >= o.radius + .85f);
            for (int j = 0; j < i; ++j)
                CHECK(distance_between(o.pos, g.obstacles[j].pos) >= o.radius + g.obstacles[j].radius + 1.7f);
        }
    }
    CHECK(varied > 100);
}

static void test_rock_cover(void)
{
    int tested = 0, outer = 0;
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
                if (hypotf(g.boss.pos.x, g.boss.pos.y) > ARENA_RADIUS - .4f ||
                    hypotf(g.player.pos.x, g.player.pos.y) > ARENA_RADIUS - .4f) continue;
                ++tested;
                if (game_in_outer_ring(g.player.pos)) ++outer;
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
    CHECK(tested > 250 && outer > 25);
}

int main(void)
{
    test_food_and_growth();
    test_growth_to_duel();
    test_hit_and_loss();
    test_charge_and_ring_out();
    test_comeback_clash();
    test_weighted_movement();
    test_charge_acceleration();
    test_boss_pace_and_dodge();
    test_late_counter();
    test_boss_forages();
    test_weighted_damage();
    test_boss_growth_cap();
    test_recovery_cost();
    test_weighted_eating();
    test_glancing_charge();
    test_active_floor();
    test_duel_finish();
    test_mutual_finish();
    test_duel_ring_out();
    test_outer_ring_weight();
    test_circular_movement();
    test_random_obstacles();
    test_rock_cover();
    puts("Gameplay tests passed.");
    return 0;
}
