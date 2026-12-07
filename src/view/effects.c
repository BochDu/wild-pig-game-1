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

static void throw_debris(SceneEffects *fx, Vec2 pos, Vec2 direction, float power, bool burst)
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
}

void effects_reset(SceneEffects *fx, const Game *g)
{
    *fx = (SceneEffects){.rng = 0xb8134fe9u};
    fx->pose[0].facing = g->player.face;
    fx->pose[1].facing = g->boss.face;
}

static void step_boar(SceneEffects *fx, const Pig *p, int i, float mass, float radius)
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
    if (p->hit > fx->previous_hit[i]+.01f) {
        pose->impact = 1;
        float intensity = fmaxf(2,push*.46f);
        Vec2 spray = push > .01f ? (Vec2){p->shove.x/push,p->shove.y/push} : back;
        Vec2 contact = {p->pos.x-spray.x*radius,p->pos.y-spray.y*radius};
        fx->ripples[fx->next_ripple++ % RIPPLE_CAP] = (ImpactRipple){contact,.30f,intensity};
        for (int j=0;j<8+(int)(2*intensity);++j) throw_debris(fx,contact,spray,intensity,true);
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
    fx->previous_hit[i] = p->hit;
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
        d->lift -= (d->kind==DUST ? 2.3f : 10.2f)*GAME_STEP;
        if (d->height < 0) {
            d->height = 0;
            d->lift = d->kind == EARTH && d->lift < -1.0f ? -.25f*d->lift : 0;
            d->velocity.x *= .80f; d->velocity.y *= .80f;
        }
    }
    for (unsigned i=0;i<RIPPLE_CAP;++i)
        fx->ripples[i].remaining = fmaxf(0,fx->ripples[i].remaining-GAME_STEP);
    step_boar(fx,&g->player,0,g->weight/GOAL_WEIGHT,game_player_radius(g));
    step_boar(fx,&g->boss,1,g->boss_weight/GOAL_WEIGHT,game_boss_radius(g));
}
