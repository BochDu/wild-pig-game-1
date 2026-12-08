/* Paired-seed playtest. Policies send normal controls; the opponent, physics,
 * food, map and victory conditions all run unchanged at GAME_HZ. */
#include "game/game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define LIMIT_SECONDS 900
#define MAX_GAMES 1000

typedef enum { BRAWLER, FORAGER, TACTICIAN, STYLES } Style;
static const char *names[] = {"brawler", "forager", "tactician"};
typedef struct { int slot; bool refuel; } Mind;
typedef struct { int dash[2], hit[2], meal[2], terrain, ascended; } Events;
typedef struct {
    int wins, losses, out, exhausted, rival_exhausted, overtime, timeout, five, quiet, no_hits, windows;
    int rage_games, longest_idle_ticks;
    int opening_games, first_counter_games, boss_meal_games, melee_games;
    int duration[MAX_GAMES], win_duration[MAX_GAMES];
    Events events;
} Summary;

static Vec2 minus(Vec2 a, Vec2 b) { return (Vec2){a.x-b.x, a.y-b.y}; }
static Vec2 plus(Vec2 a, Vec2 b) { return (Vec2){a.x+b.x, a.y+b.y}; }
static Vec2 mul(Vec2 a, float k) { return (Vec2){a.x*k, a.y*k}; }
static float dot(Vec2 a, Vec2 b) { return a.x*b.x + a.y*b.y; }
static float length(Vec2 a) { return sqrtf(dot(a,a)); }
static Vec2 unit(Vec2 a) { float l = length(a); return l > .001f ? mul(a, 1/l) : (Vec2){0}; }

/* Local lookahead around visible obstacles. Penalize moving into an obstacle,
 * not moving out of its navigation margin (important when shoved into a tree). */
static float clearance(const Game *g, Vec2 dir, float reach)
{
    float cost = 0;
    for (int i=0; i<OBSTACLE_COUNT; ++i) {
        if (g->obstacles[i].broken) continue;
        Vec2 off = minus(g->obstacles[i].pos, g->player.pos);
        float t = fminf(reach, dot(off,dir));
        if (t <= 0) continue;
        float miss = length(minus(off,mul(dir,t)));
        float margin = g->obstacles[i].radius + game_player_radius(g) + .16f;
        cost += 8*fmaxf(0, margin-miss);
    }
    return cost;
}

static Vec2 navigate(const Game *g, Vec2 dest)
{
    Vec2 delta = minus(dest,g->player.pos), aim = unit(delta), best = aim;
    float reach = fminf(1.55f,length(delta)), score = -100;
    for (int i=0; i<16; ++i) {
        float a = i*(6.2831853f/16);
        Vec2 dir = {aim.x*cosf(a)-aim.y*sinf(a), aim.y*cosf(a)+aim.x*sinf(a)};
        float s = dot(dir,aim) - clearance(g,dir,reach);
        s -= 2*fmaxf(0,length(plus(g->player.pos,mul(dir,reach)))-6.02f);
        if (s>score) { score=s; best=dir; }
    }
    return best;
}

static int pick_food(const Game *g, const Mind *m)
{
    int best = -1;
    float lowest = 1e9f;
    for (int i=0; i<FOOD_SLOT_COUNT; ++i) {
        if (!g->food[i].ripe) continue;
        Vec2 dest = g->food[i].pos, delta = minus(dest,g->player.pos);
        float cost = length(delta) + .35f*clearance(g,unit(delta),length(delta));
        cost += .8f*fmaxf(0,2.4f-length(minus(dest,g->boss.pos)));
        if (i==m->slot) cost -= .8f;
        if (i==g->eat_slot) cost -= 2;
        if (cost<lowest) { lowest=cost; best=i; }
    }
    return best;
}

static GameInput decide(const Game *g, Mind *m, Style style)
{
    GameInput in = {0};
    Vec2 p=g->player.pos, b=g->boss.pos, to=minus(b,p), dir=unit(to);
    float dist=length(to), contact=game_player_radius(g)+game_boss_radius(g);
    float energy=g->player.energy/game_max_energy(g->weight);
    if (energy < (style==BRAWLER ? .29f : .52f)) m->refuel=true;
    if (energy > (style==BRAWLER ? .52f : .78f)) m->refuel=false;
    bool opening = game_follow_up_unlocked(g);
    if (opening && dist < contact+.62f) in.follow_up = true;
    bool danger = g->boss_mode==BOSS_AIM || g->boss_mode==BOSS_DASH;
    if (danger && style!=BRAWLER && !g->ascended) {
        Vec2 face=g->boss.face, side={-face.y,face.x}, off=minus(p,b);
        if (dot(off,face)>0 && fabsf(dot(off,side))<contact+.30f && dist < BOSS_CHARGE_RANGE+contact) {
            Vec2 a=plus(p,mul(side,1.75f)), c=minus(p,mul(side,1.75f));
            float left=clearance(g,side,1.75f)+.5f*length(a)-dot(off,side);
            float right=clearance(g,mul(side,-1),1.75f)+.5f*length(c)+dot(off,side);
            in.move=navigate(g,left<right?a:c);
            return in;
        }
    }
    m->slot=pick_food(g,m);
    bool attack=g->ascended || opening || g->time>=OVERTIME_START || m->slot<0;
    if (style==BRAWLER && !m->refuel) attack=true;
    if (style==TACTICIAN && !m->refuel && (g->boss_mode==BOSS_RECOVER ||
        g->boss_mode==BOSS_EAT || g->boss.energy < .45f*game_max_energy(g->boss_weight) ||
        (g->weight>.85f*g->boss_weight && dist<3.5f))) attack=true;
    if (!attack) {
        Vec2 food=g->food[m->slot].pos;
        /* Approach from the inner side of the fruit, then release movement to eat. */
        if (length(minus(food,p))>.87f)
            in.move=navigate(g,minus(food,mul(unit(food),.45f)));
    } else {
        Vec2 target=plus(b,mul(g->boss.drive,.10f));
        bool clear=clearance(g,dir,fmaxf(0,dist-contact))<.15f;
        in.move=navigate(g,target);
        in.dash=clear && dist<contact+(g->ascended?3.9f:2.30f) && !in.follow_up &&
            g->player.dash<=0 && g->player.stun<=0 && (g->ascended || game_dash_safe(g->player.energy));
        if (in.dash) in.move=unit(minus(target,p));
    }
    return in;
}

static void observe(void *context,const GameTrace *t)
{
    Events *e=context;
    if (t->kind==TRACE_DASH && t->dash.result==TRY_OK) ++e->dash[t->rival];
    if (t->kind==TRACE_MEAL) ++e->meal[t->rival];
    if (t->kind==TRACE_HIT) ++e->hit[!t->rival]; /* attributed to attacker */
    if (t->kind==TRACE_TERRAIN) ++e->terrain;
    if (t->kind==TRACE_ASCENDED) ++e->ascended;
}
static int actions(const Events *e)
{
    return e->dash[0]+e->dash[1]+e->meal[0]+e->meal[1]+e->hit[0]+e->hit[1]+e->terrain;
}
static void match(Summary *s, Style style, unsigned seed, int index, int reaction_ticks)
{
    Game g; Mind m={.slot=-1}; GameInput in={0};
    game_reset(&g,seed); game_begin(&g); g.trace=observe; g.trace_context=&s->events;
    int prior=actions(&s->events), prior_hits=s->events.hit[0]+s->events.hit[1], n=0;
    int idle_ticks=0;
    bool saw_rage=false, had_opening=false, landed_counter=false, saw_melee=false;
    int prior_meals=s->events.meal[1];
    while (g.phase==GAME_RUNNING && n<LIMIT_SECONDS*GAME_HZ) {
        if (n%reaction_ticks==0) {
            in=decide(&g,&m,style);
            /* The actual keyboard/D-pad emits only eight directions and stop. */
            float x=in.move.x, y=in.move.y, cutoff=.41421356f;
            in.move.x=fabsf(x)>cutoff*fabsf(y)?copysignf(1,x):0;
            in.move.y=fabsf(y)>cutoff*fabsf(x)?copysignf(1,y):0;
        }
        Vec2 old_boss_pos=g.boss.pos;
        game_step(&g,in); in.dash=in.follow_up=false; ++n;
        saw_rage|=g.boss_enraged;
        saw_melee|=g.boss_mode==BOSS_MELEE_WINDUP;
        had_opening|=!g.ascended && g.boss.counter_window>0;
        landed_counter|=!g.ascended && g.opening_hits>0;
        /* Exclude deliberate stops (aim, recovery, eating or challenge). */
        bool idle=g.phase==GAME_RUNNING && g.boss_mode==BOSS_PRESS && g.boss.stun<=0 &&
            g.boss.energy>=.75f*game_max_energy(g.boss_weight) && length(minus(g.boss.pos,old_boss_pos))<.1f*GAME_STEP;
        idle_ticks=idle?idle_ticks+1:0;
        if (idle_ticks>s->longest_idle_ticks) s->longest_idle_ticks=idle_ticks;
        if (n%(15*GAME_HZ)==0) {
            int current=actions(&s->events);
            int hits=s->events.hit[0]+s->events.hit[1];
            ++s->windows; s->quiet+=current==prior; prior=current;
            s->no_hits+=hits==prior_hits; prior_hits=hits;
        }
    }
    s->rage_games+=saw_rage; s->melee_games+=saw_melee;
    s->opening_games+=had_opening; s->first_counter_games+=landed_counter;
    s->boss_meal_games+=s->events.meal[1]>prior_meals;
    s->duration[index]=n; s->five+=n>=300*GAME_HZ; s->overtime+=g.time>=OVERTIME_START;
    if (g.phase==GAME_WON) s->win_duration[s->wins++]=n;
    s->losses+=g.phase==GAME_LOST; s->timeout+=g.phase==GAME_RUNNING;
    s->out+=g.end==END_RING_OUT; s->exhausted+=g.end==END_EXHAUSTED; s->rival_exhausted+=g.end==END_RIVAL_EXHAUSTED;
}
static int compare(const void *a, const void *b) { return *(const int*)a-*(const int*)b; }
int main(int argc,char **argv)
{
    char *end=NULL;
    long count=argc>1?strtol(argv[1],&end,10):40;
    if (argc>4 || count<1 || count>MAX_GAMES || (argc>1 && *end)) {
        fprintf(stderr,"usage: pig_balance_sim [games-per-style:1..1000] [first-seed] [decisions-per-second:4|8]\n"); return 2;
    }
    unsigned long first=argc>2?strtoul(argv[2],&end,10):1;
    if (first==0 || first>UINT32_MAX-(unsigned long)count+1 || (argc>2 && *end)) return 2;
    long hz=argc>3?strtol(argv[3],&end,10):8;
    if ((hz!=4 && hz!=8) || (argc>3 && *end)) return 2;
    int reaction_ticks=GAME_HZ/(int)hz;
    printf("paired seeds %lu..%lu; %d Hz, decisions every %d ticks, censor %d s\n",first,first+count-1,GAME_HZ,reaction_ticks,LIMIT_SECONDS);
    int incomplete=0, pooled[STYLES*MAX_GAMES], wins=0, long_games=0, long_wins=0;
    for (Style style=BRAWLER;style<STYLES;++style) {
        Summary s={0};
        for (int i=0;i<count;++i) match(&s,style,(unsigned)first+i,i,reaction_ticks);
        qsort(s.duration,(size_t)count,sizeof *s.duration,compare);
        qsort(s.win_duration,(size_t)s.wins,sizeof *s.win_duration,compare);
        double median=(s.duration[(count-1)/2]+s.duration[count/2])/(2.0*GAME_HZ);
        char win_median[24]="n/a";
        if (s.wins) snprintf(win_median,sizeof win_median,"%.1fs",
            (s.win_duration[(s.wins-1)/2]+s.win_duration[s.wins/2])/(2.0*GAME_HZ));
        double p10=s.duration[(count-1)/10]/(double)GAME_HZ, p90=s.duration[(9*count-1)/10]/(double)GAME_HZ;
        printf("%s n=%ld player=%d(%.1f%%) boss=%d(%.1f%%) timeout=%d median=%.1fs >=300s=%d(%.1f%%) overtime=%d "
               "end[playerExhaust/ring/bossExhaust]=%d/%d/%d ascend=%d "
               "perGame[player/boss] dash=%.1f/%.1f hits=%.1f/%.1f meals=%.1f/%.1f terrain=%.1f quiet15s=%d/%d noHit15s=%d/%d p10/p90=%.1f/%.1fs playerWinMedian=%s\n",
               names[style],count,s.wins,100.*s.wins/count,s.losses,100.*s.losses/count,s.timeout,median,s.five,100.*s.five/count,s.overtime,
               s.exhausted,s.out,s.rival_exhausted,s.events.ascended,
               s.events.dash[0]/(double)count,s.events.dash[1]/(double)count,s.events.hit[0]/(double)count,s.events.hit[1]/(double)count,
               s.events.meal[0]/(double)count,s.events.meal[1]/(double)count,s.events.terrain/(double)count,s.quiet,s.windows,s.no_hits,s.windows,p10,p90,win_median);
        printf("  rage_seen=%d/%ld longest_healthy_press_idle=%.2fs opening_games=%d first_counter_games=%d boss_meal_games=%d melee_games=%d\n",
            s.rage_games,count,s.longest_idle_ticks/(double)GAME_HZ,s.opening_games,s.first_counter_games,s.boss_meal_games,s.melee_games);
        for (int i=0;i<count;++i) pooled[style*count+i]=s.duration[i];
        for (int i=0;i<s.wins;++i) long_wins+=s.win_duration[i]>=300*GAME_HZ;
        wins+=s.wins; long_games+=s.five;
        fflush(stdout); incomplete+=s.timeout;
    }
    long total=STYLES*count;
    qsort(pooled,(size_t)total,sizeof *pooled,compare);
    printf("pooled n=%ld player=%d boss=%ld timeout=%d median=%.1fs >=300s=%d/%ld playerWins>=300s=%d/%d\n",
           total,wins,total-wins-incomplete,incomplete,(pooled[(total-1)/2]+pooled[total/2])/(2.0*GAME_HZ),
           long_games,total,long_wins,wins);
    return incomplete?1:0;
}
