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
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g.obstacles[i].pos = (Vec2){0, 12 + i * 2};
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
    dashing.player.energy = UNSAFE_ENERGY;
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

static void test_growth_to_king(void)
{
    Game g = setup();
    g.boss.stun = 90;
    g.player.pos = (Vec2){0, 0};
    for (int i = 0; i < 9; ++i) {
        g.food[0] = (Food){.pos = g.player.pos, .kind = ACORN, .ripe = true};
        run(&g, 4, (GameInput){0});
    }
    CHECK(g.meals == 9 && !g.ascended);
    CHECK(fabsf(g.weight + g.pending - GOAL_WEIGHT) < .01f);
    run(&g, 35, (GameInput){0});
    CHECK(!g.ascended && g.weight > 193 && g.weight < 195 && g.pending > 5);
    run(&g, 3.5f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT && g.pending == 0 && g.ascended && g.phase == GAME_RUNNING);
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
    Game g = setup();
    g.weight = 190;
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
    CHECK(g.event == EVENT_RIVAL_HIT && 82 - g.boss.energy > DASH_COST);
    CHECK(g.phase == GAME_RUNNING && hypotf(g.boss.pos.x, g.boss.pos.y) < ARENA_RADIUS);
}

static void test_comeback_clash(void)
{
    const float weights[] = {55, 145, GOAL_WEIGHT - 1};
    const GameEvent results[] = {EVENT_HIT, EVENT_CLASH, EVENT_CLASH};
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

static void test_paid_clash(void)
{
    const float energies[] = {FULL_ENERGY, UNSAFE_ENERGY};
    for (int i = 0; i < 2; ++i) {
        Game g = setup();
        g.weight = g.boss_weight = 150;
        g.player.energy = g.boss.energy = energies[i];
        g.player.pos = (Vec2){-1.1f, .5f};
        g.boss.pos = (Vec2){1.1f, .5f};
        g.boss.face = (Vec2){-1, 0};
        g.boss_mode = BOSS_AIM;
        g.boss_timer = GAME_STEP;
        game_step(&g, (GameInput){.move = {1, 0}, .dash = true});
        float after_dash = energies[i] - DASH_COST;
        CHECK(g.player.energy == after_dash && g.boss.energy == after_dash);
        CHECK(g.player.dash_spent == DASH_COST && g.boss.dash_spent == DASH_COST);
        for (int step = 0; step < GAME_HZ / 2 && g.event != EVENT_CLASH; ++step)
            game_step(&g, (GameInput){0});
        CHECK(g.event == EVENT_CLASH && g.player.impact.kind == IMPACT_HIT && g.boss.impact.kind == IMPACT_HIT);
        float loss = fminf(after_dash, DASH_RETURN);
        CHECK(g.player.impact.energy_loss == loss && g.boss.impact.energy_loss == loss);
        CHECK(g.player.energy == after_dash - loss && g.boss.energy == g.player.energy);
        CHECK(g.player.stun == g.boss.stun && g.player.stun > 0);
        CHECK(fabsf(g.player.shove.x + g.boss.shove.x) < .001f);
        CHECK(loss == after_dash ? g.phase == GAME_LOST && g.end == END_EXHAUSTED : g.phase == GAME_RUNNING);
    }
}

static void test_stronger_charge_priority(void)
{
    for (int i = 0; i < 2; ++i) {
        Game g = setup();
        g.weight = g.boss_weight = 150;
        g.player = (Pig){.pos = {-.4f, 0}, .face = {1, 0}, .energy = FULL_ENERGY, .dash = .2f, .dash_spent = DASH_COST};
        g.boss = (Pig){.pos = {.4f, 0}, .face = {-1, 0}, .energy = FULL_ENERGY, .dash = .2f, .dash_spent = DASH_COST};
        Pig *stronger = i == 0 ? &g.player : &g.boss, *weaker = i == 0 ? &g.boss : &g.player;
        stronger->drive = (Vec2){9 * stronger->face.x, 0};
        weaker->drive = (Vec2){4 * weaker->face.x, 0};
        g.boss_mode = BOSS_DASH;
        g.boss_timer = g.boss.dash;
        game_step(&g, (GameInput){0});
        CHECK(stronger->impact.kind == IMPACT_NONE && stronger->energy == FULL_ENERGY);
        CHECK(weaker->impact.kind == IMPACT_HIT && weaker->impact.energy_loss == DASH_RETURN);
        CHECK(weaker->drive.x == 0 && weaker->stun > 0);
        CHECK(stronger->dash == 0 && fabsf(stronger->drive.x) > 2 && fabsf(stronger->drive.x) < 2.5f);
    }
}

static void test_weighted_movement(void)
{
    Game light = setup();
    light.player.pos = (Vec2){-2, 0};
    light.boss.stun = 60;
    Game middle = light, heavy = light;
    middle.weight = 125;
    heavy.weight = GOAL_WEIGHT - 1;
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
    heavy.weight = GOAL_WEIGHT - 1;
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
    CHECK(g.boss.drive.x < -4.6f);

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
    CHECK(g.boss_mode == BOSS_RECOVER && g.boss_timer < .70f);
    CHECK(g.hits == 0 && g.player.energy == FULL_ENERGY && g.phase == GAME_RUNNING);
}

static void test_late_counter(void)
{
    Game g = setup();
    g.weight = GOAL_WEIGHT - 1;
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

static void test_ram_return_and_free_combo(void)
{
    Game incoming = setup();
    incoming.weight = incoming.boss_weight = 150;
    incoming.player.pos = (Vec2){0, .5f};
    incoming.player.recovery_delay = 60;
    float contact = game_player_radius(&incoming) + game_boss_radius(&incoming);
    incoming.boss.pos = (Vec2){contact + .03f, .5f};
    incoming.boss.face = (Vec2){-1, 0};
    incoming.boss.drive = (Vec2){-9.4f, 0};
    incoming.boss.dash = .3f;
    incoming.boss.dash_spent = DASH_COST;
    incoming.boss_mode = BOSS_DASH;
    incoming.boss_timer = .3f;
    game_step(&incoming, (GameInput){0});
    CHECK(incoming.player.impact.kind == IMPACT_HIT);
    CHECK(incoming.player.impact.energy_loss >= 3.0f * DASH_COST);

    Game outgoing = setup();
    outgoing.weight = outgoing.boss_weight = 150;
    outgoing.player.pos = (Vec2){0, .5f};
    outgoing.player.face = (Vec2){1, 0};
    outgoing.player.drive = (Vec2){9.4f, 0};
    outgoing.player.dash = .3f;
    outgoing.player.dash_spent = DASH_COST;
    outgoing.boss.pos = (Vec2){game_player_radius(&outgoing) + game_boss_radius(&outgoing) + .03f, .5f};
    outgoing.boss.stun = 60;
    outgoing.boss.recovery_delay = 60;
    game_step(&outgoing, (GameInput){0});
    CHECK(outgoing.boss.impact.kind == IMPACT_HIT);
    CHECK(outgoing.boss.impact.energy_loss >= 3.0f * DASH_COST);

    Game combo = outgoing;
    combo.player.energy = 50;
    combo.player.dash = 0;
    combo.player.dash_spent = 0;
    combo.player.pos = (Vec2){0, .5f};
    combo.boss.pos = (Vec2){game_player_radius(&combo) + game_boss_radius(&combo) + .38f, .5f};
    combo.boss.stun = 60;
    combo.boss.energy = FULL_ENERGY;
    combo.boss.counter_window = TERRAIN_OPENING_TIME;
    float before = combo.player.energy;
    game_step(&combo, (GameInput){.follow_up = true});
    CHECK(combo.player.energy >= before && combo.player.dash_spent == 0);
    CHECK(combo.boss.energy == FULL_ENERGY - combo.boss.impact.energy_loss);
}

static void test_symmetric_rules(void)
{
    const float speed = 9.4f;
    Game incoming = incoming_charge(150, 150, FULL_ENERGY, speed);
    float damage = FULL_ENERGY - incoming.player.energy;
    float shove = fabsf(incoming.player.shove.x);
    CHECK(incoming.hits == 1 && incoming.player.impact.kind == IMPACT_HIT);
    CHECK(damage > 0 && fabsf(incoming.player.impact.energy_loss - damage) < .01f);

    Game outgoing = setup();
    outgoing.weight = 150;
    outgoing.boss_weight = 150;
    outgoing.boss.energy = FULL_ENERGY;
    float contact = game_player_radius(&outgoing) + game_boss_radius(&outgoing);
    outgoing.player.pos = (Vec2){0, .5f};
    outgoing.player.face = (Vec2){1, 0};
    outgoing.player.drive = (Vec2){speed, 0};
    outgoing.player.dash = .3f;
    outgoing.boss.pos = (Vec2){contact + .03f, .5f};
    outgoing.boss.stun = 60;
    game_step(&outgoing, (GameInput){0});
    CHECK(outgoing.boss.impact.kind == IMPACT_HIT);
    CHECK(fabsf(FULL_ENERGY - outgoing.boss.energy - damage) < .01f);
    CHECK(fabsf(fabsf(outgoing.boss.shove.x) - shove) < .01f);

    Game boss_recovery = setup();
    boss_recovery.weight = boss_recovery.boss_weight = 150;
    boss_recovery.player.pos = (Vec2){0, 0};
    boss_recovery.boss_mode = BOSS_RECOVER;
    boss_recovery.boss_timer = 60;
    boss_recovery.player.energy = boss_recovery.boss.energy = 50;
    Game player_recovery = boss_recovery;
    player_recovery.boss_mode = BOSS_PRESS;
    player_recovery.boss.stun = 60;
    run(&boss_recovery, 2, (GameInput){0});
    run(&player_recovery, 2, (GameInput){0});
    CHECK(fabsf(boss_recovery.player.energy - boss_recovery.boss.energy) < .01f);
    CHECK(fabsf(player_recovery.player.energy - boss_recovery.player.energy) < .01f);
    CHECK(fabsf(boss_recovery.weight - boss_recovery.boss_weight) < .01f);

    Game boss_pace = setup();
    boss_pace.weight = boss_pace.boss_weight = 150;
    boss_pace.player.pos = (Vec2){-3, 0};
    boss_pace.boss.pos = (Vec2){4, 0};
    boss_pace.boss_cooldown = 2;
    run(&boss_pace, .2f, (GameInput){0});
    Game player_pace = setup();
    player_pace.weight = player_pace.boss_weight = 150;
    player_pace.player.pos = (Vec2){-3, 0};
    player_pace.boss.pos = (Vec2){4, 0};
    player_pace.boss.stun = 60;
    run(&player_pace, .2f, (GameInput){.move = {-1, 0}});
    CHECK(fabsf(fabsf(boss_pace.boss.drive.x) - fabsf(player_pace.player.drive.x)) < .01f);
}

static void test_weighted_damage(void)
{
    const float fast = 9.4f;
    Game light = incoming_charge(START_WEIGHT, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    Game middle = incoming_charge(125, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    Game heavy = incoming_charge(GOAL_WEIGHT - 1, BOSS_START_WEIGHT, FULL_ENERGY, fast);
    CHECK(light.player.energy < 35 && light.player.energy > 0);
    CHECK(light.player.energy < middle.player.energy && middle.player.energy < heavy.player.energy);
    CHECK(light.player.shove.x < middle.player.shove.x && middle.player.shove.x < heavy.player.shove.x);
    Game grown_rival = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, fast);
    CHECK(grown_rival.player.energy < light.player.energy);
    CHECK(grown_rival.player.shove.x < light.player.shove.x);
    Game peak = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, fast * 1.2f);
    CHECK(peak.phase == GAME_LOST && peak.player.energy == 0);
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
    g.boss_weight = BOSS_MAX_WEIGHT - 3;
    g.boss.energy = 20;
    g.boss.recovery_delay = 60;
    g.boss.pos = g.food[1].pos = (Vec2){0, -2};
    g.food[1].kind = ACORN;
    g.food[2].pos = (Vec2){2, 0};
    g.player.pos = (Vec2){4, 1};
    run(&g, .57f, (GameInput){0});
    CHECK(g.boss_weight > BOSS_MAX_WEIGHT - 3 && g.boss_pending > 2.5f);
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
    CHECK(fabsf(g.boss.energy - 53.2f) < .02f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 3.2f * RECOVERY_WEIGHT_COST)) < .01f);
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
    g.weight = GOAL_WEIGHT - 1;
    g.player.energy = 99.99f;
    run(&g, 1, (GameInput){0});
    CHECK(g.player.energy == FULL_ENERGY && fabsf(g.weight - (GOAL_WEIGHT - 1 - .01f * RECOVERY_WEIGHT_COST)) < .001f);
    g.weight = GOAL_WEIGHT - 1;
    g.player.energy = FULL_ENERGY;
    game_step(&g, (GameInput){.dash = true});
    run(&g, .8f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT - 1 && g.player.energy == FULL_ENERGY - DASH_COST);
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
        int heavy = meal_frames((FoodKind)kind, GOAL_WEIGHT - 1, false, gains[kind]);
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
    g.player.recovery_delay = 60;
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
    g.weight = GOAL_WEIGHT - 1;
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
    CHECK(direct.player.impact.kind == IMPACT_HIT && direct.player.impact.time == IMPACT_NOTICE_TIME);
    CHECK(side.player.impact.kind == IMPACT_GRAZE && near.player.impact.kind == IMPACT_GRAZE);
    CHECK(safe.player.impact.kind == IMPACT_NONE && safe.player.impact.time == 0);
    CHECK(fabsf(direct.player.impact.pos.x - direct.player.pos.x - game_player_radius(&direct)) < .01f);
    CHECK(fabsf(direct.player.impact.energy_loss - (FULL_ENERGY - direct.player.energy)) < .01f);
    float half_damage = (FULL_ENERGY - direct.player.energy) * .5f;
    CHECK(fabsf(near.player.impact.energy_loss - half_damage) < .01f);
    CHECK(fabsf(FULL_ENERGY - side.player.energy - half_damage) < .01f);
    CHECK(fabsf(FULL_ENERGY - near.player.energy - half_damage) < .01f);
    CHECK(hypotf(near.player.shove.x, near.player.shove.y) < fabsf(direct.player.shove.x) * .25f);
    CHECK(safe.hits == 0 && safe.player.energy == FULL_ENERGY);

    Game player_direct = outgoing_charge(false), player_graze = outgoing_charge(true);
    CHECK(player_direct.event == EVENT_RIVAL_HIT && player_graze.event == EVENT_RIVAL_HIT);
    CHECK(player_direct.boss.impact.kind == IMPACT_HIT && player_graze.boss.impact.kind == IMPACT_GRAZE);
    CHECK(player_direct.boss.energy < FULL_ENERGY);
    CHECK(fabsf(FULL_ENERGY - player_graze.boss.energy - (FULL_ENERGY - player_direct.boss.energy) * .5f) < .01f);
}

static void test_paid_graze(void)
{
    for (int i = 0; i < 2; ++i) {
        Game g = setup();
        g.weight = g.boss_weight = 150;
        g.boss.energy = FULL_ENERGY;
        Pig *attacker = i == 0 ? &g.player : &g.boss, *defender = i == 0 ? &g.boss : &g.player;
        float contact = game_player_radius(&g) + game_boss_radius(&g);
        attacker->pos = (Vec2){-.16f, contact + CHARGE_GRAZE * .5f};
        attacker->face = (Vec2){1, 0};
        attacker->drive = (Vec2){5, 0};
        defender->pos = (Vec2){0, 0};
        g.boss_mode = i == 0 ? BOSS_RECOVER : BOSS_AIM;
        g.boss_timer = i == 0 ? 1 : GAME_STEP;
        game_step(&g, (GameInput){.dash = i == 0});
        CHECK(attacker->energy == FULL_ENERGY - DASH_COST && attacker->dash_spent == DASH_COST);
        CHECK(defender->impact.kind == IMPACT_GRAZE && defender->impact.energy_loss == DASH_RETURN);
        CHECK(defender->energy == FULL_ENERGY - DASH_RETURN);
    }
}

static void test_active_floor(void)
{
    Game g = setup();
    g.player.pos = (Vec2){-3, 0};
    g.boss.stun = 60;
    g.player.energy = UNSAFE_ENERGY - 1;
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.player.dash == 0 && g.player.energy == UNSAFE_ENERGY - 1 && g.phase == GAME_RUNNING);
    CHECK(g.event == EVENT_UNSAFE && g.end == END_NONE);

    g.player.energy = UNSAFE_ENERGY;
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.player.dash > 0 && g.player.energy == LOW_ENERGY && g.phase == GAME_RUNNING);
    CHECK(g.player.dash_notice == DASH_NOTICE_TIME && g.player.dash_spent == DASH_COST);
    run(&g, .65f, (GameInput){0});
    float notice = g.player.dash_notice;
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.player.dash == 0 && g.player.energy == LOW_ENERGY && g.phase == GAME_RUNNING);
    CHECK(g.event == EVENT_UNSAFE && g.end == END_NONE && g.player.dash_notice < notice);
    run(&g, .3f, (GameInput){0});
    CHECK(g.player.dash_notice == 0);

    g = setup();
    g.weight = GOAL_WEIGHT - 1;
    g.player.pos = (Vec2){-1.8f, .5f};
    g.boss.pos = (Vec2){1.6f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss.energy = UNSAFE_ENERGY;
    g.boss_mode = BOSS_AIM;
    g.boss_timer = GAME_STEP;
    game_step(&g, (GameInput){0});
    CHECK(g.boss.dash > 0 && g.boss.energy == LOW_ENERGY && g.phase == GAME_RUNNING);
    CHECK(g.boss.dash_notice == DASH_NOTICE_TIME && g.boss.dash_spent == DASH_COST);
    CHECK(g.end == END_NONE);

    Game missed = passing_charge(CHARGE_GRAZE + .08f, MIN_ACTIVE_ENERGY);
    CHECK(missed.phase == GAME_RUNNING && missed.hits == 0 && missed.player.energy >= MIN_ACTIVE_ENERGY);
    Game grazed = passing_charge(CHARGE_GRAZE * .5f, MIN_ACTIVE_ENERGY);
    CHECK(grazed.phase == GAME_LOST && grazed.end == END_EXHAUSTED && grazed.player.energy == 0 && grazed.hits == 1);
    CHECK(grazed.player.impact.kind == IMPACT_GRAZE && grazed.player.impact.energy_loss == MIN_ACTIVE_ENERGY);
}

static void test_charge_danger(void)
{
    Game g = setup();
    g.player.pos = (Vec2){-1.6f, .5f};
    g.boss.pos = (Vec2){1.6f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = AIM_TIME;
    CHECK(!game_charge_lethal(&g));
    g.player.energy = 60;
    CHECK(game_charge_lethal(&g));
    g.weight = GOAL_WEIGHT - 1;
    CHECK(!game_charge_lethal(&g));
    g.player.energy = DASH_RETURN;
    CHECK(game_charge_lethal(&g));
    g.player.pos.y += game_player_radius(&g) + game_boss_radius(&g) + CHARGE_GRAZE + .02f;
    CHECK(!game_charge_lethal(&g));
    g.player.pos = (Vec2){-1.6f, .5f};
    g.boss_mode = BOSS_DASH;
    g.boss_timer = .02f;
    CHECK(!game_charge_lethal(&g));
    g.boss.pos.x = -.3f;
    CHECK(game_charge_lethal(&g));
    g.boss_mode = BOSS_RECOVER;
    CHECK(!game_charge_lethal(&g));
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
    g.player.stun = g.boss.stun = 0;
    g.player.dash = player_speed > 0 ? .3f : 0;
    g.boss.dash = boss_speed > 0 ? .3f : 0;
    g.boss_mode = boss_speed > 0 ? BOSS_DASH : BOSS_RECOVER;
    g.boss_timer = .3f;
    game_step(&g, (GameInput){0});
    return g;
}

static Game terrain_bait(Game g, Vec2 obstacle, Vec2 toward, float lock_time)
{
    g.player.pos = (Vec2){obstacle.x - 1.45f * toward.x, obstacle.y - 1.45f * toward.y};
    g.boss.pos = (Vec2){obstacle.x - 3.55f * toward.x, obstacle.y - 3.55f * toward.y};
    g.boss.energy = FULL_ENERGY;
    g.boss.recovery_delay = 60;
    g.boss_cooldown = 0;
    for (int i = 0; i < FOOD_COUNT; ++i) g.food[i] = (Food){.respawn = 60};
    if (hypotf(g.boss.pos.x, g.boss.pos.y) > ARENA_RADIUS - .25f) return g;
    game_step(&g, (GameInput){0});
    float dodge_at = -1;
    for (int i = 0; i < 130 && (g.boss_mode == BOSS_AIM || g.boss_mode == BOSS_DASH); ++i) {
        if (dodge_at < 0 && g.boss_mode == BOSS_AIM && g.boss_timer <= lock_time) dodge_at = g.time;
        bool dodge = dodge_at >= 0 && g.time - dodge_at < .32f;
        game_step(&g, dodge ? (GameInput){.move = {toward.y, -toward.x}} : (GameInput){0});
    }
    return g;
}

static void test_terrain_counter(void)
{
    Game lane = setup();
    Vec2 center = {0}, east = {1, 0};
    lane.obstacles[2] = (Obstacle){.radius = .60f};
    Game success = terrain_bait(lane, center, east, BOSS_AIM_LOCK);
    CHECK(success.hits == 0 && success.player.energy == FULL_ENERGY);
    CHECK(success.boss.impact.kind == IMPACT_COUNTER && !success.boss.impact.tree);
    CHECK(success.boss.impact.weight_loss > 18 && success.boss.impact.weight_loss <= 24);
    CHECK(success.boss_weight == BOSS_START_WEIGHT - success.boss.impact.weight_loss);
    CHECK(success.boss.energy == FULL_ENERGY - DASH_COST && success.boss_mode == BOSS_RECOVER);
    CHECK(success.boss.stun > .6f && success.boss.counter_window == TERRAIN_OPENING_TIME);

    Game chase = success;
    for (int i = 0; i < GAME_HZ / 2 && chase.combo_count == 0; ++i) {
        Vec2 toward = {chase.boss.pos.x - chase.player.pos.x, chase.boss.pos.y - chase.player.pos.y};
        game_step(&chase, (GameInput){.move = toward, .follow_up = i % (GAME_HZ / 10) == 0});
    }
    CHECK(chase.boss.impact.kind == IMPACT_COMBO && chase.combo_count == 1 && chase.boss.impact.energy_loss >= 11);

    Game camp = terrain_bait(lane, center, east, -1);
    CHECK(camp.hits == 1 && camp.boss.counter_window == 0 && camp.boss_weight == BOSS_START_WEIGHT);
    Game early = terrain_bait(lane, center, east, AIM_TIME);
    CHECK(early.boss.counter_window == 0 && early.boss_weight == BOSS_START_WEIGHT);

    Game tree_lane = lane;
    tree_lane.obstacles[2] = (Obstacle){.radius = .71f, .tree = true};
    tree_lane.boss_pending = 8;
    Game tree = terrain_bait(tree_lane, center, east, BOSS_AIM_LOCK);
    CHECK(tree.hits == 0 && tree.boss.impact.kind == IMPACT_COUNTER && tree.boss.impact.tree);
    CHECK(tree.boss.impact.weight_loss > 18 && tree.boss_pending == 0);

    Game floor = lane;
    floor.boss_weight = BOSS_MIN_WEIGHT + 5;
    floor.boss.pos = (Vec2){-1.0f, 0};
    floor.boss.face = (Vec2){1, 0};
    floor.boss.drive = (Vec2){9, 0};
    floor.boss.dash = .3f;
    floor.boss_mode = BOSS_DASH;
    floor.boss_timer = .3f;
    floor.player.pos = (Vec2){-4, 3};
    game_step(&floor, (GameInput){0});
    CHECK(floor.boss.impact.kind == IMPACT_COUNTER &&
        fabsf(floor.boss.impact.weight_loss - 5) < .01f);
    CHECK(floor.boss_weight == BOSS_MIN_WEIGHT);

    success.obstacles[2].pos = (Vec2){0, 16};
    Game normal = success;
    normal.boss.counter_window = 0;
    Game boosted = charge_pair(success, 8, 0);
    normal = charge_pair(normal, 8, 0);
    CHECK(boosted.boss.impact.energy_loss > normal.boss.impact.energy_loss);
    CHECK(fabsf(boosted.boss.shove.x - normal.boss.shove.x * TERRAIN_COUNTER_BOOST) < .001f);
    run(&boosted, TERRAIN_OPENING_TIME + .05f, (GameInput){0});
    CHECK(boosted.boss.counter_window == 0);
    game_reset(&boosted, 2);
    CHECK(boosted.boss.counter_window == 0 && boosted.boss.impact.kind == IMPACT_NONE);
}

static void aim_at_terrain(Game *g, bool player, int slot, float speed)
{
    Pig *pig = player ? &g->player : &g->boss;
    Obstacle o = g->obstacles[slot];
    float radius = player ? game_player_radius(g) : game_boss_radius(g);
    pig->pos = (Vec2){o.pos.x - o.radius - radius - .02f, o.pos.y};
    pig->face = (Vec2){1, 0};
    pig->drive = (Vec2){speed, 0};
    pig->shove = (Vec2){0};
    pig->dash = .3f;
    if (!player) {
        g->boss_mode = BOSS_DASH;
        g->boss_timer = pig->dash;
    }
}

static void test_terrain_hits_both(void)
{
    Game before = setup();
    before.obstacles[0] = (Obstacle){.pos = {0, -2}, .radius = .60f, .tree = true};
    before.obstacles[2] = (Obstacle){.pos = {0, 2}, .radius = .60f};
    before.pending = before.boss_pending = 6;
    Game light = before, heavy = before, slow = before;
    heavy.weight = 190;
    aim_at_terrain(&light, true, 0, 9);
    aim_at_terrain(&heavy, true, 0, 9);
    aim_at_terrain(&heavy, false, 2, 9);
    slow.weight = slow.boss_weight;
    slow.boss.energy = slow.player.energy;
    aim_at_terrain(&slow, true, 0, 5);
    aim_at_terrain(&slow, false, 2, 5);
    game_step(&light, (GameInput){0});
    game_step(&heavy, (GameInput){0});
    game_step(&slow, (GameInput){0});
    CHECK(light.player.impact.kind == IMPACT_COUNTER && light.player.impact.tree);
    CHECK(heavy.player.impact.kind == IMPACT_COUNTER && heavy.player.impact.tree);
    CHECK(heavy.boss.impact.kind == IMPACT_COUNTER && !heavy.boss.impact.tree);
    CHECK(heavy.player.impact.weight_loss > heavy.boss.impact.weight_loss);
    CHECK(heavy.player.impact.weight_loss > light.player.impact.weight_loss && heavy.player.stun > light.player.stun);
    CHECK(heavy.player.impact.weight_loss > 190 * .12f && heavy.player.impact.weight_loss < 190 * .16f);
    CHECK(heavy.player.stun > heavy.boss.stun && heavy.pending == 0 && heavy.boss_pending == 0);
    CHECK(heavy.player.counter_window == TERRAIN_OPENING_TIME && heavy.boss.counter_window == TERRAIN_OPENING_TIME);
    CHECK(!heavy.obstacles[0].broken && !heavy.obstacles[2].broken && heavy.player.energy == FULL_ENERGY);
    CHECK(slow.player.impact.kind == IMPACT_WALL && slow.player.impact.weight_loss == 0 && slow.player.counter_window == 0);
    CHECK(slow.boss.impact.kind == IMPACT_WALL && slow.boss.impact.weight_loss == 0 && slow.boss.counter_window == 0);
    CHECK(slow.player.dash == 0 && slow.boss.dash == 0);
    CHECK(slow.player.stun == slow.boss.stun && slow.player.stun > 0 && slow.boss_timer == slow.boss.stun);
    CHECK(slow.player.energy == slow.boss.energy && slow.pending == slow.boss_pending);

    game_step(&heavy, (GameInput){.dash = true});
    CHECK(heavy.player.dash == 0 && heavy.player.stun > 0);
    run(&heavy, 1, (GameInput){0});
    CHECK(heavy.player.stun == 0 && heavy.boss.stun == 0);
    CHECK(heavy.player.counter_window > 0 && heavy.boss.counter_window > 0);
    float player_weight = heavy.weight, boss_weight = heavy.boss_weight;
    aim_at_terrain(&heavy, true, 2, 9);
    aim_at_terrain(&heavy, false, 0, 9);
    game_step(&heavy, (GameInput){0});
    CHECK(heavy.player.impact.kind == IMPACT_COUNTER && !heavy.player.impact.tree && heavy.weight < player_weight);
    CHECK(heavy.boss.impact.kind == IMPACT_COUNTER && heavy.boss.impact.tree && heavy.boss_weight < boss_weight);
    CHECK(heavy.player.counter_window == TERRAIN_OPENING_TIME && heavy.boss.counter_window == TERRAIN_OPENING_TIME);

    Game open = setup();
    open.weight = 120;
    Game covered = charge_pair(open, 0, 8);
    open.player.counter_window = TERRAIN_OPENING_TIME;
    open = charge_pair(open, 0, 8);
    CHECK(open.player.impact.kind == IMPACT_HIT && open.player.impact.energy_loss > covered.player.impact.energy_loss);
    CHECK(fabsf(open.player.shove.x - covered.player.shove.x * TERRAIN_COUNTER_BOOST) < .001f);
}

static void test_king_victory(void)
{
    Game g = setup();
    g.weight = 190;
    g.boss_weight = BOSS_MAX_WEIGHT;
    g.boss.energy = MIN_ACTIVE_ENERGY;
    Game early = charge_pair(g, 8, 0);
    CHECK(!early.ascended && early.boss.energy == 0 && early.phase == GAME_WON && early.end == END_RIVAL_EXHAUSTED);

    g.weight = GOAL_WEIGHT - .01f;
    g.pending = GOAL_WEIGHT - g.weight;
    g.player.energy = MIN_ACTIVE_ENERGY;
    g.boss.recovery_delay = 60;
    Game below = g;
    below.weight -= .1f;
    below.pending = GOAL_WEIGHT - below.weight;
    below = charge_pair(below, 0, 8);
    CHECK(!below.ascended && below.phase == GAME_LOST && below.end == END_EXHAUSTED);
    g = charge_pair(g, 0, 8);
    CHECK(g.ascended && g.weight == GOAL_WEIGHT && g.pending == 0 && g.phase == GAME_RUNNING);
    CHECK(g.hits == 0 && g.player.energy == FULL_ENERGY && g.player.stun == 0 && g.player.shove.x == 0);
    CHECK(g.player.pos.x == 0 && g.boss.energy == MIN_ACTIVE_ENERGY && !game_charge_lethal(&g));

    g.player.pos = (Vec2){-ARENA_RADIUS - .02f, 0};
    g.boss.pos = (Vec2){ARENA_RADIUS + .02f, 0};
    g.boss.energy = FULL_ENERGY;
    g.boss.stun = 60;
    run(&g, 12, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && g.end == END_NONE && g.ascended && g.weight == GOAL_WEIGHT);
    CHECK(hypotf(g.player.pos.x, g.player.pos.y) < ARENA_RADIUS && hypotf(g.boss.pos.x, g.boss.pos.y) < ARENA_RADIUS);

    g.boss.energy = FULL_ENERGY;
    g = charge_pair(g, 14, 0);
    float energy = g.boss.energy;
    CHECK(g.phase == GAME_RUNNING && energy < 60 && energy > 0 && g.boss.impact.kind == IMPACT_DIVINE);
    CHECK(g.player.dash > 0 && g.player.drive.x > 14 && g.player.energy == FULL_ENERGY);
    g = charge_pair(g, 14, 0);
    CHECK(g.boss.energy == energy);
    for (int i = 0; i < 3 && g.phase == GAME_RUNNING; ++i) {
        g.player.pos = (Vec2){-3, 0};
        g.boss.pos = (Vec2){2, 0};
        game_step(&g, (GameInput){0});
        g = charge_pair(g, 14, 0);
    }
    CHECK(g.phase == GAME_WON && g.end == END_RIVAL_EXHAUSTED && g.boss.energy == 0);
    float time = g.time;
    run(&g, 2, (GameInput){.dash = true, .follow_up = true});
    CHECK(g.time == time && g.boss.energy == 0 && g.weight == GOAL_WEIGHT);
    game_reset(&g, 1);
    CHECK(!g.ascended && g.weight == START_WEIGHT && g.end == END_NONE && g.phase == GAME_READY);
}

static void test_king_breaks_terrain(void)
{
    Game g = setup();
    g.obstacles[0] = (Obstacle){.pos = {-1.2f, 0}, .radius = .60f, .tree = true};
    g.obstacles[2] = (Obstacle){.pos = {1, 0}, .radius = .55f};
    g.player.pos = (Vec2){-3, 0};
    g.player.energy = 12;
    g.boss.pos = (Vec2){3, 3};
    g.boss.stun = 60;
    g.weight = GOAL_WEIGHT;
    const GameInput right = {.move = {1, 0}}, charge = {.move = {1, 0}, .dash = true};
    Game walking = g;
    run(&walking, .38f, right);
    CHECK(walking.ascended && !walking.obstacles[0].broken && walking.player.pos.x < -2.4f);
    game_step(&g, charge);
    run(&g, .32f, right);
    CHECK(g.ascended && g.obstacles[0].broken && g.obstacles[2].broken);
    CHECK(g.player.pos.x > .9f && g.player.drive.x > 16 && g.player.dash > 0);
    CHECK(g.player.impact.kind == IMPACT_BREAK && !g.player.impact.tree && g.player.impact.weight_loss == 0);
    CHECK(g.player.stun == 0 && g.player.energy == FULL_ENERGY && g.weight == GOAL_WEIGHT);
    game_step(&g, (GameInput){.move = {0, -1}});
    CHECK(g.player.face.y == -1 && g.player.drive.y < 0 && g.player.dash > 0);

    g.player.pos = (Vec2){-.9f, 0};
    g.boss.pos = (Vec2){2.15f, 0};
    g.player.drive = g.boss.drive = (Vec2){0};
    g.player.dash = g.boss.stun = g.boss_cooldown = 0;
    g.boss_mode = BOSS_PRESS;
    Game intact = g;
    intact.obstacles[2].broken = false;
    game_step(&g, (GameInput){0});
    game_step(&intact, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && intact.boss_mode != BOSS_AIM);
    game_reset(&g, 2);
    for (int i = 0; i < OBSTACLE_COUNT; ++i) CHECK(!g.obstacles[i].broken);
}

static void test_combo_taps(void)
{
    Game g = setup();
    g.player.pos = (Vec2){0, 0};
    g.boss.pos = (Vec2){game_player_radius(&g) + game_boss_radius(&g) + .38f, 0};
    g.boss.stun = 60;
    g.boss.energy = FULL_ENERGY;
    const GameInput tap = {.follow_up = true};
    Game closed = g;
    closed.player.counter_window = TERRAIN_OPENING_TIME;
    closed.player.energy = 70;
    closed.food[0] = (Food){.pos = closed.player.pos, .kind = BERRY, .ripe = true};
    closed.eat_slot = 0;
    closed.eat_progress = .25f;
    game_step(&closed, tap);
    CHECK(closed.boss.energy == FULL_ENERGY && closed.boss.impact.kind == IMPACT_NONE && closed.combo_count == 0);
    CHECK(closed.eat_slot == 0 && closed.eat_progress > .25f && closed.player.energy > 70);

    g.boss.counter_window = TERRAIN_OPENING_TIME;
    Game distant = g, blocked = g, exhausted = g;
    distant.boss.pos.x = 3.5f;
    blocked.obstacles[0] = (Obstacle){.pos = {.65f, 0}, .radius = .20f};
    exhausted.boss.energy = MIN_ACTIVE_ENERGY;
    game_step(&distant, tap);
    game_step(&blocked, tap);
    game_step(&exhausted, tap);
    CHECK(distant.combo_count == 0 && blocked.combo_count == 0);
    CHECK(exhausted.boss.energy == 0 && exhausted.phase == GAME_WON && exhausted.end == END_RIVAL_EXHAUSTED);

    game_step(&g, tap);
    CHECK(g.combo_count == 1 && g.boss.impact.kind == IMPACT_COMBO && g.boss.impact.combo == 1);
    float first = g.boss.impact.energy_loss;
    CHECK(first >= 11 && g.boss.energy == FULL_ENERGY - first);
    run(&g, .06f, (GameInput){0});
    CHECK(g.combo_count == 1 && g.boss.energy == FULL_ENERGY - first);
    game_step(&g, tap);
    CHECK(g.combo_count == 2 && g.boss.impact.combo == 2 && g.boss.impact.energy_loss > first);

    Game expiring = g;
    expiring.boss.counter_window = GAME_STEP;
    game_step(&expiring, tap);
    CHECK(expiring.boss.counter_window == 0 && expiring.combo_window == 0 && expiring.combo_count == 2);
    CHECK(expiring.boss.energy == g.boss.energy && expiring.boss.impact.time < g.boss.impact.time);
    run(&g, COMBO_TAP_WINDOW + .02f, (GameInput){0});
    CHECK(g.boss.counter_window > 0 && g.combo_window == 0);
    game_step(&g, tap);
    CHECK(g.combo_count == 1 && g.boss.impact.combo == 1 && g.boss.impact.energy_loss >= 11);

    expiring.weight = GOAL_WEIGHT;
    expiring.boss.energy = MIN_ACTIVE_ENERGY;
    game_step(&expiring, tap);
    CHECK(expiring.ascended && expiring.combo_count == 1 && expiring.boss.impact.kind == IMPACT_DIVINE);
    CHECK(expiring.phase == GAME_WON && expiring.end == END_RIVAL_EXHAUSTED && expiring.boss.energy == 0);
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
    g.weight = GOAL_WEIGHT - 1;
    run(&g, 1, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && !g.ascended);
    CHECK(fabsf(g.weight - (GOAL_WEIGHT - 6)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 5)) < .01f);
    CHECK(g.player.energy == FULL_ENERGY && g.boss.energy == 82);

    g.pending = g.boss_pending = 5;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.weight - (GOAL_WEIGHT - 9)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 8)) < .01f);
    CHECK(fabsf(g.pending - 3) < .01f && fabsf(g.boss_pending - 3) < .01f);
    CHECK(g.player.energy == FULL_ENERGY && g.boss.energy == 82);

    g.pending = g.boss_pending = 0;
    g.weight = PLAYER_MIN_WEIGHT + .1f;
    g.boss_weight = BOSS_MIN_WEIGHT + .1f;
    run(&g, 1, (GameInput){0});
    CHECK(g.weight == PLAYER_MIN_WEIGHT && g.boss_weight == BOSS_MIN_WEIGHT);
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
    Game previous;
    game_reset(&previous, 0);
    for (uint32_t seed = 1; seed <= 512; ++seed) {
        Game g, repeat;
        game_reset(&g, seed);
        game_reset(&repeat, seed);
        int moved = 0, trees = 0;
        for (int i = 0; i < FOOD_COUNT; ++i)
            CHECK(hypotf(g.food[i].pos.x, g.food[i].pos.y) < ARENA_RADIUS - .5f);
        for (int i = 0; i < OBSTACLE_COUNT; ++i) {
            Obstacle o = g.obstacles[i];
            CHECK(distance_between(o.pos, repeat.obstacles[i].pos) == 0);
            if (distance_between(o.pos, previous.obstacles[i].pos) > .05f) ++moved;
            if (o.tree) ++trees;
            CHECK(hypotf(o.pos.x, o.pos.y) + o.radius + .30f < INNER_RADIUS);
            CHECK(distance_between(o.pos, g.player.pos) >= o.radius + .85f);
            CHECK(distance_between(o.pos, g.boss.pos) >= o.radius + .85f);
            for (int j = 0; j < FOOD_COUNT; ++j)
                CHECK(distance_between(o.pos, g.food[j].pos) >= o.radius + .85f);
            for (int j = 0; j < i; ++j)
                CHECK(distance_between(o.pos, g.obstacles[j].pos) >= o.radius + g.obstacles[j].radius + 1.7f);
        }
        CHECK(moved >= 2 && trees == 2);
        previous = g;
    }
}

static void test_terrain_cover(void)
{
    int tested = 0;
    for (uint32_t seed = 1; seed <= 24; ++seed) {
        Game layout;
        game_reset(&layout, seed);
        game_begin(&layout);
        for (int obstacle = 0; obstacle < OBSTACLE_COUNT; ++obstacle) {
            Obstacle o = layout.obstacles[obstacle];
            bool can_bait = false;
            for (int side = 0; side < 8; ++side) {
                Game g = layout;
                float angle = side * .78539816f;
                Vec2 dir = {cosf(angle), sinf(angle)};
                if (!can_bait) {
                    Game bait = terrain_bait(layout, o.pos, dir, BOSS_AIM_LOCK);
                    can_bait = bait.hits == 0 && bait.boss.impact.kind == IMPACT_COUNTER && bait.boss.impact.tree == o.tree;
                }
                float touch = o.radius + game_player_radius(&g) + .03f;
                g.player.pos = (Vec2){o.pos.x + dir.x * touch, o.pos.y + dir.y * touch};
                g.boss.pos = (Vec2){o.pos.x - dir.x * 2.4f, o.pos.y - dir.y * 2.4f};
                if (hypotf(g.boss.pos.x, g.boss.pos.y) > ARENA_RADIUS - .4f) continue;
                bool clear_spawn = true;
                for (int i = 0; i < OBSTACLE_COUNT; ++i) {
                    Obstacle other = layout.obstacles[i];
                    if (distance_between(g.boss.pos, other.pos) < other.radius + game_boss_radius(&g)) clear_spawn = false;
                }
                if (!clear_spawn) continue;
                ++tested;
                g.boss_cooldown = 0;
                game_step(&g, (GameInput){0});
                CHECK(g.boss_mode != BOSS_AIM && g.boss_mode != BOSS_DASH);
                for (int frame = 1; frame < 1800 && g.hits == 0; ++frame) game_step(&g, (GameInput){0});
                if (g.hits == 0) fprintf(stderr, "Cover seed=%u obstacle=%d side=%d boss=(%.2f,%.2f) player=(%.2f,%.2f) mode=%d\n",
                    (unsigned)seed, obstacle, side, g.boss.pos.x, g.boss.pos.y, g.player.pos.x, g.player.pos.y, g.boss_mode);
                CHECK(g.hits > 0);
            }
            if (!can_bait) fprintf(stderr, "No counter approach for seed=%u obstacle=%d\n", (unsigned)seed, obstacle);
            CHECK(can_bait);
        }
    }
    CHECK(tested > 400);
}

int main(void)
{
    test_food_and_growth();
    test_growth_to_king();
    test_hit_and_loss();
    test_charge_and_ring_out();
    test_comeback_clash();
    test_paid_clash();
    test_stronger_charge_priority();
    test_weighted_movement();
    test_charge_acceleration();
    test_boss_pace_and_dodge();
    test_late_counter();
    test_boss_forages();
    test_ram_return_and_free_combo();
    test_symmetric_rules();
    test_weighted_damage();
    test_boss_growth_cap();
    test_recovery_cost();
    test_weighted_eating();
    test_glancing_charge();
    test_paid_graze();
    test_active_floor();
    test_charge_danger();
    test_terrain_counter();
    test_terrain_hits_both();
    test_king_victory();
    test_king_breaks_terrain();
    test_combo_taps();
    test_outer_ring_weight();
    test_circular_movement();
    test_random_obstacles();
    test_terrain_cover();
    puts("Gameplay tests passed.");
    return 0;
}
