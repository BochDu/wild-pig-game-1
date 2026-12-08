#include "effects.h"

#include <math.h>

#define TAU 6.28318530718f

static float speed(Vec2 v) { return hypotf(v.x,v.y); }
static float sat(float x) { return fminf(1,fmaxf(0,x)); }
static float approach(float v,float target,float step) { return v < target ? fminf(v+step,target) : fmaxf(v-step,target); }

static float scatter(SceneEffects *fx)
{
    uint32_t n = fx->rng;
    n ^= n << 13; n ^= n >> 17; n ^= n << 5;
    fx->rng = n;
    return (float)(n & 65535u) / 65535.0f;
}

static Debris *throw_debris(SceneEffects *fx, Vec2 pos, Vec2 direction, float power, bool burst)
{
    Debris *d = &fx->debris[fx->next_debris++ % DEBRIS_CAP];
    float angle = scatter(fx)*TAU;
    float radius = scatter(fx)*(burst ? .39f : .24f);
    Vec2 spread = {cosf(angle),sinf(angle)};
    d->pos = (Vec2){pos.x+spread.x*radius,pos.y+spread.y*radius};
    float velocity = (.25f+scatter(fx)*.75f)*power;
    d->velocity = (Vec2){direction.x*velocity+spread.x*power*.5f,direction.y*velocity+spread.y*power*.5f};
    d->height = .02f;
    d->kind = scatter(fx) < .76f ? DUST : (scatter(fx) > .48f ? EARTH : LEAF);
    d->lifetime = d->remaining = (d->kind == DUST ? .34f : .53f)+scatter(fx)*.31f;
    d->lift = (d->kind == DUST ? .65f : 1.35f)+power*(.12f+.3f*scatter(fx));
    d->size = (1.8f+scatter(fx)*2.0f)*(d->kind==DUST?1.6f:1.0f)*(.6f+.14f*power);
    return d;
}

static void throw_fragment(SceneEffects *fx, Vec2 pos, Vec2 dir, float power, DebrisKind kind)
{
    Debris *d = throw_debris(fx,pos,dir,power,true);
    d->kind = kind;
    d->lifetime = d->remaining = .47f+scatter(fx)*.34f;
    d->height = kind == LEAF ? .38f+scatter(fx)*.82f : .13f;
    d->lift = 1.1f+.42f*power*scatter(fx);
    d->size = kind == GOLD ? 2.6f+3.5f*scatter(fx) : 3.2f+4.6f*scatter(fx);
}

static void add_ripple(SceneEffects *fx, const Impact *hit, float lifetime, float energy)
{
    fx->ripples[fx->next_ripple++ % RIPPLE_CAP] = (ImpactRipple){.pos=hit->pos,.direction=hit->direction,
        .remaining=lifetime,.lifetime=lifetime,.energy=energy,.kind=hit->kind,.combo=hit->combo,
        .opening_hit=hit->opening_hit,.tree=hit->tree};
}

static unsigned broken_obstacles(const Game *g)
{
    unsigned mask = 0;
    for (int i=0;i<OBSTACLE_COUNT;++i) if (g->obstacles[i].broken) mask |= 1u << i;
    return mask;
}

void effects_reset(SceneEffects *fx, const Game *g)
{
    *fx = (SceneEffects){.rng = 0xb8134fe9u,.was_ascended = g->ascended,.broken_mask = broken_obstacles(g)};
    fx->pose[0].facing = g->player.face;
    fx->pose[1].facing = g->boss.face;
}

static void obstacle_effects(SceneEffects *fx, const Game *g)
{
    unsigned mask = broken_obstacles(g), fresh = mask & ~fx->broken_mask;
    fx->broken_mask = mask;
    if (!fresh) return;
    const Pig *p = &g->player;
    float v = speed(p->drive);
    Vec2 dir = v > .1f ? (Vec2){p->drive.x/v,p->drive.y/v} : p->face;
    for (int i=0;i<OBSTACLE_COUNT;++i) if (fresh & (1u << i)) {
        const Obstacle *o = &g->obstacles[i];
        Impact hit = {.pos=o->pos,.direction=dir,.kind=IMPACT_BREAK,.tree=o->tree};
        add_ripple(fx,&hit,.42f,4.0f);
        for (int j=0;j<9;++j) throw_debris(fx,o->pos,dir,3.0f,true);
        for (int j=0;j<13;++j) {
            DebrisKind kind = !o->tree ? STONE : j%2 ? LEAF : WOOD;
            throw_fragment(fx,o->pos,dir,2.7f+scatter(fx)*2.1f,kind);
        }
    }
}

static void king_effects(SceneEffects *fx, const Game *g)
{
    const Pig *p = &g->player;
    if (g->ascended && !fx->was_ascended) {
        fx->ascension_pos = p->pos;
        fx->ascension_remaining = ASCENSION_EFFECT_TIME;
        for (int i=0;i<21;++i) {
            float a = (i+scatter(fx))*TAU/21;
            throw_fragment(fx,p->pos,(Vec2){cosf(a),sinf(a)},3.3f,GOLD);
        }
    }
    fx->was_ascended = g->ascended;
    bool trailing = g->ascended && p->dash > 0 && speed(p->drive) > 3.0f;
    fx->trail_sample = trailing ? fx->trail_sample+GAME_STEP : 0;
    if (trailing && (!fx->trailing || fx->trail_sample >= 3*GAME_STEP)) {
        fx->trail[fx->next_trail++ % KING_TRAIL_CAP] = (TrailPoint){p->pos,KING_TRAIL_TIME,!fx->trailing};
        fx->trail_sample = 0;
    }
    fx->trailing = trailing;
}

static void step_boar(SceneEffects *fx, const Pig *p, int i, float mass)
{
    BoarPose *pose = &fx->pose[i];
    float v = speed(p->drive), push = speed(p->shove);
    bool braking = p->dash <= 0 && p->stun <= 0 && fx->last_speed[i] > 1.7f && fx->last_speed[i]-v > .11f;
    float angle = atan2f(pose->facing.y,pose->facing.x), target = atan2f(p->face.y,p->face.x);
    float turn = remainderf(target-angle,TAU);
    angle += approach(0,turn,(i == 1 ? 15.0f : 28-12*mass)*GAME_STEP);
    pose->facing = (Vec2){cosf(angle),sinf(angle)};
    pose->stride = fmodf(pose->stride+v*GAME_STEP*TAU/(.52f+.42f*mass),TAU);
    pose->effort = approach(pose->effort,sat(v/4),7.5f*GAME_STEP);
    pose->lean = approach(pose->lean,p->dash > 0 ? sat(.2f+v/10) : 0,8*GAME_STEP);
    pose->brake = approach(pose->brake,braking ? .55f+.40f*mass : 0,(braking ? 18 : 6)*GAME_STEP);
    pose->impact = approach(pose->impact,0,5*GAME_STEP);
    Vec2 back = v > .1f ? (Vec2){-p->drive.x/v,-p->drive.y/v} : (Vec2){-p->face.x,-p->face.y};
    Vec2 feet = {p->pos.x+.25f*back.x,p->pos.y+.25f*back.y};
    const Impact *hit = &p->impact;
    if (hit->time == IMPACT_NOTICE_TIME && hit->kind != IMPACT_NONE && hit->kind != IMPACT_BREAK) {
        bool graze = hit->kind == IMPACT_GRAZE, counter = hit->kind == IMPACT_COUNTER, wall = hit->kind == IMPACT_WALL;
        bool divine = hit->kind == IMPACT_DIVINE;
        unsigned opening = hit->opening_hit;
        float tier = opening ? 1+(opening-1)*.4f : fminf((float)hit->combo,5);
        bool finisher = divine && hit->combo && hit->combo%3 == 0;
        pose->impact = graze ? .38f : wall ? .60f : hit->combo && !finisher ? .47f+.09f*tier : 1;
        float intensity = graze ? 1.35f : wall ? 2.2f : counter ? 4.8f :
            finisher ? 5.5f : hit->combo ? 1.7f+.45f*tier : divine ? 5.5f : fmaxf(3.1f, fminf(6.2f, push*.50f));
        float lifetime = graze ? .21f : wall ? .26f : counter ? .42f :
            hit->combo && !finisher ? .19f+.025f*tier : .34f;
        if (opening) {
            /* The fifth is a short accent; only the real tenth leaves a long echo. */
            bool peak = opening == OPENING_HIT_LIMIT;
            lifetime = peak ? .82f : opening == 5 ? .36f : .20f;
            intensity = peak ? 4.5f : 1.4f+.23f*opening;
            pose->impact = peak ? 1 : .46f+.043f*opening;
        }
        add_ripple(fx,hit,lifetime,intensity);
        /* Keep rapid taps visible without burying the two boars in dust. */
        int count = opening ? (opening == OPENING_HIT_LIMIT ? 8 : 3) :
            graze ? 5 : hit->combo ? 4+(int)tier+3*finisher : 9+(int)(2*intensity);
        for (int j=0;j<count;++j) {
            if (opening == OPENING_HIT_LIMIT || (divine && (j%2 == 0 || hit->combo))) throw_fragment(fx,hit->pos,hit->direction,intensity*.7f,GOLD);
            else throw_debris(fx,hit->pos,hit->direction,intensity,!graze);
        }
    }
    if (braking && !fx->last_braking[i]) {
        Vec2 front = {p->pos.x-.32f*back.x,p->pos.y-.32f*back.y};
        for (int j=0;j<2+(int)(3*mass);++j) throw_debris(fx,front,back,.8f+v*.17f+mass,false);
    }
    if (p->dash > 0 || braking) {
        fx->emission[i] += GAME_STEP * v * (braking ? 3.8f*mass : 4.7f+2.0f*mass);
        while (fx->emission[i] >= 1) {
            throw_debris(fx,feet,back,.8f+v*.26f+mass,true);
            fx->emission[i] -= 1;
        }
    }
    if (p->dash > 0 && fx->last_dash[i] <= 0) throw_debris(fx,feet,back,1.8f+mass,false);
    fx->last_dash[i] = p->dash;
    fx->last_speed[i] = v;
    fx->last_braking[i] = braking;
}

void effects_step(SceneEffects *fx, const Game *g)
{
    for (unsigned i=0;i<DEBRIS_CAP;++i) {
        Debris *d = &fx->debris[i];
        if (d->remaining <= 0) continue;
        d->remaining -= GAME_STEP;
        d->pos.x += d->velocity.x*GAME_STEP;
        d->pos.y += d->velocity.y*GAME_STEP;
        d->height += d->lift*GAME_STEP;
        d->lift -= (d->kind==DUST ? 2.3f : d->kind==LEAF || d->kind==GOLD ? 5.8f : 10.2f)*GAME_STEP;
        if (d->height < 0) {
            d->height = 0;
            bool bounces = d->kind == EARTH || d->kind == STONE;
            d->lift = bounces && d->lift < -1.0f ? -.25f*d->lift : 0;
            d->velocity.x *= .80f; d->velocity.y *= .80f;
        }
    }
    for (unsigned i=0;i<RIPPLE_CAP;++i)
        fx->ripples[i].remaining = fmaxf(0,fx->ripples[i].remaining-GAME_STEP);
    for (unsigned i=0;i<KING_TRAIL_CAP;++i)
        fx->trail[i].remaining = fmaxf(0,fx->trail[i].remaining-GAME_STEP);
    fx->ascension_remaining = fmaxf(0,fx->ascension_remaining-GAME_STEP);
    /* After the final simulation step only decay: a frozen Impact is not another hit. */
    if (fx->terminal) return;
    king_effects(fx,g);
    obstacle_effects(fx,g);
    step_boar(fx,&g->player,0,g->weight/GOAL_WEIGHT);
    step_boar(fx,&g->boss,1,g->boss_weight/GOAL_WEIGHT);
    fx->terminal = g->phase == GAME_WON || g->phase == GAME_LOST;
    if (fx->terminal) fx->trailing = false;
}
