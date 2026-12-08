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
    CHECK(g.phase == GAME_READY && g.weight == START_WEIGHT && g.boss_weight == BOSS_START_WEIGHT);
    CHECK(g.player.energy == game_max_energy(g.weight) && g.boss.energy == game_max_energy(g.boss_weight));
    game_step(&g, (GameInput){.dash = true});
    CHECK(g.time == 0);
    game_begin(&g);
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g.obstacles[i].pos = (Vec2){0, 12 + i * 2};
    for (int i = 0; i < BUSH_COUNT; ++i) g.bushes[i] = (Vec2){20, 12 + i * 2};
    return g;
}

/* Isolate pursuit or combat from the rival's independent food decisions. */
static void no_food(Game *g)
{
    for (int i = 0; i < FOOD_COUNT; ++i) g->food[i] = (Food){.respawn = OVERTIME_START};
}

static void test_capacity_and_food(void)
{
    CHECK(game_max_energy(55) == 100);
    CHECK(game_max_energy(150) >= 190 && game_max_energy(150) <= 195);
    const float weights[] = {MIN_WEIGHT, START_WEIGHT, BOSS_START_WEIGHT, MAX_WEIGHT};
    for (int i = 0; i < 4; ++i) {
        float expected = FULL_ENERGY + ENERGY_PER_JIN * (weights[i] - START_WEIGHT);
        CHECK(game_max_energy(weights[i]) == expected);
        if (i > 0) CHECK(game_max_energy(weights[i]) > game_max_energy(weights[i - 1]));
    }
    CHECK(game_max_energy(MIN_WEIGHT - 1) == game_max_energy(MIN_WEIGHT));
    CHECK(game_max_energy(MAX_WEIGHT + 1) == game_max_energy(MAX_WEIGHT));

    Game g = setup();
    g.weight = BOSS_START_WEIGHT;
    float cap = game_max_energy(g.weight);
    g.boss.stun = g.player.recovery_delay = 60;
    g.player.energy = g.boss.energy = cap + 10;
    game_step(&g, (GameInput){0});
    CHECK(g.player.energy == cap && g.boss.energy == cap);
    g.player.energy = cap - 1;
    g.player.pos = (Vec2){0, 0};
    g.food[0] = (Food){.pos = g.player.pos, .kind = APPLE, .ripe = true};
    run(&g, .8f, (GameInput){0});
    CHECK(g.meals == 1 && g.player.energy == cap);
    CHECK(g.weight > BOSS_START_WEIGHT && g.pending > 0 && game_max_energy(g.weight) > cap);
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
    CHECK(fabsf(g.weight - before - DIGEST_RATE) < .01f);

    g.food[1] = (Food){.pos = g.player.pos, .kind = BERRY, .ripe = true};
    before = g.weight;
    run(&g, 1, (GameInput){0});
    CHECK(g.meals == 2 && fabsf(g.weight - before - DIGEST_RATE) < .01f);
    CHECK(fabsf(g.weight + g.pending - (START_WEIGHT + 27)) < .01f);
    run(&g, g.food[0].respawn + .02f, (GameInput){0});
    CHECK(g.pending > 0 && g.weight < START_WEIGHT + 27 && g.food[0].ripe);
    g.player.recovery_delay = g.boss.stun = 27 / DIGEST_RATE + 1;
    run(&g, g.pending / DIGEST_RATE + .2f, (GameInput){0});
    CHECK(g.weight == START_WEIGHT + 27 && g.pending == 0 && g.event == EVENT_GREW);
    CHECK(game_player_radius(&g) > .37f);
}

static void test_growth_to_king(void)
{
    Game g = setup();
    g.boss.stun = g.player.recovery_delay = OVERTIME_START;
    g.player.pos = (Vec2){0, 0};
    for (int i = 0; i < 9; ++i) {
        g.food[0] = (Food){.pos = g.player.pos, .kind = ACORN, .ripe = true};
        run(&g, 4, (GameInput){0});
    }
    CHECK(g.meals == 9 && !g.ascended);
    CHECK(fabsf(g.weight + g.pending - GOAL_WEIGHT) < .01f);
    run(&g, (g.pending - 6) / DIGEST_RATE, (GameInput){0});
    CHECK(!g.ascended && fabsf(g.weight - (GOAL_WEIGHT - 6)) < .3f && g.pending > 5);
    run(&g, g.pending / DIGEST_RATE + .2f, (GameInput){0});
    CHECK(g.weight == GOAL_WEIGHT && g.pending == 0 && g.ascended && g.phase == GAME_RUNNING);
}

static void test_hit_and_loss(void)
{
    Game g = setup();
    g.weight = 83;
    g.pending = 13;
    for (int i = 0; i < OBSTACLE_COUNT; ++i) g.obstacles[i].pos = (Vec2){0, 12 + i * 2};
    g.player.pos = (Vec2){-ARENA_RADIUS + .09f, .5f};
    g.player.energy = FULL_ENERGY;
    g.player.recovery_delay = 60;
    g.boss.pos = (Vec2){-2.0f, .5f};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = .04f;
    for (int frame = 0; frame < 108 && g.hits == 0; ++frame) game_step(&g, (GameInput){0});
    CHECK(g.hits == 1 && g.event == EVENT_SPILLED && g.pending == 0);
    float after_hit = 83 + DIGEST_RATE * (g.time - GAME_STEP) - OUTER_WEIGHT_LOSS * g.time;
    CHECK(fabsf(g.weight - after_hit) < .01f && g.player.energy < FULL_ENERGY && g.player.energy > 0);
    Game inside = g;
    /* Same impulse, but enough runway to stop before the boundary. */
    inside.player.pos.x += 1.7f;
    inside.boss.pos.x += 1.7f;
    run(&inside, .9f, (GameInput){0});
    run(&g, .9f, (GameInput){0});
    CHECK(inside.phase == GAME_RUNNING && inside.player.energy > 0);
    CHECK(g.phase == GAME_LOST && g.end == END_RING_OUT && g.player.energy > 0);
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
    CHECK(g.event == EVENT_RIVAL_HIT && g.boss.impact.kind == IMPACT_HIT && g.boss.impact.energy_loss > DASH_COST);
    CHECK(g.phase == GAME_RUNNING && hypotf(g.boss.pos.x, g.boss.pos.y) < ARENA_RADIUS);
}

static void step_ring_charge(Game *g, Vec2 face)
{
    g->boss.face = face;
    g->boss.drive = (Vec2){face.x * BOSS_CHARGE_SPEED, face.y * BOSS_CHARGE_SPEED};
    g->boss_mode = BOSS_DASH;
    g->boss_timer = g->boss.dash = .3f;
    game_step(g, (GameInput){0});
}

static void test_outer_ring_hit_eligibility(void)
{
    /* The player starts inside the walking limit. Let the rival wind up and
     * accelerate naturally; neither separation nor impact alone is a loss. */
    Game g = setup();
    no_food(&g);
    g.weight = 83;
    g.player.energy = 52;
    g.player.recovery_delay = 60;
    g.player.pos = (Vec2){ARENA_RADIUS - .28f, 0};
    g.boss.pos = (Vec2){3.1f, 0};
    g.boss.face = (Vec2){1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = .04f;
    for (int i = 0; i < GAME_HZ && !g.hits; ++i) game_step(&g, (GameInput){0});
    CHECK(g.hits == 1 && g.player.impact.kind == IMPACT_HIT && g.player.shove.x > 0);
    CHECK(g.phase == GAME_RUNNING && g.player.pos.x < ARENA_RADIUS && g.player.energy > 0);
    Game now_heavier = g;
    now_heavier.weight = now_heavier.boss_weight + 10;
    run(&g, .5f, (GameInput){0});
    run(&now_heavier, .5f, (GameInput){0});
    CHECK(g.end == END_RING_OUT && g.phase == GAME_LOST && g.player.pos.x > ARENA_RADIUS);
    CHECK(now_heavier.end == END_RING_OUT && now_heavier.player.energy > 0);

    /* Identical direct hits very near the rim: equal and heavier defenders
     * still take damage and recoil, but no part of that shove can eliminate. */
    for (int i = 0; i < 2; ++i) {
        g = setup();
        no_food(&g);
        g.weight = g.boss_weight + 10 * i;
        float contact = game_player_radius(&g) + game_boss_radius(&g);
        g.player.pos = (Vec2){ARENA_RADIUS - .02f, 0};
        g.boss.pos = (Vec2){g.player.pos.x - contact - .076f, 0};
        step_ring_charge(&g, (Vec2){1, 0});
        CHECK(g.phase == GAME_RUNNING && g.hits == 1 && g.player.impact.kind == IMPACT_HIT);
        CHECK(g.player.impact.energy_loss > 0 && g.player.shove.x > 0);
        /* Crossing-frame weight must not retroactively authorize the hit. */
        if (i == 0) g.weight = g.boss_weight - 10;
        run(&g, .45f, (GameInput){0});
        CHECK(g.phase == GAME_RUNNING && g.end == END_NONE && g.player.pos.x <= ARENA_RADIUS);
    }

    g = setup();
    no_food(&g);
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    g.player.pos = (Vec2){ARENA_RADIUS - .0003f, 0};
    g.boss.pos = (Vec2){g.player.pos.x - contact - CHARGE_GRAZE * .5f, -.26f};
    step_ring_charge(&g, (Vec2){0, 1});
    CHECK(g.hits == 1 && g.player.impact.kind == IMPACT_GRAZE);
    CHECK(g.player.pos.x + GAME_STEP * g.player.shove.x > ARENA_RADIUS);
    run(&g, .4f, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && g.end == END_NONE && g.player.pos.x <= ARENA_RADIUS);

    /* Body separation moves this player from the inner ring to the outer one
     * on the hit frame: the original contact position controls eligibility. */
    g = setup();
    g.player.pos = (Vec2){INNER_RADIUS - .01f, 0};
    g.boss.pos = (Vec2){g.player.pos.x - contact, 0};
    step_ring_charge(&g, (Vec2){1, 0});
    CHECK(g.hits == 1 && g.player.impact.kind == IMPACT_HIT && game_in_outer_ring(g.player.pos));
    CHECK(g.player.shove.x > 0 && !g.ring_out_shove && g.phase == GAME_RUNNING);

    g = setup();
    g.player.pos = (Vec2){INNER_RADIUS + .4f, 0};
    g.boss.pos = (Vec2){g.player.pos.x + contact, 0};
    step_ring_charge(&g, (Vec2){-1, 0});
    CHECK(g.hits == 1 && g.player.impact.kind == IMPACT_HIT && game_in_outer_ring(g.player.pos));
    CHECK(g.player.shove.x < 0 && !g.ring_out_shove && g.phase == GAME_RUNNING);

    g = setup();
    g.player.stun = g.boss.stun = 60;
    g.player.pos = (Vec2){ARENA_RADIUS - .02f, 0};
    g.boss.pos = (Vec2){g.player.pos.x - .35f, 0};
    game_step(&g, (GameInput){0});
    CHECK(g.hits == 0 && g.player.impact.kind == IMPACT_NONE);
    CHECK(g.phase == GAME_RUNNING && g.end == END_NONE && g.player.pos.x <= ARENA_RADIUS);
}

static void test_comeback_clash(void)
{
    const float weights[] = {55, 145, GOAL_WEIGHT - 1};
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
        CHECK(g.event == EVENT_CLASH && g.hits == 0);
        CHECK(g.player.impact.kind == IMPACT_HIT && g.boss.impact.kind == IMPACT_HIT);
        if (i == 0) CHECK(g.player.impact.energy_loss > 3 * g.boss.impact.energy_loss);
        if (i == 2) CHECK(g.player.impact.energy_loss < g.boss.impact.energy_loss);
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
        float loss = g.player.impact.energy_loss;
        CHECK(loss > 0 && loss < DASH_COST && fabsf(g.boss.impact.energy_loss - loss) < .001f);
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
        CHECK(weaker->impact.kind == IMPACT_HIT && weaker->impact.energy_loss > DASH_COST);
        CHECK(fabsf(weaker->energy + weaker->impact.energy_loss - FULL_ENERGY) < .001f);
        CHECK(weaker->stun > 0 && stronger->dash == 0);
        float winner = (stronger->drive.x + stronger->shove.x) * stronger->face.x;
        float loser = (weaker->drive.x + weaker->shove.x) * stronger->face.x;
        CHECK(winner > 0 && winner < 9 && loser > winner);
    }
}

static Vec2 velocity(Pig pig)
{
    return (Vec2){pig.drive.x + pig.shove.x, pig.drive.y + pig.shove.y};
}

static float twice_kinetic(Vec2 v, float mass) { return mass * (v.x * v.x + v.y * v.y); }

static Game checked_body_contact(Game g, bool closing)
{
    /* Same steering, dash acceleration and ground drag, but no contact. This
     * isolates the collision from the external forces applied earlier in the tick. */
    Game free = g;
    free.boss.pos.y += 2.5f;
    game_step(&free, (GameInput){0});
    game_step(&g, (GameInput){0});
    Vec2 a = velocity(free.player), b = velocity(free.boss), p = velocity(g.player), q = velocity(g.boss);
    float dx = g.boss.pos.x - g.player.pos.x, dy = g.boss.pos.y - g.player.pos.y;
    float length = hypotf(dx, dy), nx = dx / length, ny = dy / length;
    CHECK(fabsf(length - game_player_radius(&g) - game_boss_radius(&g)) < .001f);
    CHECK(fabsf((p.x - a.x) * g.weight + (q.x - b.x) * g.boss_weight) < .002f);
    CHECK(fabsf((p.y - a.y) * g.weight + (q.y - b.y) * g.boss_weight) < .002f);
    CHECK(fabsf((p.x - a.x) * ny - (p.y - a.y) * nx) < .0001f);
    CHECK(fabsf((q.x - b.x) * ny - (q.y - b.y) * nx) < .0001f);
    float before = (a.x - b.x) * nx + (a.y - b.y) * ny;
    float after = (p.x - q.x) * nx + (p.y - q.y) * ny;
    if (closing) {
        CHECK(before > 0 && after <= 0 && -after < before);
        CHECK(twice_kinetic(p, g.weight) + twice_kinetic(q, g.boss_weight) <
            twice_kinetic(a, g.weight) + twice_kinetic(b, g.boss_weight));
    } else {
        CHECK(before < 0 && fabsf(before - after) < .0001f);
        CHECK(hypotf(p.x - a.x, p.y - a.y) < .0001f && hypotf(q.x - b.x, q.y - b.y) < .0001f);
    }
    return g;
}

static void test_relative_contact(void)
{
    Game g = setup();
    no_food(&g);
    g.weight = 83;
    g.player.pos = (Vec2){0, 0};
    g.boss.pos = (Vec2){.7f, .22f};
    g.player.face = (Vec2){1, 0};
    g.player.drive = (Vec2){8, 1.7f};
    g.player.shove = (Vec2){.3f, 1};
    g.boss.drive = (Vec2){-1, .4f};
    g.boss.shove = (Vec2){-.5f, 1.6f};
    g.boss_mode = BOSS_RECOVER;
    g.boss_timer = 2;
    Game walk = checked_body_contact(g, true);
    CHECK(walk.boss.impact.kind == IMPACT_NONE && walk.player.impact.kind == IMPACT_NONE);
    g.player.dash = .3f;
    CHECK(checked_body_contact(g, true).boss.impact.kind == IMPACT_HIT);
    g.boss_mode = BOSS_DASH;
    g.boss_timer = g.boss.dash = .3f;
    g.boss.face = (Vec2){-1, 0};
    g.boss.drive = (Vec2){-7.5f, 1};
    CHECK(checked_body_contact(g, true).event == EVENT_CLASH);
    g.player.dash = g.boss.dash = 0;
    g.boss_mode = BOSS_RECOVER;
    g.player.drive.x = -8;
    g.boss.drive.x = 4;
    checked_body_contact(g, false);

    /* Same speeding rival, smaller player at the outer edge. Existing shove
     * alone can turn a direct ram into a harmless near-equal-speed contact. */
    g.player.pos = (Vec2){5.4f, 0};
    g.boss.pos = (Vec2){g.player.pos.x - game_player_radius(&g) - game_boss_radius(&g) + .04f, 0};
    g.boss.face = (Vec2){1, 0};
    g.boss.drive = (Vec2){9.4f, 0};
    g.player.drive = g.boss.shove = (Vec2){0};
    g.boss_mode = BOSS_DASH;
    g.boss.dash = g.boss_timer = .3f;
    g.player.shove = (Vec2){9.4f, 0};
    Game tail = g;
    game_step(&tail, (GameInput){0});
    CHECK(tail.player.impact.kind == IMPACT_NONE && tail.hits == 0 && !tail.ring_out_shove);
    run(&tail, .6f, (GameInput){0});
    CHECK(tail.phase == GAME_RUNNING && tail.player.pos.x <= ARENA_RADIUS);
    const float targets[] = {5, 0, -5};
    float damage = 0, stun = 0;
    for (int i = 0; i < 3; ++i) {
        Game hit = g;
        hit.player.shove = (Vec2){targets[i], 0};
        game_step(&hit, (GameInput){0});
        CHECK(hit.player.impact.kind == IMPACT_HIT && hit.hits == 1 && hit.ring_out_shove);
        CHECK(hit.player.impact.energy_loss > damage && hit.player.stun > stun);
        damage = hit.player.impact.energy_loss;
        stun = hit.player.stun;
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
    no_food(&g);
    g.player.pos = (Vec2){-3, 0};
    g.boss.pos = (Vec2){4, 0};
    g.boss_cooldown = 2;
    run(&g, .2f, (GameInput){0});
    CHECK(g.boss.drive.x < -4.6f);

    g = setup();
    no_food(&g);
    g.player.pos = (Vec2){-1.8f, .55f};
    g.boss.pos = (Vec2){1.6f, .55f};
    g.boss_cooldown = 0;
    float starting_energy = g.boss.energy;
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && g.boss_timer == AIM_TIME);
    run(&g, AIM_TIME - BOSS_AIM_LOCK + .01f, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && g.boss.dash == 0);
    GameInput dodge = {.move = {0, 1}};
    Game early_dodge = g;
    /* Once the normal charge locks, a sidestep can dodge it but cannot cancel it. */
    early_dodge.player.drive = (Vec2){0, 5};
    run(&early_dodge, BOSS_AIM_LOCK, dodge);
    CHECK(early_dodge.boss_mode == BOSS_DASH && early_dodge.boss.energy == starting_energy - DASH_COST);
    CHECK(early_dodge.boss.face.y == 0 && early_dodge.hits == 0);
    run(&g, BOSS_AIM_LOCK, (GameInput){0});
    CHECK(g.boss_mode == BOSS_DASH && g.boss.face.y == 0);
    CHECK(g.boss.energy == starting_energy - DASH_COST);
    run(&g, .25f, dodge);
    CHECK(g.boss.drive.x < -10.5f && g.hits == 0);
    run(&g, .30f, (GameInput){0});
    CHECK(g.boss_mode == BOSS_RECOVER && g.boss_timer < .70f);
    CHECK(g.hits == 0 && g.player.energy == FULL_ENERGY && g.phase == GAME_RUNNING);
}

static void test_fed_rival_keeps_pressure(void)
{
    Game g = setup();
    g.player.pos = (Vec2){-1.6f, 0};
    g.boss.pos = (Vec2){1.6f, 0};
    g.food[0] = (Food){.pos = g.boss.pos, .kind = APPLE, .ripe = true};
    g.boss.energy = .90f * game_max_energy(g.boss_weight);
    g.boss_cooldown = 0;
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_AIM && g.food[0].ripe);
    run(&g, AIM_TIME + .5f, (GameInput){0});
    CHECK(g.hits > 0 && g.boss_pending == 0 && g.food[0].ripe);

    /* With neither attack available, reposition within a short lane rather than stand still. */
    g = setup();
    g.player.pos = (Vec2){-1.2f, 0};
    g.boss.pos = (Vec2){1.2f, 0};
    g.boss.dash_cooldown = DASH_COOLDOWN;
    g.boss_melee_cooldown = DASH_COOLDOWN;
    g.food[0] = (Food){.pos = g.boss.pos, .kind = APPLE, .ripe = true};
    float travelled = 0;
    for (int frame = 0; frame < GAME_HZ; ++frame) {
        Vec2 before = g.boss.pos;
        game_step(&g, (GameInput){0});
        CHECK(g.boss_mode == BOSS_PRESS && g.food[0].ripe);
        travelled += hypotf(g.boss.pos.x - before.x, g.boss.pos.y - before.y);
    }
    CHECK(travelled > .55f && g.boss.pos.x < 1 && g.boss.dash_cooldown > 0);
    for (int frame = 0; frame < (DASH_COOLDOWN + 1) * GAME_HZ && g.boss_mode != BOSS_AIM; ++frame) {
        game_step(&g, (GameInput){0});
        CHECK(fabsf(g.boss.pos.y) < .05f && g.boss.face.x < -.95f);
    }
    CHECK(g.boss_mode == BOSS_AIM);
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
    g.boss.energy = LOW_ENERGY;
    g.boss.recovery_delay = 60;
    g.food[1].kind = APPLE;
    g.boss.pos = g.food[1].pos;
    g.player.pos = (Vec2){4, 1};
    run(&g, .9f, (GameInput){0});
    CHECK(!g.food[1].ripe && g.boss.energy == LOW_ENERGY + 13 && g.meals == 0);
}

static void test_boss_snack_choices(void)
{
    Game g = setup();
    no_food(&g);
    g.boss.pos = (Vec2){0, 0};
    g.player.pos = (Vec2){-3.2f, 0};
    g.boss.dash_cooldown = DASH_COOLDOWN;
    g.boss.recovery_delay = 60;
    g.food[0] = (Food){.pos = {1.5f, 0}, .kind = APPLE, .ripe = true};
    Game full = g;
    game_step(&full, (GameInput){0});
    CHECK(full.boss_mode == BOSS_PRESS && full.food[0].ripe);
    g.boss.energy -= 6;
    Game far = g, ready = g, late = g;
    far.food[0].pos.x = 3.1f;
    ready.boss_cooldown = ready.boss.dash_cooldown = 0;
    late.time = OVERTIME_START;
    game_step(&far, (GameInput){0});
    game_step(&ready, (GameInput){0});
    game_step(&late, (GameInput){0});
    CHECK(far.boss_mode == BOSS_PRESS && late.boss_mode == BOSS_PRESS && ready.boss_mode == BOSS_AIM);
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_FORAGE && g.boss_slot == 0 && g.boss.face.x > .99f);
    Game timed_out = g;
    timed_out.boss_timer = GAME_STEP;
    game_step(&timed_out, (GameInput){0});
    CHECK(timed_out.boss_mode == BOSS_PRESS && timed_out.boss_meal_cooldown > 2 && timed_out.food[0].ripe);
    for (int i = 0; g.boss_mode == BOSS_FORAGE && i < GAME_HZ; ++i) game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_EAT);
    Game stolen = g;
    stolen.food[0].ripe = false;
    stolen.food[0].respawn = 5;
    game_step(&stolen, (GameInput){0});
    CHECK(stolen.boss_mode == BOSS_PRESS && stolen.boss_pending == 0);
    run(&g, .8f, (GameInput){0});
    CHECK(!g.food[0].ripe && g.boss_pending > 0 && g.boss.energy >= full.boss.energy && g.meals == 0);
    g.boss.energy -= 20;
    g.food[1] = (Food){.pos = g.boss.pos, .kind = APPLE, .ripe = true};
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_PRESS && g.boss_meal_cooldown > 0);
}

static void test_close_pressure(void)
{
    Game g = setup();
    no_food(&g);
    g.boss.pos = (Vec2){0, 0};
    g.player.pos = (Vec2){2.4f, 0};
    g.boss.dash_cooldown = DASH_COOLDOWN;
    int frames = 0;
    while (g.boss_mode == BOSS_PRESS && frames++ < GAME_HZ) game_step(&g, (GameInput){0});
    CHECK(g.boss_mode == BOSS_MELEE_WINDUP && g.boss.pos.x > .5f && g.boss_melee_swing == 1);
    CHECK(g.boss_timer == BOSS_MELEE_WINDUP_TIME && g.hits == 0 && g.boss.face.x > .999f);
    CHECK(!game_charge_lethal(&g) && game_charge_reach(&g) == 0);
    Game dodge = g, covered = g, protected = g;
    run(&dodge, BOSS_MELEE_WINDUP_TIME + .08f, (GameInput){.move = {0, 1}});
    CHECK(dodge.boss_mode == BOSS_RECOVER && dodge.hits == 0 && dodge.boss.face.y == 0);
    covered.obstacles[0] = (Obstacle){.pos = {(g.player.pos.x + g.boss.pos.x) * .5f, 0}, .radius = .25f};
    run(&covered, BOSS_MELEE_WINDUP_TIME + .04f, (GameInput){0});
    CHECK(covered.hits == 0 && covered.boss_mode == BOSS_RECOVER);
    protected.boss_mode = BOSS_PRESS;
    protected.boss_melee_cooldown = 0;
    protected.boss.counter_window = 1.5f;
    protected.boss.pos = (Vec2){1.3f, 0};
    run(&protected, 1, (GameInput){0});
    CHECK(protected.hits == 0 && protected.boss_mode == BOSS_PRESS && game_follow_up_unlocked(&protected));
    g.pending = 8;
    g.player.recovery_delay = 60;
    while (g.boss_mode == BOSS_MELEE_WINDUP && g.boss_melee_swing == 1 && frames++ < 2 * GAME_HZ)
        game_step(&g, (GameInput){0});
    CHECK(g.boss_melee_swing == 2 && g.hits == 1 && g.player.impact.kind == IMPACT_MELEE);
    CHECK(g.player.energy == FULL_ENERGY - 4 && g.pending > 0 && g.player.stun == 0);
    CHECK(g.player.shove.x == 0 && g.boss.dash == 0 && !g.ring_out_shove);
    Game second_dodge = g, edge = g, interrupted = g;
    run(&second_dodge, BOSS_MELEE_REPEAT_TIME + .03f, (GameInput){.move = {0, 1}});
    CHECK(second_dodge.hits == 1 && second_dodge.boss_mode == BOSS_RECOVER && second_dodge.boss.face.y == 0);
    edge.player.pos = (Vec2){ARENA_RADIUS - .10f, 0};
    edge.boss.pos = (Vec2){edge.player.pos.x - 1.25f, 0};
    run(&edge, BOSS_MELEE_REPEAT_TIME + .03f, (GameInput){0});
    CHECK(edge.hits == 2 && edge.phase == GAME_RUNNING && !edge.ring_out_shove && edge.player.shove.x == 0);
    game_step(&interrupted, (GameInput){.move = {-1, 0}, .dash = true});
    run(&interrupted, BOSS_MELEE_REPEAT_TIME + .03f, (GameInput){0});
    CHECK(interrupted.hits == 1 && interrupted.boss.impact.kind == IMPACT_HIT);
    run(&g, BOSS_MELEE_REPEAT_TIME + .03f, (GameInput){0});
    CHECK(g.hits == 2 && g.player.energy == FULL_ENERGY - 7 && g.player.impact.combo == 2);
    CHECK(g.player.stun == 0 && g.boss_mode == BOSS_RECOVER && g.boss_melee_cooldown > 1);
    run(&g, .8f, (GameInput){0});
    CHECK(g.hits == 2 && g.boss_mode == BOSS_PRESS);
}

static void test_seeded_aim_line(void)
{
    int left = 0, right = 0, straight = 0;
    for (unsigned seed = 1; seed <= 144; ++seed) {
        Game g = setup();
        no_food(&g);
        g.rng = seed * 7919u;
        g.player.pos = (Vec2){3.8f, 0};
        g.boss.pos = (Vec2){0, 0};
        g.boss_cooldown = 0;
        Game first = g;
        game_step(&first, (GameInput){0});
        CHECK(first.boss_mode == BOSS_AIM && first.boss.face.y == 0 && first.boss_aim_offset == 0);
        g.boss_has_charged = true;
        Game replay = g;
        game_step(&replay, (GameInput){0});
        game_step(&g, (GameInput){0});
        float offset = g.boss_aim_offset;
        uint32_t rng = g.rng;
        CHECK(replay.boss_aim_offset == offset && replay.rng == rng);
        CHECK(fabsf(offset) <= BOSS_AIM_DEVIATION && fabsf(atan2f(g.boss.face.y, g.boss.face.x) - offset) < .00001f);
        if (offset < 0) ++left; else if (offset > 0) ++right; else ++straight;
        g.player.drive = (Vec2){0, 1};
        run(&g, AIM_TIME - BOSS_AIM_LOCK + .01f, (GameInput){.move = {0, 1}});
        Vec2 locked = g.boss.face;
        CHECK(g.boss_mode == BOSS_AIM && g.boss_timer <= BOSS_AIM_LOCK);
        run(&g, BOSS_AIM_LOCK + .04f, (GameInput){.move = {0, -1}});
        CHECK(g.boss_mode == BOSS_DASH && g.boss_aim_offset == offset && g.rng == rng);
        CHECK(g.boss.face.x == locked.x && g.boss.face.y == locked.y);
        CHECK(g.boss.drive.x > 0 && fabsf(g.boss.drive.x * locked.y - g.boss.drive.y * locked.x) < .00001f);
        CHECK(fabsf(g.boss.pos.x * locked.y - g.boss.pos.y * locked.x) < .00001f);
    }
    if (!(left > 0 && right > 0 && straight > 100)) fprintf(stderr, "aim samples left=%d right=%d straight=%d\n", left, right, straight);
    CHECK(left > 0 && right > 0 && straight > 100);
}

/* Dodge after lock, away from the cover. Observe an actual physics opening,
 * not the selection of an angle or the apparent overlap of two drawings. */
static bool play_bait_charge(Game *g, float side)
{
    while (g->boss_mode == BOSS_AIM && g->boss_timer > game_aim_lock(g)) game_step(g, (GameInput){0});
    CHECK(g->boss_mode == BOSS_AIM);
    Vec2 shown = g->boss.face;
    for (int i = 0; i < GAME_HZ && (g->boss_mode == BOSS_AIM || g->boss_mode == BOSS_DASH); ++i) {
        CHECK(g->boss.face.x == shown.x && g->boss.face.y == shown.y);
        game_step(g, (GameInput){.move = {0, -side}});
    }
    CHECK(g->boss_has_charged && g->hits == 0);
    return g->boss.impact.kind == IMPACT_COUNTER && g->boss.counter_window > 0;
}

static void test_terrain_aim_line(void)
{
    enum { SAMPLES = 144 };
    int guided = 0, straight = 0, narrow = 0;
    for (unsigned seed = 1; seed <= SAMPLES; ++seed) {
        Game g = setup();
        no_food(&g);
        g.rng = seed * 7919u;
        float side = seed % 2 ? 1 : -1;
        g.boss.pos = (Vec2){0, 0};
        g.player.pos = (Vec2){2.35f + .05f * (seed % 3), 0};
        g.boss_cooldown = 0;
        Obstacle *o = &g.obstacles[0];
        o->tree = seed % 4 < 2;
        o->radius = o->tree ? .63f : .50f;
        float contact = o->radius + game_boss_radius(&g);
        o->pos = (Vec2){2.9f + .05f * (seed % 3), side * (contact + .015f * ((int)(seed % 5) - 2))};
        Game existing = g, far = g, broken = g, covered = g, angry = g;
        existing.boss_has_charged = true;
        existing.obstacles[0].pos.y = side * contact * .79f;
        far.obstacles[0].pos.x = 5;
        broken.obstacles[0].broken = true;
        covered.obstacles[1] = (Obstacle){.pos = {1.25f, 0}, .radius = .35f};
        angry.boss_enraged = true;
        angry.boss_rage_left = BOSS_RAGE_TIME;
        game_step(&far, (GameInput){0}); game_step(&broken, (GameInput){0});
        game_step(&covered, (GameInput){0}); game_step(&angry, (GameInput){0});
        CHECK(far.boss_mode == BOSS_AIM && far.boss_aim_offset == 0);
        CHECK(broken.boss_mode == BOSS_AIM && broken.boss_aim_offset == 0);
        CHECK(angry.boss_mode == BOSS_AIM && angry.boss_aim_offset == 0);
        CHECK(covered.boss_mode != BOSS_AIM);
        game_step(&existing, (GameInput){0});
        CHECK(existing.boss_aim_offset == 0);
        narrow += play_bait_charge(&existing, side);

        game_step(&g, (GameInput){0});
        CHECK(g.boss_mode == BOSS_AIM && g.boss_aim_offset * side >= 0);
        CHECK(fabsf(atan2f(g.boss.face.y, g.boss.face.x) - g.boss_aim_offset) < .00001f);
        Game control = g, idle = g;
        control.boss_aim_offset = 0;
        control.boss.face = (Vec2){1, 0};
        straight += play_bait_charge(&control, side);
        bool opened = play_bait_charge(&g, side);
        CHECK(opened == (g.boss_aim_offset != 0));
        guided += opened;
        run(&idle, AIM_TIME + .55f, (GameInput){0});
        CHECK(idle.hits == 1 && idle.boss.counter_window == 0);
    }
    printf("bait aim: near-miss openings guided=%d/%d straight=%d/%d; existing lanes=%d/%d\n",
           guided, SAMPLES, straight, SAMPLES, narrow, SAMPLES);
    CHECK(straight == 0 && guided > SAMPLES / 2 && guided < SAMPLES * 4 / 5 && narrow == SAMPLES);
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
    CHECK(incoming.player.impact.energy_loss > DASH_COST && incoming.player.impact.energy_loss < 3 * DASH_COST);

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
    CHECK(fabsf(outgoing.boss.impact.energy_loss - incoming.player.impact.energy_loss) < .001f);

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
    Game fresh = incoming_charge(150, 150, game_max_energy(150), speed);
    Game tired = incoming_charge(150, 150, 30, speed);
    CHECK(fabsf(fresh.player.impact.energy_loss - tired.player.impact.energy_loss) < .001f);
    CHECK(fabsf(tired.player.shove.x - fresh.player.shove.x) < .001f);
    CHECK(tired.player.stun > fresh.player.stun); /* Fatigue affects the recovery, not the impulse. */

    Game boss_pace = setup();
    no_food(&boss_pace);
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
    CHECK(light.player.impact.energy_loss > DASH_COST && light.player.energy > 0);
    CHECK(light.player.energy < middle.player.energy && middle.player.energy < heavy.player.energy);
    CHECK(light.player.shove.x < middle.player.shove.x && middle.player.shove.x < heavy.player.shove.x);
    Game grown_rival = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, fast);
    CHECK(grown_rival.player.energy < light.player.energy);
    CHECK(grown_rival.player.shove.x < light.player.shove.x);
    Game peak = incoming_charge(START_WEIGHT, BOSS_MAX_WEIGHT, FULL_ENERGY, fast * 1.2f);
    CHECK(peak.phase == GAME_RUNNING && peak.player.energy < grown_rival.player.energy && peak.player.energy > 0);
    Game twice_mass = incoming_charge(75, 150, FULL_ENERGY, fast);
    Game slower = incoming_charge(75, 150, FULL_ENERGY, fast * .5f);
    Game equal = incoming_charge(150, 150, FULL_ENERGY, fast);
    CHECK(twice_mass.player.impact.energy_loss > equal.player.impact.energy_loss);
    CHECK(slower.player.energy > twice_mass.player.energy && slower.player.impact.energy_loss > 0);
    float lethal = twice_mass.player.impact.energy_loss;
    Game after_recovery = incoming_charge(75, 150, lethal + 1, fast);
    CHECK(after_recovery.phase == GAME_RUNNING && fabsf(after_recovery.player.energy - 1) < .01f);
    Game tired = incoming_charge(75, 150, lethal - 1, fast);
    CHECK(tired.phase == GAME_LOST && tired.player.energy == 0);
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
    g.boss.energy = LOW_ENERGY;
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
    CHECK(fabsf(g.boss_weight - before - DIGEST_RATE) < .01f);
    run(&g, g.boss_pending / DIGEST_RATE + .2f, (GameInput){0});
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
    float before_energy = g.player.energy = game_max_energy(g.weight) - .01f;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.player.energy - game_max_energy(g.weight)) < .001f && g.player.energy > before_energy);
    CHECK(fabsf(g.weight - (GOAL_WEIGHT - 1 - (g.player.energy - before_energy) * RECOVERY_WEIGHT_COST)) < .001f);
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
    eater->energy = LOW_ENERGY;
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
    CHECK(eater->energy == LOW_ENERGY + energy_gain);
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
    race.boss.energy = LOW_ENERGY;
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

static Game outgoing_charge(bool graze, bool opening)
{
    Game g = setup();
    g.weight = GOAL_WEIGHT - 1;
    g.boss.energy = FULL_ENERGY;
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    g.player.pos = (Vec2){0, 0};
    g.player.drive = (Vec2){8, 0};
    g.player.dash = .3f;
    g.boss.pos = graze ? (Vec2){.16f, contact + CHARGE_GRAZE * .5f} : (Vec2){contact + .03f, 0};
    g.boss.counter_window = opening ? TERRAIN_OPENING_TIME : 0;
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
    Game barely = passing_charge(CHARGE_GRAZE * .90f, FULL_ENERGY);
    CHECK(barely.player.impact.kind == IMPACT_GRAZE && barely.player.impact.energy_loss > 0);
    CHECK(barely.player.impact.energy_loss < near.player.impact.energy_loss);
    CHECK(near.player.impact.energy_loss < side.player.impact.energy_loss);
    CHECK(side.player.impact.energy_loss < 1); /* A heavier ram must not amplify a graze. */
    CHECK(fabsf(FULL_ENERGY - near.player.energy - near.player.impact.energy_loss) < .001f);
    CHECK(hypotf(near.player.shove.x, near.player.shove.y) < fabsf(direct.player.shove.x) * .25f);
    CHECK(safe.hits == 0 && safe.player.energy == FULL_ENERGY);

    Game player_direct = outgoing_charge(false, false), player_graze = outgoing_charge(true, false);
    Game open_graze = outgoing_charge(true, true);
    CHECK(open_graze.boss.impact.kind == IMPACT_GRAZE && !open_graze.boss_enraged && open_graze.boss_rage_left == 0);
    CHECK(open_graze.opening_hits == 0 && open_graze.boss.energy == player_graze.boss.energy);
    game_step(&open_graze, (GameInput){.follow_up = true});
    CHECK(open_graze.opening_hits == 1 && open_graze.boss.impact.energy_loss >= 22);
    CHECK(player_direct.event == EVENT_RIVAL_HIT && player_graze.event == EVENT_RIVAL_HIT);
    CHECK(player_direct.boss.impact.kind == IMPACT_HIT && player_graze.boss.impact.kind == IMPACT_GRAZE);
    CHECK(player_direct.boss.energy < FULL_ENERGY);
    CHECK(player_graze.boss.impact.energy_loss > 0 && player_graze.boss.impact.energy_loss < .25f * player_direct.boss.impact.energy_loss);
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
        float loss = defender->impact.energy_loss;
        CHECK(defender->impact.kind == IMPACT_GRAZE && loss > 0 && loss < DASH_COST);
        CHECK(fabsf(defender->energy - (FULL_ENERGY - loss)) < .001f);
    }
}

static void test_charge_cooldown(void)
{
    Game g = setup();
    g.boss_mode = BOSS_RECOVER;
    g.boss_timer = 60;
    g.player.pos = (Vec2){0, 0};
    g.boss.pos = (Vec2){game_player_radius(&g) + game_boss_radius(&g) + .01f, 0};
    g.player.drive = (Vec2){7, 0};
    const GameInput charge = {.move = {1, 0}, .dash = true};
    game_step(&g, charge);
    CHECK(g.boss.impact.kind == IMPACT_HIT && g.player.dash == 0 && g.player.dash_cooldown == DASH_COOLDOWN);
    float after = g.player.energy;
    g.player.pos = (Vec2){-2, 0};
    g.boss.pos = (Vec2){3, 0};
    g.boss.stun = g.player.recovery_delay = 60;
    game_step(&g, charge);
    CHECK(g.player.dash == 0 && g.player.energy == after && g.player.dash_cooldown < DASH_COOLDOWN);
    run(&g, DASH_COOLDOWN, (GameInput){0});
    game_step(&g, charge);
    CHECK(g.player.dash > 0 && g.player.energy == after - DASH_COST);

    g = setup();
    g.boss.pos = (Vec2){1.8f, 0};
    g.player.pos = (Vec2){-1.8f, 0};
    g.boss.face = (Vec2){-1, 0};
    g.boss_mode = BOSS_AIM;
    g.boss_timer = GAME_STEP;
    game_step(&g, (GameInput){0});
    CHECK(g.boss.dash > 0 && g.boss.dash_cooldown == DASH_COOLDOWN);
    g.boss_mode = BOSS_PRESS;
    g.boss_cooldown = g.boss.dash = 0;
    game_step(&g, (GameInput){0});
    CHECK(g.boss_mode != BOSS_AIM && g.boss.dash == 0 && g.boss.dash_cooldown < DASH_COOLDOWN);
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
    CHECK(grazed.phase == GAME_RUNNING && grazed.hits == 1 && grazed.player.energy < MIN_ACTIVE_ENERGY);
    float tiny = grazed.player.impact.energy_loss * .5f;
    Game fatal = passing_charge(CHARGE_GRAZE * .5f, tiny);
    CHECK(fatal.phase == GAME_LOST && fatal.end == END_EXHAUSTED && fatal.player.energy == 0);
    CHECK(fatal.player.impact.kind == IMPACT_GRAZE && fatal.player.impact.energy_loss == tiny);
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
    g.player.energy = 25; /* A normal opening blow is lethal here only against the smaller body. */
    CHECK(game_charge_lethal(&g));
    g.player.shove = (Vec2){-9.5f, 0}; /* Already moving with the rival: low relative speed. */
    CHECK(!game_charge_lethal(&g));
    g.player.shove = (Vec2){2, 0};
    CHECK(game_charge_lethal(&g));
    g.player.shove = (Vec2){0};
    g.weight = GOAL_WEIGHT - 1;
    CHECK(!game_charge_lethal(&g));
    g.player.energy = MIN_ACTIVE_ENERGY;
    CHECK(game_charge_lethal(&g));
    float contact = game_player_radius(&g) + game_boss_radius(&g);
    g.player.pos.y = .5f + contact + .75f * CHARGE_GRAZE;
    CHECK(!game_charge_lethal(&g)); /* The warning accounts for a very light glancing hit. */
    g.player.energy = .01f;
    CHECK(game_charge_lethal(&g));
    g.player.pos.y = .5f + contact + CHARGE_GRAZE + .02f;
    CHECK(!game_charge_lethal(&g));
    g.player.pos = (Vec2){-1.6f, .5f};
    g.boss_mode = BOSS_DASH;
    g.boss_timer = .02f;
    CHECK(!game_charge_lethal(&g));
    g.boss.pos.x = -.3f;
    CHECK(!game_charge_lethal(&g)); /* No time to accelerate from a standstill. */
    g.boss.drive = (Vec2){-10, 0};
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

static void test_mass_advantage_follows_attacker(void)
{
    const float pairs[][2] = {{150, 55}, {150, 150}, {55, 150}};
    float damage[3];
    for (int i = 0; i < 3; ++i) {
        Game player = setup(), rival = setup();
        player.weight = rival.boss_weight = pairs[i][0];
        player.boss_weight = rival.weight = pairs[i][1];
        player.boss.energy = rival.player.energy = game_max_energy(pairs[i][1]);
        player.player.energy = rival.boss.energy = game_max_energy(pairs[i][0]);
        Game trade = charge_pair(player, 10, 10), reverse = charge_pair(rival, 10, 10);
        CHECK(trade.event == EVENT_CLASH && reverse.event == EVENT_CLASH);
        CHECK(fabsf(trade.boss.impact.energy_loss - reverse.player.impact.energy_loss) < .001f);
        CHECK(fabsf(trade.player.impact.energy_loss - reverse.boss.impact.energy_loss) < .001f);
        CHECK(trade.player.impact.energy_loss > 0 && trade.boss.impact.energy_loss > 0);
        if (pairs[i][0] > pairs[i][1]) CHECK(trade.boss.impact.energy_loss > 3 * trade.player.impact.energy_loss);
        player = charge_pair(player, 10, 0);
        rival = charge_pair(rival, 0, 10);
        CHECK(player.boss.impact.kind == IMPACT_HIT && rival.player.impact.kind == IMPACT_HIT);
        damage[i] = player.boss.impact.energy_loss;
        CHECK(fabsf(damage[i] - rival.player.impact.energy_loss) < .001f);
        CHECK(fabsf(player.boss.shove.x + rival.player.shove.x) < .001f);
    }
    CHECK(damage[0] > damage[1] && damage[1] > damage[2] && damage[2] > 0);
}

static void test_starting_head_on_charges(void)
{
    /* Sample different run-ups, letting the AI pay for and accelerate each charge. */
    for (int sample = 0; sample < 9; ++sample) {
        Game g = setup();
        no_food(&g);
        for (int strike = 1; strike <= 2; ++strike) {
            g.player.pos = (Vec2){0, 0};
            g.player.shove = g.player.drive = g.boss.shove = g.boss.drive = (Vec2){0};
            g.boss.pos = (Vec2){3.2f + sample * .12f, 0};
            g.boss.face = (Vec2){-1, 0};
            g.player.recovery_delay = 60;
            g.boss_mode = BOSS_AIM;
            g.boss_timer = AIM_TIME;
            float before = g.player.energy, rival_before = g.boss.energy;
            CHECK(g.weight == START_WEIGHT && g.boss_weight == BOSS_START_WEIGHT);
            for (int frame = 0; frame < 2 * GAME_HZ && g.hits < strike; ++frame)
                game_step(&g, (GameInput){0});
            CHECK(g.hits == strike && g.player.impact.kind == IMPACT_HIT && g.meals == 0);
            CHECK(g.boss.energy == rival_before - DASH_COST);
            CHECK(fabsf(before - g.player.energy - g.player.impact.energy_loss) < .001f);
            if (strike == 1) {
                CHECK(g.phase == GAME_RUNNING && g.player.energy >= 30 && g.player.energy <= 36);
                float after = g.player.energy;
                /* Clear the actual cooldown away from the opponent; do not heal either pig. */
                g.player.pos = (Vec2){-3, 0};
                g.player.shove = (Vec2){0};
                g.boss.stun = DASH_COOLDOWN + 1;
                g.player.recovery_delay = 60;
                for (int frame = 0; frame < (DASH_COOLDOWN + 1.1f) * GAME_HZ; ++frame) {
                    float y = (frame / (GAME_HZ / 2)) % 2 ? -1 : 1;
                    game_step(&g, (GameInput){.move = {0, y}});
                }
                CHECK(g.player.energy == after && g.boss.dash_cooldown == 0);
            }
        }
        CHECK(g.phase == GAME_LOST && g.end == END_EXHAUSTED && g.player.energy == 0);
    }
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

static void test_challenge_after_counter(Game untapped, Game tapped)
{
    const GameInput idle = {0};
    CHECK(BOSS_RAGE_TIME == 30.0f && !tapped.ascended && !untapped.boss_enraged);
    CHECK(tapped.boss_enraged && tapped.boss_rage_left == BOSS_RAGE_TIME);
    CHECK(tapped.boss.counter_window > 0 && tapped.boss.stun > 0);
    run(&untapped, TERRAIN_OPENING_TIME + BOSS_CHALLENGE_TIME, idle);
    CHECK(!untapped.boss_enraged); /* A terrain crash alone is not a phase trigger. */

    Game reset = tapped;
    game_reset(&reset, 1);
    CHECK(!reset.boss_challenge_pending && !reset.boss_enraged && !reset.boss_returning && reset.boss_rage_left == 0);

    Game timed = tapped;
    run(&timed, OPENING_TAP_COOLDOWN, idle);
    game_step(&timed, (GameInput){.follow_up = true});
    CHECK(timed.combo_count == 2 && timed.boss_rage_left <= tapped.boss_rage_left - OPENING_TAP_COOLDOWN);
    timed.boss.stun = BOSS_RAGE_TIME + 1; /* Isolate the timer from later encounters. */
    run(&timed, timed.boss_rage_left - .1f, idle);
    CHECK(timed.phase == GAME_RUNNING && timed.boss_enraged && timed.boss_rage_left > 0 && timed.boss_rage_left < .12f);
    run(&timed, .12f, idle);
    CHECK(!timed.boss_enraged && !timed.boss_returning && !timed.boss_challenge_pending && timed.boss_rage_left == 0);

    /* Also cover a late hit whose stun outlasts the opening. */
    for (int late = 0; late < 2; ++late) {
        Game g = tapped;
        if (late) g.boss.counter_window = GAME_STEP;
        float timeout = g.time + TERRAIN_OPENING_TIME + DASH_COOLDOWN;
        while (g.boss_mode != BOSS_CHALLENGE && g.time < timeout && g.phase == GAME_RUNNING) {
            game_step(&g, idle);
            CHECK(g.boss_enraged && g.boss_rage_left > 0);
            if (g.boss.stun > 0) CHECK(g.boss_mode != BOSS_CHALLENGE);
        }
        CHECK(g.boss_mode == BOSS_CHALLENGE && g.boss_enraged && !g.boss_returning);
        CHECK(g.boss_timer == BOSS_CHALLENGE_TIME && g.boss.dash == 0);
        run(&g, BOSS_CHALLENGE_TIME * .5f, idle);
        CHECK(g.boss_mode == BOSS_CHALLENGE && g.boss.dash == 0);
        run(&g, g.boss_timer + GAME_STEP, idle);
        CHECK(g.boss_mode != BOSS_CHALLENGE && g.boss_enraged);
    }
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
    CHECK(success.boss.stun > .6f && success.boss.counter_window == BOSS_HARD_OPENING_TIME);

    /* A visible lock is actionable without answering on its first tick. */
    for (int side = -1; side <= 1; side += 2) {
        for (int delay = 0; delay <= 8; delay += 2) {
            Game late = terrain_bait(lane, center, (Vec2){(float)side, 0}, BOSS_AIM_LOCK - delay * .01f);
            CHECK(late.hits == 0 && late.boss.impact.kind == IMPACT_COUNTER && !late.boss.impact.tree);
            CHECK(late.boss.counter_window > 0 && late.boss.energy == FULL_ENERGY - DASH_COST);
        }
    }

    Game waiting = success;
    waiting.boss.dash_cooldown = 0;
    run(&waiting, 1.45f, (GameInput){0});
    CHECK(waiting.boss_mode == BOSS_RECOVER && waiting.boss.stun == 0 && waiting.boss.counter_window > 1.5f);

    Game chase = success;
    /* Keep the actual crash state: overshoot the sidestep, then reverse on foot. */
    run(&chase, .44f, (GameInput){.move = {0, -1}});
    CHECK(game_follow_up_status(&chase) == TRY_OUT_OF_RANGE);
    for (int i = 0; i < GAME_HZ && chase.combo_count == 0; ++i) {
        CHECK(chase.boss_mode == BOSS_RECOVER);
        Vec2 toward = {chase.boss.pos.x - chase.player.pos.x, chase.boss.pos.y - chase.player.pos.y};
        game_step(&chase, (GameInput){.move = toward, .follow_up = game_follow_up_status(&chase) == TRY_OK});
    }
    CHECK(chase.hits == 0 && chase.boss.impact.kind == IMPACT_COMBO && chase.combo_count == 1);
    CHECK(chase.boss.impact.energy_loss >= OPENING_FIRST_BONUS + 4 && chase.boss.impact.energy_loss <= OPENING_FIRST_BONUS + 6);

    test_challenge_after_counter(success, chase);

    /* Chase recoil rather than moving either pig by hand. Each new hit needs a
     * separate tap, inside the same hard opening and the rolling combo window. */
    float first_tap = chase.time, last_tap = first_tap;
    for (int i = 0; i < 2 * GAME_HZ && chase.opening_hits < 4; ++i) {
        Vec2 toward = {chase.boss.pos.x - chase.player.pos.x, chase.boss.pos.y - chase.player.pos.y};
        bool tap = chase.time - last_tap >= .28f && game_follow_up_status(&chase) == TRY_OK;
        unsigned hits = chase.opening_hits;
        float energy = chase.boss.energy;
        game_step(&chase, (GameInput){.move = toward, .follow_up = tap});
        CHECK(chase.boss.counter_window > 0 && chase.opening_hits == hits + (unsigned)tap);
        if (tap) {
            CHECK(chase.boss.impact.kind == IMPACT_COMBO && chase.boss.impact.combo == hits + 1);
            CHECK(energy - chase.boss.energy >= 4 && energy - chase.boss.energy <= 6);
            last_tap = chase.time;
        }
    }
    CHECK(chase.hits == 0 && chase.combo_count == 4 && chase.opening_hits == 4);
    CHECK(fabsf(chase.boss_rage_left - (BOSS_RAGE_TIME - (chase.time - first_tap))) < .002f);

    /* Begin at the actual crash. Walk after every recoil, tap only when ready. */
    Game ten = success;
    unsigned landed = 0;
    float previous_tap = -1;
    while (ten.boss.counter_window > 0 && ten.phase == GAME_RUNNING) {
        Vec2 walk = {ten.boss.pos.x - ten.player.pos.x, ten.boss.pos.y - ten.player.pos.y};
        bool tap = game_follow_up_status(&ten) == TRY_OK;
        float energy = ten.boss.energy;
        game_step(&ten, (GameInput){.move = walk, .follow_up = tap});
        if (tap) {
            ++landed;
            CHECK(ten.boss.impact.opening_hit == landed && ten.opening_hits == landed);
            CHECK(ten.time - previous_tap >= OPENING_TAP_COOLDOWN - .0001f);
            CHECK(ten.boss.impact.energy_loss == energy - ten.boss.energy);
            float base = ten.boss.impact.energy_loss - (landed == 1 ? OPENING_FIRST_BONUS : 0);
            CHECK(base >= 4 && base <= 6);
            previous_tap = ten.time;
        }
    }
    CHECK(landed == 10 && ten.combo_count == 10 && ten.boss.energy > 0 && ten.boss.counter_window == 0);
    CHECK(ten.combo_window == 0 && game_follow_up_status(&ten) == TRY_NO_OPENING);
    float after_ten = ten.boss.energy;
    game_step(&ten, (GameInput){.follow_up = true});
    CHECK(ten.boss.energy == after_ten && ten.boss.impact.opening_hit == 10 && ten.combo_count == 10);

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
    CHECK(boosted.boss.impact.kind == IMPACT_HIT && boosted.boss_enraged && boosted.boss_rage_left == BOSS_RAGE_TIME);
    CHECK(normal.boss.impact.kind == IMPACT_HIT && !normal.boss_enraged && normal.boss_rage_left == 0);
    CHECK(boosted.boss.impact.energy_loss > normal.boss.impact.energy_loss);
    CHECK(fabsf(boosted.boss.shove.x - normal.boss.shove.x) < .001f && boosted.boss.stun > normal.boss.stun);
    CHECK(fabsf(boosted.boss.impact.energy_loss - OPENING_FIRST_BONUS - normal.boss.impact.energy_loss * TERRAIN_COUNTER_BOOST) < .001f);
    run(&boosted, BOSS_HARD_OPENING_TIME + .05f, (GameInput){0});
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

static void test_opening_boundaries(void)
{
    Game lane = setup();
    no_food(&lane);
    lane.player.pos = (Vec2){-3, 2};
    lane.obstacles[0] = (Obstacle){.radius = .6f, .tree = true};
    aim_at_terrain(&lane, false, 0, 5.5f);
    Game tangent = lane, rage = lane, returning = lane, king = lane;
    tangent.boss.drive = (Vec2){4, 9}; /* Fast charged body, small inward component. */
    tangent.boss.face = (Vec2){.406f, .914f};
    rage.boss_enraged = true;
    rage.boss_rage_left = 6;
    returning.boss_returning = true; /* Last return can outlast rage. */
    king.weight = GOAL_WEIGHT;
    game_step(&tangent, (GameInput){0});
    game_step(&rage, (GameInput){0});
    game_step(&returning, (GameInput){0});
    game_step(&king, (GameInput){0});
    CHECK(tangent.boss.impact.kind == IMPACT_WALL && tangent.boss.counter_window == 0);
    CHECK(rage.boss.counter_window == 0 && rage.boss_rage_left < 6 && !rage.food[FOOD_COUNT].ripe);
    CHECK(returning.boss.counter_window == 0 && !returning.boss_returning);
    CHECK(king.ascended && king.boss.counter_window == 0 && king.opening_hits == 0);

    /* A second crash has its normal physical effects, but cannot re-arm the
     * first-hit reward while the original opening is live. */
    game_step(&lane, (GameInput){0});
    lane.obstacles[0].pos.y = 3;
    Game ram = charge_pair(lane, 8, 0);
    CHECK(ram.opening_hits == 1 && ram.boss.impact.energy_loss > OPENING_FIRST_BONUS);
    game_step(&ram, (GameInput){.follow_up = true});
    CHECK(ram.opening_hits == 2 && ram.boss.impact.energy_loss >= 4 && ram.boss.impact.energy_loss <= 6);
    ram.player.pos = (Vec2){-3, 0};
    ram.boss.stun = 0;
    float remaining = ram.boss.counter_window;
    aim_at_terrain(&ram, false, 0, 9);
    game_step(&ram, (GameInput){0});
    CHECK(BOSS_HARD_OPENING_TIME == 3 && TERRAIN_OPENING_TIME == 3 && BOSS_SOFT_OPENING_TIME == 5);
    CHECK(fabsf(ram.boss.counter_window - fminf(BOSS_HARD_OPENING_TIME, remaining - GAME_STEP)) < .0001f && ram.opening_hits == 2 && ram.food[FOOD_COUNT].ripe);
    Game third = charge_pair(ram, 8, 0);
    Game normal = ram;
    normal.boss.counter_window = 0;
    normal = charge_pair(normal, 8, 0);
    CHECK(third.boss.impact.kind == IMPACT_HIT && third.boss.impact.energy_loss == normal.boss.impact.energy_loss);
    CHECK(third.opening_hits == 3 && third.boss.counter_window > 0 && third.boss_rage_left < BOSS_RAGE_TIME);

    ram.boss.stun = 5;
    run(&ram, BOSS_HARD_OPENING_TIME + .1f, (GameInput){0});
    CHECK(ram.boss.counter_window == 0 && ram.opening_hits == 0 && !ram.boss.tree_opening);
    ram.boss.stun = 0;
    aim_at_terrain(&ram, false, 0, 9);
    game_step(&ram, (GameInput){0});
    ram = charge_pair(ram, 8, 0);
    CHECK(ram.opening_hits == 1 && ram.boss.impact.energy_loss > OPENING_FIRST_BONUS && ram.boss_rage_left < BOSS_RAGE_TIME - 3);
}

static void test_fruit_tree(void)
{
    Game g = setup();
    no_food(&g);
    g.obstacles[0] = (Obstacle){.radius = .60f, .tree = true};
    g.player.pos = (Vec2){3, 2};
    aim_at_terrain(&g, false, 0, 9);
    Game rock = g, slow = g;
    rock.obstacles[0].tree = false;
    aim_at_terrain(&slow, false, 0, 5);
    game_step(&slow, (GameInput){0});
    game_step(&rock, (GameInput){0});
    game_step(&g, (GameInput){0});
    CHECK(!slow.food[FOOD_COUNT].ripe && !rock.food[FOOD_COUNT].ripe);
    CHECK(slow.boss.tree_opening && slow.boss.counter_window == BOSS_SOFT_OPENING_TIME && slow.boss_weight == BOSS_START_WEIGHT);
    CHECK(slow.boss.impact.weight_loss == 0 && slow.boss.shove.x == 0 && slow.fruit_dropped_at[0] == 0);
    CHECK(g.boss.tree_opening && !rock.boss.tree_opening && g.boss.stun == rock.boss.stun);
    CHECK(g.boss.counter_window == BOSS_HARD_OPENING_TIME && g.food[FOOD_COUNT].ripe);
    CHECK(g.food[FOOD_COUNT].kind == APPLE && g.food[FOOD_COUNT].pos.x < -g.obstacles[0].radius);

    Game tap = g, rock_tap = rock;
    tap.player.pos = rock_tap.player.pos = (Vec2){g.boss.pos.x - 1, g.boss.pos.y};
    game_step(&tap, (GameInput){.follow_up = true});
    game_step(&rock_tap, (GameInput){.follow_up = true});
    CHECK(tap.boss.impact.kind == IMPACT_COMBO && rock_tap.boss.impact.energy_loss > tap.boss.impact.energy_loss);

    Game tree_ram = g, rock_ram = rock, normal_ram = g;
    tree_ram.obstacles[0].pos = rock_ram.obstacles[0].pos = normal_ram.obstacles[0].pos = (Vec2){0, 12};
    normal_ram.boss.counter_window = 0;
    tree_ram = charge_pair(tree_ram, 8, 0);
    rock_ram = charge_pair(rock_ram, 8, 0);
    normal_ram = charge_pair(normal_ram, 8, 0);
    CHECK(tree_ram.boss.impact.kind == IMPACT_HIT && normal_ram.boss.impact.kind == IMPACT_HIT);
    CHECK(fabsf(tree_ram.boss.impact.energy_loss - normal_ram.boss.impact.energy_loss - OPENING_FIRST_BONUS) < .001f);
    CHECK(tree_ram.boss.shove.x == normal_ram.boss.shove.x && tree_ram.boss.stun == normal_ram.boss.stun);
    CHECK(rock_ram.boss.impact.energy_loss > tree_ram.boss.impact.energy_loss);

    Game rival_meal = g;
    rival_meal.player.pos = (Vec2){4, 2};
    rival_meal.boss.energy = LOW_ENERGY;
    run(&rival_meal, TERRAIN_OPENING_TIME + 2, (GameInput){0});
    CHECK(!rival_meal.food[FOOD_COUNT].ripe && rival_meal.meals == 0 && rival_meal.boss_pending > 0);
    CHECK(rival_meal.food[FOOD_COUNT].respawn > 0);

    /* Leaving the apple on the ground longer than a growing cycle must not clone it. */
    float first_drop = g.fruit_dropped_at[0];
    Vec2 first_pos = g.food[FOOD_COUNT].pos;
    g.boss.pos = (Vec2){4, 2};
    g.boss.stun = 3 * TREE_APPLE_REGROW;
    run(&g, TREE_APPLE_REGROW + .2f, (GameInput){0});
    CHECK(first_drop > 0 && g.fruit_dropped_at[0] == first_drop && g.food[FOOD_COUNT].ripe);
    CHECK(g.food[FOOD_COUNT].pos.x == first_pos.x && g.food[FOOD_COUNT].pos.y == first_pos.y);
    aim_at_terrain(&g, true, 0, 9);
    g.player.pos.x = -g.player.pos.x; /* Approach the occupied tree from the other side. */
    g.player.drive.x = -g.player.drive.x;
    g.player.face.x = -1;
    game_step(&g, (GameInput){0});
    CHECK(g.player.tree_opening && g.fruit_dropped_at[0] == first_drop && g.food[FOOD_COUNT].ripe);
    CHECK(g.food[FOOD_COUNT].pos.x == first_pos.x && g.food[FOOD_COUNT].pos.y == first_pos.y);
    for (int i = FOOD_COUNT + 1; i < FOOD_SLOT_COUNT; ++i) CHECK(!g.food[i].ripe);

    g.boss.pos = (Vec2){4, 2};
    g.boss.stun = 3 * TREE_APPLE_REGROW;
    g.player.pos = g.food[FOOD_COUNT].pos;
    g.player.shove = (Vec2){0};
    for (int i = 0; i < GAME_HZ * 4 && !g.meals; ++i) game_step(&g, (GameInput){0});
    CHECK(g.meals == 1 && g.pending > 0 && !g.food[FOOD_COUNT].ripe);
    CHECK(fabsf(g.food[FOOD_COUNT].respawn - TREE_APPLE_REGROW) < 2 * GAME_STEP);
    Game broken = g;
    broken.weight = GOAL_WEIGHT;
    game_step(&broken, (GameInput){0});
    aim_at_terrain(&broken, true, 0, 14);
    game_step(&broken, (GameInput){0});
    CHECK(broken.obstacles[0].broken);
    run(&broken, TREE_APPLE_REGROW + .2f, (GameInput){0});
    CHECK(broken.phase == GAME_RUNNING && !broken.food[FOOD_COUNT].ripe && broken.obstacles[0].broken);
    CHECK(broken.fruit_dropped_at[0] == first_drop); /* No apple regrows on the destroyed branch. */
    aim_at_terrain(&g, true, 0, 9);
    game_step(&g, (GameInput){0});
    CHECK(g.player.tree_opening && g.fruit_dropped_at[0] == first_drop && !g.food[FOOD_COUNT].ripe);
    g.player.pos = (Vec2){-3, 2};
    run(&g, g.food[FOOD_COUNT].respawn - .1f, (GameInput){0});
    CHECK(g.fruit_dropped_at[0] == first_drop && !g.food[FOOD_COUNT].ripe);
    run(&g, .2f, (GameInput){0});
    CHECK(g.fruit_dropped_at[0] == 0 && !g.food[FOOD_COUNT].ripe && g.food[FOOD_COUNT].respawn == 0);
    aim_at_terrain(&g, true, 0, 9);
    game_step(&g, (GameInput){0});
    CHECK(g.player.tree_opening && g.fruit_dropped_at[0] > first_drop && g.food[FOOD_COUNT].ripe);
    CHECK(g.food[FOOD_COUNT].kind == APPLE && g.meals == 1);
    game_reset(&g, 1);
    CHECK(g.fruit_dropped_at[0] == 0 && !g.food[FOOD_COUNT].ripe);
}

static void finish_boss_mode(Game *g, BossMode mode)
{
    CHECK(g->boss_mode == mode);
    int frames = (int)ceilf(g->boss_timer / GAME_STEP) + 2;
    while (frames-- > 0 && g->boss_mode == mode) game_step(g, (GameInput){0});
    CHECK(g->phase == GAME_RUNNING && g->boss_mode != mode);
}

/* Sidestep the live dash, then isolate the relative position at the decision frame. */
static void dodge_behind(Game *g)
{
    g->player.pos.y += 2.0f;
    int frames = (int)ceilf(g->boss_timer / GAME_STEP);
    while (frames-- > 0 && g->boss_timer > GAME_STEP) game_step(g, (GameInput){0});
    CHECK(g->boss_mode == BOSS_DASH && g->hits == 0 && g->boss_timer <= GAME_STEP);
    g->player.pos = (Vec2){g->boss.pos.x - 2 * g->boss.face.x, g->boss.pos.y - 2 * g->boss.face.y};
}

static void test_rage_mobility(void)
{
    for (int weight = 75; weight <= 150; weight += 75) {
        Game base = setup();
        no_food(&base);
        base.boss_weight = base.weight = (float)weight;
        base.boss.energy = base.player.energy = game_max_energy(base.weight);
        base.boss.pos = (Vec2){-3, 0};
        base.player.pos = (Vec2){4, 0};
        base.boss_mode = BOSS_PRESS;
        base.boss_cooldown = 5;
        for (int trial = 0; trial < 4; ++trial) {
            Game calm = base;
            if (trial == 1) { calm.boss.drive.x = 3; calm.boss.stun = .2f; } /* brake */
            if (trial == 2) calm.boss.drive.y = 3; /* turn through 90 degrees */
            if (trial == 3) {
                calm.boss.face = (Vec2){1, 0};
                calm.boss_mode = BOSS_DASH;
                calm.boss.dash = calm.boss_timer = .4f;
            }
            Vec2 before = calm.boss.drive;
            Game rage = calm, expired = calm;
            rage.boss_enraged = expired.boss_enraged = true;
            rage.boss_rage_left = 1;
            expired.boss_rage_left = GAME_STEP;
            game_step(&calm, (GameInput){0});
            game_step(&rage, (GameInput){0});
            game_step(&expired, (GameInput){0});
            float change = hypotf(calm.boss.drive.x - before.x, calm.boss.drive.y - before.y);
            CHECK(change > 0 && fabsf(hypotf(rage.boss.drive.x - before.x, rage.boss.drive.y - before.y) - 2 * change) < .001f);
            CHECK(!expired.boss_enraged && expired.boss.drive.x == calm.boss.drive.x && expired.boss.drive.y == calm.boss.drive.y);
            if (trial == 0 || trial == 3) { /* Reach both speed caps on the same clear lane. */
                run(&calm, .25f, (GameInput){0});
                run(&rage, .25f, (GameInput){0});
                float top = calm.boss.drive.x;
                game_step(&calm, (GameInput){0});
                CHECK(fabsf(top - calm.boss.drive.x) < .001f && fabsf(rage.boss.drive.x - 2 * top) < .001f);
            }
        }
    }
}

static void test_rage_charge_warning(void)
{
    Game lane = setup();
    no_food(&lane);
    lane.weight = lane.boss_weight;
    lane.player.pos = (Vec2){1.8f, 0};
    lane.boss.pos = (Vec2){-1.8f, 0};
    lane.boss_cooldown = 0;
    lane.player.energy = 18;
    lane.player.recovery_delay = 5;
    Game calm = lane, rage = lane;
    rage.boss_enraged = true;
    rage.boss_rage_left = BOSS_RAGE_TIME;
    game_step(&calm, (GameInput){0});
    game_step(&rage, (GameInput){0});
    CHECK(calm.boss_mode == BOSS_AIM && rage.boss_mode == BOSS_AIM);
    CHECK(calm.boss_timer == rage.boss_timer && game_aim_lock(&rage) >= .22f);
    CHECK(!game_charge_lethal(&calm) && game_charge_lethal(&rage));
    float stroke = game_charge_reach(&calm);
    CHECK(stroke > 3 && fabsf(stroke - game_charge_reach(&rage)) < .12f);
    finish_boss_mode(&calm, BOSS_AIM);
    finish_boss_mode(&rage, BOSS_AIM);
    CHECK(calm.boss_mode == BOSS_DASH && rage.boss_mode == BOSS_DASH && rage.boss_timer < calm.boss_timer);
    run(&calm, .45f, (GameInput){0});
    run(&rage, .45f, (GameInput){0});
    CHECK(calm.hits == 1 && calm.phase == GAME_RUNNING && rage.hits == 1 && rage.end == END_EXHAUSTED);

    /* Offset only the last acceleration step: both bodies strike at the same
     * actual speed despite their different acceleration. No rage damage bonus. */
    Game probe = lane;
    probe.boss_mode = BOSS_DASH;
    probe.boss.dash = probe.boss_timer = .3f;
    probe.boss.face = (Vec2){-1, 0};
    game_step(&probe, (GameInput){0});
    float step = -probe.boss.drive.x;
    calm = charge_pair(lane, 0, 8 - step);
    lane.boss_enraged = true;
    lane.boss_rage_left = 2;
    rage = charge_pair(lane, 0, 8 - 2 * step);
    CHECK(calm.player.impact.kind == IMPACT_HIT && rage.player.impact.kind == IMPACT_HIT);
    CHECK(calm.player.impact.energy_loss == rage.player.impact.energy_loss && calm.phase == GAME_RUNNING);
}

static void test_return_charge(void)
{
    Game g = setup();
    no_food(&g);
    g.boss_enraged = true;
    g.boss_rage_left = BOSS_RAGE_TIME;
    g.boss.pos = (Vec2){-2, 0};
    g.player.pos = (Vec2){1, 0};
    g.boss_cooldown = 0;
    g.boss.recovery_delay = 60;
    game_step(&g, (GameInput){0});
    finish_boss_mode(&g, BOSS_AIM);
    CHECK(g.boss_mode == BOSS_DASH && !g.boss_returning);
    float first_duration = g.boss_timer, after_first = g.boss.energy;

    Game hit = g, rock = g;
    hit.weight = hit.boss_weight; /* Survive the accelerated solid hit to inspect recovery. */
    finish_boss_mode(&hit, BOSS_DASH);
    CHECK(hit.hits == 1 && hit.boss_mode == BOSS_RECOVER && !hit.boss_returning);
    rock.obstacles[2] = (Obstacle){.pos = {.8f, 0}, .radius = .60f};
    rock.player.pos = (Vec2){-3, 1};
    finish_boss_mode(&rock, BOSS_DASH);
    CHECK(rock.boss.impact.kind == IMPACT_COUNTER && rock.boss_mode == BOSS_RECOVER && !rock.boss_returning);

    dodge_behind(&g);
    Game low = g, front = g, far = g, calm = g;
    low.boss.energy = UNSAFE_ENERGY - MIN_ACTIVE_ENERGY;
    front.player.pos.x = front.boss.pos.x + 2;
    far.player.pos = (Vec2){-ARENA_RADIUS + .2f, 0};
    calm.boss_enraged = false;
    calm.boss_rage_left = 0;
    Game *no_return[] = {&low, &front, &far, &calm};
    for (unsigned i = 0; i < sizeof(no_return) / sizeof(no_return[0]); ++i) {
        finish_boss_mode(no_return[i], BOSS_DASH);
        CHECK(no_return[i]->boss_mode == BOSS_RECOVER && !no_return[i]->boss_returning);
    }

    finish_boss_mode(&g, BOSS_DASH);
    CHECK(g.boss_mode == BOSS_PIVOT && g.boss_timer == BOSS_PIVOT_TIME && g.boss_returning);
    CHECK(g.boss.dash == 0 && g.boss.energy == after_first);
    Game reset = g;
    game_reset(&reset, 2);
    CHECK(!reset.boss_enraged && !reset.boss_returning && !reset.boss_challenge_pending);
    finish_boss_mode(&g, BOSS_PIVOT);
    CHECK(g.boss_mode == BOSS_AIM && g.boss_timer == AIM_TIME && g.boss_returning && g.boss.face.x < 0);
    finish_boss_mode(&g, BOSS_AIM);
    CHECK(g.boss_mode == BOSS_DASH && g.boss_returning && g.boss_timer > 0 && g.boss_timer < first_duration);
    CHECK(g.boss.energy == after_first - DASH_COST);
    dodge_behind(&g);
    finish_boss_mode(&g, BOSS_DASH);
    CHECK(g.boss_mode == BOSS_RECOVER && !g.boss_returning && g.boss_enraged && g.hits == 0);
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
    CHECK(heavy.player.counter_window == TERRAIN_OPENING_TIME && heavy.boss.counter_window == BOSS_HARD_OPENING_TIME);
    CHECK(!heavy.obstacles[0].broken && !heavy.obstacles[2].broken && heavy.player.energy == FULL_ENERGY);
    CHECK(slow.player.impact.kind == IMPACT_WALL && slow.player.impact.weight_loss == 0 && slow.player.counter_window == 0);
    CHECK(slow.boss.impact.kind == IMPACT_COUNTER && slow.boss.impact.weight_loss == 0 && slow.boss.counter_window == BOSS_SOFT_OPENING_TIME);
    CHECK(slow.player.dash == 0 && slow.boss.dash == 0);
    CHECK(slow.player.stun == slow.boss.stun && slow.player.stun > 0 && slow.boss_timer >= BOSS_SOFT_OPENING_TIME * .5f);
    CHECK(slow.player.energy == slow.boss.energy && slow.pending == slow.boss_pending);

    game_step(&heavy, (GameInput){.dash = true});
    CHECK(heavy.player.dash == 0 && heavy.player.stun > 0);
    run(&heavy, 1, (GameInput){0});
    CHECK(heavy.player.stun == 0 && heavy.boss.stun == 0);
    CHECK(heavy.player.counter_window > 0 && heavy.boss.counter_window > 0);
    float player_weight = heavy.weight, boss_weight = heavy.boss_weight;
    float window_before_second_crash = heavy.boss.counter_window;
    aim_at_terrain(&heavy, true, 2, 9);
    aim_at_terrain(&heavy, false, 0, 9);
    game_step(&heavy, (GameInput){0});
    CHECK(heavy.player.impact.kind == IMPACT_COUNTER && !heavy.player.impact.tree && heavy.weight < player_weight);
    CHECK(heavy.boss.impact.kind == IMPACT_COUNTER && heavy.boss.impact.tree && heavy.boss_weight < boss_weight);
    CHECK(heavy.player.counter_window == TERRAIN_OPENING_TIME && fabsf(heavy.boss.counter_window - (window_before_second_crash - GAME_STEP)) < .0001f);

    Game open = setup();
    open.weight = 120;
    Game covered = charge_pair(open, 0, 8);
    open.player.counter_window = TERRAIN_OPENING_TIME;
    open = charge_pair(open, 0, 8);
    CHECK(open.player.impact.kind == IMPACT_HIT && open.player.impact.energy_loss > covered.player.impact.energy_loss);
    CHECK(fabsf(open.player.shove.x - covered.player.shove.x) < .001f && open.player.stun > covered.player.stun);
    CHECK(fabsf(open.player.impact.energy_loss - covered.player.impact.energy_loss * TERRAIN_COUNTER_BOOST) < .001f);
}

static void test_king_victory(void)
{
    Game g = setup();
    g.weight = 190;
    g.boss_weight = BOSS_MAX_WEIGHT;
    g.boss.energy = MIN_ACTIVE_ENERGY;
    Game early = charge_pair(g, 8, 0);
    CHECK(!early.ascended && early.boss.energy == 0 && early.phase == GAME_WON && early.end == END_RIVAL_EXHAUSTED);

    g.weight = GOAL_WEIGHT - .5f * DIGEST_RATE * GAME_STEP;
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
    CHECK(g.hits == 0 && g.player.energy == game_max_energy(GOAL_WEIGHT) && g.player.stun == 0 && g.player.shove.x == 0);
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
    CHECK(g.phase == GAME_RUNNING && energy < FULL_ENERGY && energy > 0 && g.boss.impact.kind == IMPACT_DIVINE);
    CHECK(g.player.dash > 0 && g.player.drive.x > 14 && g.player.energy == game_max_energy(GOAL_WEIGHT));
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
    CHECK(g.player.stun == 0 && g.player.energy == game_max_energy(GOAL_WEIGHT) && g.weight == GOAL_WEIGHT);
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
    CHECK(game_follow_up_status(&closed) == TRY_NO_OPENING);
    game_step(&closed, tap);
    CHECK(closed.boss.energy == FULL_ENERGY && closed.boss.impact.kind == IMPACT_NONE && closed.combo_count == 0);
    CHECK(closed.eat_slot == 0 && closed.eat_progress > .25f && closed.player.energy > 70);

    g.boss.counter_window = TERRAIN_OPENING_TIME;
    Game distant = g, blocked = g, exhausted = g;
    distant.boss.pos.x = 3.5f;
    blocked.obstacles[0] = (Obstacle){.pos = {.65f, 0}, .radius = .20f};
    exhausted.boss.energy = MIN_ACTIVE_ENERGY;
    Game stunned = distant, extended = g;
    stunned.player.stun = .4f;
    extended.boss.pos.x = game_player_radius(&g) + game_boss_radius(&g) + .85f;
    CHECK(game_follow_up_status(&stunned) == TRY_STUNNED && game_follow_up_status(&blocked) == TRY_BLOCKED);
    CHECK(game_follow_up_status(&distant) == TRY_OUT_OF_RANGE && game_follow_up_status(&extended) == TRY_OK);
    game_step(&stunned, tap);
    game_step(&extended, tap);
    CHECK(stunned.opening_hits == 0 && stunned.boss.energy == FULL_ENERGY && extended.opening_hits == 1);
    game_step(&distant, tap);
    game_step(&blocked, tap);
    game_step(&exhausted, tap);
    CHECK(distant.opening_hits == 0 && blocked.opening_hits == 0 && distant.combo_count == 0 && blocked.combo_count == 0);
    blocked.obstacles[0].broken = true;
    game_step(&blocked, tap);
    CHECK(blocked.opening_hits == 1 && blocked.boss.impact.energy_loss >= 22);
    CHECK(exhausted.boss.energy == 0 && exhausted.phase == GAME_WON && exhausted.end == END_RIVAL_EXHAUSTED);

    /* Compare identical taps with and without the first-hit bonus. */
    Game spent = g;
    spent.opening_hits = 1;
    game_step(&g, tap);
    CHECK(g.combo_count == 1 && g.boss.impact.kind == IMPACT_COMBO && g.boss.impact.combo == 1);
    float first = g.boss.impact.energy_loss;
    game_step(&spent, tap);
    CHECK(fabsf(first - spent.boss.impact.energy_loss - OPENING_FIRST_BONUS) < .001f);
    CHECK(fabsf(g.boss.shove.x - spent.boss.shove.x) < .001f && g.boss.shove.y == spent.boss.shove.y);
    CHECK(first >= 22 && first <= 24 && g.boss.energy == FULL_ENERGY - first);
    CHECK(OPENING_TAP_COOLDOWN >= .22f && OPENING_TAP_COOLDOWN <= .26f && game_follow_up_status(&g) == TRY_COOLDOWN);
    Game idle = g;
    run(&g, OPENING_TAP_COOLDOWN - GAME_STEP, tap);
    run(&idle, OPENING_TAP_COOLDOWN - GAME_STEP, (GameInput){0});
    CHECK(g.combo_count == 1 && g.opening_hits == 1 && g.boss.energy == FULL_ENERGY - first);
    CHECK(g.combo_window == idle.combo_window && g.combo_notice == idle.combo_notice &&
        g.boss.stun == idle.boss.stun && g.boss.impact.time == idle.boss.impact.time &&
        g.boss_rage_left == idle.boss_rage_left && g.opening_tap_cooldown == idle.opening_tap_cooldown);
    game_step(&g, tap);
    CHECK(g.combo_count == 2 && g.boss.impact.combo == 2 && g.boss.impact.energy_loss >= 4 && g.boss.impact.energy_loss <= 6);

    Game last_second = g;
    last_second.boss_rage_left = OPENING_TAP_COOLDOWN;
    run(&last_second, OPENING_TAP_COOLDOWN, (GameInput){0});
    game_step(&last_second, tap);
    CHECK(last_second.opening_hits == 3 && !last_second.boss_enraged && last_second.boss_rage_left == 0);

    Game expiring = g;
    expiring.boss.counter_window = GAME_STEP;
    game_step(&expiring, tap);
    CHECK(expiring.boss.counter_window == 0 && expiring.combo_window == 0 && expiring.combo_count == 2);
    CHECK(expiring.boss.energy == g.boss.energy && expiring.boss.impact.time < g.boss.impact.time);
    run(&g, COMBO_TAP_WINDOW + .02f, (GameInput){0});
    CHECK(g.boss.counter_window > 0 && g.combo_window == 0);
    game_step(&g, tap);
    CHECK(g.combo_count == 1 && g.boss.impact.combo == 1 && fabsf(g.boss.impact.energy_loss + OPENING_FIRST_BONUS - first) < .001f);
    CHECK(FULL_ENERGY - g.boss.energy >= 30 && FULL_ENERGY - g.boss.energy <= 36 && g.boss.counter_window > 0);
    float after_three = g.boss.energy;
    run(&g, .08f, tap);
    CHECK(g.boss.energy == after_three && g.opening_hits == 3 && game_follow_up_status(&g) == TRY_COOLDOWN);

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
    const float initial = GOAL_WEIGHT - 5; /* Leave room for a full second of digestion. */
    g.weight = initial;
    g.player.energy = game_max_energy(g.weight);
    g.player.recovery_delay = 60;
    run(&g, 1, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && !g.ascended);
    CHECK(fabsf(g.weight - (initial - OUTER_WEIGHT_LOSS)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - OUTER_WEIGHT_LOSS)) < .01f);
    CHECK(g.player.energy == game_max_energy(g.weight) && g.boss.energy == game_max_energy(g.boss_weight));

    const float player_before = g.player.energy, boss_before = g.boss.energy;
    const float reserve = DIGEST_RATE + 1;
    g.pending = g.boss_pending = reserve;
    run(&g, 1, (GameInput){0});
    CHECK(fabsf(g.weight - (initial - 2 * OUTER_WEIGHT_LOSS + DIGEST_RATE)) < .01f);
    CHECK(fabsf(g.boss_weight - (BOSS_START_WEIGHT - 2 * OUTER_WEIGHT_LOSS + DIGEST_RATE)) < .01f);
    CHECK(fabsf(g.pending - (reserve - DIGEST_RATE)) < .01f && fabsf(g.boss_pending - (reserve - DIGEST_RATE)) < .01f);
    CHECK(g.player.energy == fminf(player_before, game_max_energy(g.weight)));
    CHECK(g.boss.energy == fminf(boss_before, game_max_energy(g.boss_weight)));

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
    CHECK(g.phase == GAME_RUNNING && g.end == END_NONE && g.hits == 0);
    CHECK(hypotf(g.player.pos.x, g.player.pos.y) <= ARENA_RADIUS + .0001f);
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
        no_food(&layout);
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

static void test_overtime(void)
{
    Game g = setup();
    g.time = OVERTIME_START - 1;
    g.player.pos = (Vec2){0, 0};
    g.boss.pos = (Vec2){3, 0};
    g.boss_mode = BOSS_RECOVER;
    g.boss_timer = 60;
    g.player.energy = g.boss.energy = 20;
    game_step(&g, (GameInput){0});
    CHECK(g.player.energy > 20 && g.boss.energy > 20);
    g.time = OVERTIME_START - GAME_STEP / 2;
    float player = g.player.energy, boss = g.boss.energy, weight = g.boss_weight;
    g.food[0] = (Food){.pos = g.player.pos, .kind = BERRY, .ripe = true};
    run(&g, 1, (GameInput){0});
    CHECK(g.phase == GAME_RUNNING && g.meals == 1 && g.pending > 0);
    CHECK(fabsf(g.player.energy - (player - OVERTIME_DRAIN)) < .001f);
    CHECK(fabsf(g.boss.energy - (boss - OVERTIME_DRAIN)) < .001f && g.boss_weight == weight);
    Game win = g, divine = g;
    g.player.energy = win.boss.energy = OVERTIME_DRAIN * GAME_STEP / 2;
    game_step(&g, (GameInput){0});
    game_step(&win, (GameInput){0});
    CHECK(g.phase == GAME_LOST && g.end == END_EXHAUSTED && g.player.energy == 0);
    CHECK(win.phase == GAME_WON && win.end == END_RIVAL_EXHAUSTED && win.boss.energy == 0);
    divine.weight = GOAL_WEIGHT;
    divine.boss.energy = OVERTIME_DRAIN / 2;
    run(&divine, 1, (GameInput){0});
    CHECK(divine.ascended && divine.phase == GAME_WON && divine.end == END_RIVAL_EXHAUSTED);
    CHECK(divine.player.energy == game_max_energy(GOAL_WEIGHT));
}

static void test_bush_rest_cycle(void)
{
    Game g = setup();
    no_food(&g);
    g.bushes[0] = (Vec2){0, 0}; g.bushes[1] = (Vec2){2.2f, 0};
    g.player.pos = (Vec2){-1.1f, 0}; g.player.energy = 48;
    g.boss.pos = (Vec2){0, 4};
    g.boss.stun = g.player.recovery_delay = 60;
    GameInput idle = {0}, right = {.move = {1, 0}};
    for (int i = 0; i < GAME_HZ && g.player.pos.x < -.18f; ++i) {
        game_step(&g, right);
        CHECK(!game_player_hidden(&g));
    }
    for (int i = 0; i < GAME_HZ && !game_player_hidden(&g); ++i) game_step(&g, idle);
    CHECK(game_player_hidden(&g) && g.bush_index == 0);
    Game interrupted = g, overtime = g, charged = g;
    game_step(&interrupted, (GameInput){.follow_up = true});
    CHECK(game_bush_exposed(&interrupted) && !game_player_hidden(&interrupted));
    overtime.time = OVERTIME_START;
    run(&overtime, 2.1f, idle);
    CHECK(!overtime.bush_rest_awarded && overtime.player.energy < 48);
    charged.boss.pos = (Vec2){-2.4f, 0}; charged.boss.face = (Vec2){1, 0};
    charged.boss.stun = 0; charged.boss_mode = BOSS_DASH; charged.boss_timer = charged.boss.dash = .5f;
    run(&charged, .45f, idle);
    CHECK(charged.hits > 0 && !game_player_hidden(&charged));
    for (int i = 1; i < 2 * GAME_HZ - 1; ++i) game_step(&g, idle);
    CHECK(g.player.energy == 48 && game_player_hidden(&g));
    game_step(&g, idle);
    CHECK(g.player.energy == 48 + BUSH_ENERGY && g.bush_rest_awarded);
    game_step(&g, idle);
    CHECK(game_bush_exposed(&g) && !game_player_hidden(&g));
    g.player.pos = (Vec2){1.1f, 0}; game_step(&g, idle);
    g.player.pos = g.bushes[1]; run(&g, BUSH_COOLDOWN + .1f, idle);
    CHECK(game_bush_exposed(&g) && g.player.energy == 48 + BUSH_ENERGY);
    g.player.pos = (Vec2){1.1f, 0}; run(&g, BUSH_REARM_OUTSIDE + .1f, idle);
    g.player.pos = g.bushes[1]; run(&g, 2.1f, idle);
    CHECK(g.player.energy == 48 + 2 * BUSH_ENERGY);

    for (unsigned seed = 1; seed <= 128; ++seed) {
        Game a, b; game_reset(&a, seed); game_reset(&b, seed);
        for (int i = 0; i < BUSH_COUNT; ++i) {
            Vec2 p = a.bushes[i];
            CHECK(p.x == b.bushes[i].x && p.y == b.bushes[i].y);
            CHECK(hypotf(p.x, p.y) + BUSH_RADIUS <= INNER_RADIUS);
            CHECK(hypotf(p.x-a.bushes[1-i].x, p.y-a.bushes[1-i].y) >= 2 * BUSH_RADIUS);
            for (int j = 0; j < OBSTACLE_COUNT; ++j)
                CHECK(hypotf(p.x-a.obstacles[j].pos.x, p.y-a.obstacles[j].pos.y) >= BUSH_RADIUS+a.obstacles[j].radius);
            for (int j = 0; j < FOOD_COUNT; ++j)
                CHECK(hypotf(p.x-a.food[j].pos.x, p.y-a.food[j].pos.y) >= BUSH_RADIUS);
        }
    }
}

int main(void)
{
    test_bush_rest_cycle();
    test_capacity_and_food();
    test_charge_cooldown();
    test_overtime();
    test_food_and_growth();
    test_growth_to_king();
    test_hit_and_loss();
    test_charge_and_ring_out();
    test_outer_ring_hit_eligibility();
    test_comeback_clash();
    test_paid_clash();
    test_stronger_charge_priority();
    test_relative_contact();
    test_weighted_movement();
    test_charge_acceleration();
    test_boss_pace_and_dodge();
    test_fed_rival_keeps_pressure();
    test_late_counter();
    test_boss_forages();
    test_boss_snack_choices();
    test_close_pressure();
    test_seeded_aim_line();
    test_terrain_aim_line();
    test_ram_return_and_free_combo();
    test_symmetric_rules();
    test_weighted_damage();
    test_mass_advantage_follows_attacker();
    test_starting_head_on_charges();
    test_boss_growth_cap();
    test_recovery_cost();
    test_weighted_eating();
    test_glancing_charge();
    test_paid_graze();
    test_active_floor();
    test_charge_danger();
    test_terrain_counter();
    test_rage_mobility();
    test_rage_charge_warning();
    test_return_charge();
    test_terrain_hits_both();
    test_opening_boundaries();
    test_fruit_tree();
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
