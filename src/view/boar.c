#include "boar.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265359f
#define RGB(r,g,b) ((SDL_Color){r,g,b,255})
#define TRI_CAP 3600

enum { MIN_DETAIL=8, MAX_DETAIL=24, MAX_RINGS=MAX_DETAIL/2 };
typedef struct { float x, y, z; } V3;
typedef struct {
    V3 p, normal;
    float facing, depth;
    SDL_Vertex vertex;
    bool projected;
} MeshPoint;
typedef struct { SDL_Vertex vertex[3]; float depth; } Triangle;
typedef struct {
    Triangle triangles[TRI_CAP];
    size_t count;
    Vec2 origin, forward;
    float size, impact;
} Mesh;
typedef struct { SDL_Color color; float fur, gloss; } Material;

static V3 add(V3 a, V3 b) { return (V3){a.x+b.x, a.y+b.y, a.z+b.z}; }
static V3 mul(V3 a, float s) { return (V3){a.x*s, a.y*s, a.z*s}; }
static V3 sub(V3 a, V3 b) { return add(a, mul(b, -1)); }
static float dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V3 cross(V3 a, V3 b) { return (V3){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
static V3 unit(V3 v) { float n = sqrtf(dot(v,v)); return n > .0001f ? mul(v,1/n) : (V3){0,0,1}; }
static float positive(float x) { return x > 0 ? x : 0; }
static float sat(float x) { return x < 1 ? positive(x) : 1; }

/* All boar parts use one of the same even tessellation levels. Reuse their
 * unit grids across parts and frames; poses, normals and lighting still vary. */
static const V3 *sphere_grid(int detail)
{
    static V3 grids[(MAX_DETAIL-MIN_DETAIL)/2+1][(MAX_RINGS+1)*MAX_DETAIL];
    static bool ready[(MAX_DETAIL-MIN_DETAIL)/2+1];
    int level=(detail-MIN_DETAIL)/2;
    V3 *grid=grids[level];
    if (!ready[level]) {
        int rings=detail/2;
        float sx[MAX_DETAIL],sy[MAX_DETAIL];
        for (int i=0;i<detail;++i) {
            float angle=(float)i*(2*PI)/detail;
            sx[i]=cosf(angle);
            sy[i]=sinf(angle);
        }
        for (int j=0;j<=rings;++j) {
            float latitude=(float)j*PI/rings;
            float radial=sinf(latitude),z=cosf(latitude);
            for (int i=0;i<detail;++i) grid[j*detail+i]=(V3){sx[i]*radial,sy[i]*radial,z};
        }
        ready[level]=true;
    }
    return grid;
}

static V3 oriented(const Mesh *m, V3 v)
{
    return (V3){v.x*m->forward.x-v.y*m->forward.y, v.x*m->forward.y+v.y*m->forward.x, v.z};
}

static void prepare_point(const Mesh *m, MeshPoint *v, V3 p, V3 n)
{
    v->p = p;
    v->normal = oriented(m, unit(n));
    v->facing = dot(v->normal,(V3){0,.73f,.68f});
    v->projected = false;
}

/* A culled triangle needs only its three facing values. Project and shade
 * a vertex once, when a surviving triangle actually references it. */
static void project_point(const Mesh *m, MeshPoint *v, Material mat)
{
    if (v->projected) return;
    V3 p = v->p, n = v->normal;
    /* Centre the full footprint (snout to tail) on the collision circle. */
    V3 w = mul(oriented(m, sub(p, (V3){.13f,0,0})), m->size);
    SDL_FPoint screen = scene_project((Vec2){m->origin.x+w.x,m->origin.y+w.y}, w.z);
    float diffuse = positive(dot(n,(V3){-.48f,-.52f,.70f}));
    float rim = .16f * (1 - sat(v->facing)) * positive(n.x+.33f*n.z);
    float highlight = dot(n,(V3){-.32f,.14f,.94f});
    float spec = highlight > 0 ? mat.gloss * powf(highlight,12) : 0;
    float marks = 1;
    if (mat.fur > 0 && p.z > 0)
        marks -= mat.fur*.16f*(.5f+.5f*cosf(26*p.x + 2*cosf(12*p.z)))*sat(p.z*1.3f);
    float exposure = (.59f + .54f*diffuse + rim) * marks;
    float flash = m->impact * .24f;
    SDL_Color c = {(Uint8)(255*sat((mat.color.r*exposure+148*spec)/255+flash)),
        (Uint8)(255*sat((mat.color.g*(exposure+.035f)+129*spec)/255+flash*.65f)),
        (Uint8)(255*sat((mat.color.b*(exposure+.09f)+100*spec)/255+flash*.30f)),255};
    v->vertex = (SDL_Vertex){screen,c,{0,0}};
    v->depth = w.y + w.z*.92f;
    v->projected = true;
}

static void emit(Mesh *m, MeshPoint *a, MeshPoint *b, MeshPoint *c, Material mat)
{
    if (a->facing+b->facing+c->facing <= 0 || m->count >= TRI_CAP) return;
    project_point(m,a,mat);
    project_point(m,b,mat);
    project_point(m,c,mat);
    m->triangles[m->count++] = (Triangle){{a->vertex,b->vertex,c->vertex},(a->depth+b->depth+c->depth)/3};
}

static void ellipsoid(Mesh *m, V3 position, V3 radii, V3 axis, Material mat, int detail)
{
    MeshPoint rows[2][MAX_DETAIL];
    int rings = detail / 2;
    const V3 *grid = sphere_grid(detail);
    V3 a = unit(axis);
    V3 b = unit(cross(fabsf(a.z) > .85f ? (V3){1,0,0} : (V3){0,0,1},a));
    V3 c = cross(a,b);
    /* Adjacent strips share one ring; older rings can be overwritten. */
    for (int j = 0; j <= rings; ++j) {
        MeshPoint *next = rows[j&1];
        for (int i = 0; i < detail; ++i) {
            V3 q = grid[j*detail+i];
            V3 p = add(position,add(mul(a,q.z*radii.x),add(mul(b,q.x*radii.y),mul(c,q.y*radii.z))));
            V3 n = add(mul(a,q.z/radii.x),add(mul(b,q.x/radii.y),mul(c,q.y/radii.z)));
            prepare_point(m,&next[i],p,n);
        }
        if (j == 0) continue;
        MeshPoint *row = rows[(j-1)&1];
        for (int i = 0; i < detail; ++i) {
            int k = i+1 < detail ? i+1 : 0;
            if (j > 1) emit(m,&row[i],&next[i],&row[k],mat);
            if (j < rings) emit(m,&row[k],&next[i],&next[k],mat);
        }
    }
}

static void segment(Mesh *m, V3 from, V3 to, float width, Material mat)
{
    V3 axis = sub(to, from);
    ellipsoid(m, mul(add(from,to),.5f), (V3){sqrtf(dot(axis,axis))*.59f,width,width*.88f}, axis, mat, 10);
}

static void pointed(Mesh *m, V3 root, V3 mid, V3 tip, float width, Material mat)
{
    V3 axis = unit(sub(tip,root));
    V3 a = unit(cross(axis,(V3){1,0,0})), b = unit(cross(axis,a));
    enum { SIDES = 8 };
    MeshPoint base[SIDES], bend[SIDES], point;
    prepare_point(m,&point,tip,axis);
    const V3 *equator = sphere_grid(SIDES)+SIDES*(SIDES/4);
    for (int i = 0; i < SIDES; ++i) {
        V3 n = add(mul(a,equator[i].x),mul(b,equator[i].y));
        prepare_point(m,&base[i],add(root,mul(n,width)),n);
        prepare_point(m,&bend[i],add(mid,mul(n,width*.51f)),add(n,mul(axis,.26f)));
    }
    for (int i = 0; i < SIDES; ++i) {
        int j = (i+1)%SIDES;
        emit(m,&base[i],&base[j],&bend[j],mat);
        emit(m,&base[i],&bend[j],&bend[i],mat);
        emit(m,&bend[i],&bend[j],&point,mat);
    }
}

static int order(const void *left, const void *right)
{
    const Triangle *a = left, *b = right;
    return (a->depth > b->depth) - (a->depth < b->depth);
}

/* Sort compact depth/index pairs without ever moving a vertex. Equal depths
 * have no portable qsort tie order: for such meshes leave the original
 * triangle array untouched and let the original sort decide, as before. */
static const uint16_t *unique_depth_order(const Mesh *m)
{
    if (sizeof(float)!=sizeof(uint32_t) || FLT_RADIX!=2 || FLT_MANT_DIG!=24 || FLT_MAX_EXP!=128) return NULL;
    /* Scratch is reused by the single render thread, not allocated on its stack. */
    enum { HASH_BITS=13, HASH_SIZE=1<<HASH_BITS };
    _Static_assert(TRI_CAP<HASH_SIZE && TRI_CAP<UINT16_MAX,"depth index capacity");
    static uint16_t seen[HASH_SIZE],indices[2][TRI_CAP];
    static uint32_t keys[TRI_CAP];
    unsigned bins[4][256]={{0}};
    memset(seen,0,sizeof seen);
    for (unsigned i=0;i<m->count;++i) {
        uint32_t bits;
        memcpy(&bits,&m->triangles[i].depth,sizeof bits);
        if ((bits & 0x7f800000u)==0x7f800000u) return NULL;
        if ((bits & 0x7fffffffu)==0) bits=0; /* -0 compares equal to +0. */
        uint32_t key=(bits & 0x80000000u) ? ~bits : bits ^ 0x80000000u;
        /* Check before sorting, so symmetric poses never pay for two sorts. */
        unsigned slot=(key*2654435761u)>>(32-HASH_BITS);
        while (seen[slot]) {
            if (keys[seen[slot]-1]==key) return NULL;
            slot=(slot+1) & (HASH_SIZE-1);
        }
        seen[slot]=(uint16_t)(i+1);
        keys[i]=key;
        indices[0][i]=(uint16_t)i;
        for (unsigned pass=0;pass<4;++pass) ++bins[pass][(key>>(8*pass)) & 255u];
    }
    for (unsigned pass=0;pass<4;++pass) {
        unsigned *offset=bins[pass],sum=0;
        for (unsigned k=0;k<256;++k) { unsigned n=offset[k]; offset[k]=sum; sum+=n; }
        const uint16_t *src=indices[pass&1];
        uint16_t *dst=indices[(pass+1)&1];
        for (unsigned i=0;i<m->count;++i) dst[offset[(keys[src[i]]>>(8*pass)) & 255u]++]=src[i];
    }
    return indices[0];
}

void boar_draw(SDL_Renderer *r, const Game *g, bool boss, BoarPose pose)
{
    const Pig *pig = boss ? &g->boss : &g->player;
    const float weight = boss ? g->boss_weight : g->weight;
    const float growth = sat((weight-START_WEIGHT)/(GOAL_WEIGHT-START_WEIGHT));
    const float radius = boss ? game_boss_radius(g) : game_player_radius(g);
    Mesh m;
    m.count = 0;
    m.origin = pig->pos;
    m.forward = pose.facing;
    m.size = radius*1.80f;
    m.impact = pose.impact;
    /* Both boars have brown coats: chestnut for the player, darker umber for the rival. */
    const Material fur = {boss?RGB(143,101,70):RGB(182,132,88),.78f,.09f};
    const Material mane = {boss?RGB(89,60,41):RGB(120,81,50),.85f,.07f};
    const bool raging = boss && g->phase==GAME_RUNNING && g->boss_rage_left>0;
    const Material cheek = {raging?RGB(245,74,47):boss?RGB(166,115,77):RGB(198,146,101),.40f,.12f};
    const Material jaw = {boss?RGB(119,81,54):RGB(155,108,72),.24f,.07f};
    const Material nose = {raging?RGB(253,105,70):boss?RGB(158,111,88):RGB(185,135,110),0,.32f};
    const Material ear = {raging?RGB(252,101,64):boss?RGB(144,89,72):RGB(174,114,94),0,.10f};
    const Material hoof = {RGB(63,42,31),0,.22f}, pupil = {RGB(28,20,17),0,.5f};
    const Material eyelid = {RGB(91,58,39),0,.1f}, ivory = {RGB(253,230,187),0,.29f};
    const V3 front = {1,0,0}, high = {0,0,1};
    const float dip = .15f * pose.lean + .09f * pose.impact;
    const float gait = pose.effort * (1 - .82f * pose.brake);
    const float bob = cosf(pose.stride * 2) * .033f * gait;
    const float body_z = .62f + bob - dip*.26f - .069f*pose.brake;
    const float head_z = .66f + bob - dip + .058f*pose.brake;
    const float belly = boss ? .41f : .37f+.035f*growth;
    const float bend = 1+.12f*pose.impact;
    for (int fore=-1; fore<=1; fore+=2) for (int side=-1;side<=1;side+=2) {
        float phase = pose.stride + (fore==side ? 0 : PI);
        float step = cosf(phase)*(.11f+.15f*gait)*gait + (fore > 0 ? .17f : -.06f)*pose.brake;
        float lift = fmaxf(0,sinf(phase))*.16f*gait;
        if (boss && g->phase==GAME_RUNNING && g->boss_mode==BOSS_CHALLENGE &&
            fore>0 && side==(pose.facing.x>=0 ? 1 : -1)) {
            /* Reach forward with the lifted hoof, then rake it back through the soil. */
            step=-.28f*cosf(pose.stride);
            lift=.26f*positive(sinf(pose.stride));
        }
        V3 hip = {.37f*fore,.25f*side,body_z-.13f};
        V3 knee = {hip.x+step*.58f-.055f,.29f*side,.23f+lift*.5f};
        V3 foot = {hip.x+step,.29f*side,.06f+lift};
        segment(&m,hip,knee,.123f,fur);
        segment(&m,knee,foot,.073f,mane);
        ellipsoid(&m,foot,(V3){.109f,.082f,.060f},front,hoof,10);
    }
    segment(&m,(V3){-.57f,0,body_z+.13f},(V3){-.76f,.02f,body_z+.20f},.039f,mane);
    segment(&m,(V3){-.74f,.02f,body_z+.19f},(V3){-.81f,.11f,body_z+.26f},.026f,fur);
    ellipsoid(&m,(V3){-.10f,0,body_z},(V3){.64f/bend,belly*bend,.335f},front,fur,24);
    ellipsoid(&m,(V3){.28f,0,body_z+.015f},(V3){.42f/bend,.37f*bend,.39f},(V3){.98f,0,.19f},fur,20);
    ellipsoid(&m,(V3){.57f,0,head_z},(V3){.38f,.285f,.257f},(V3){1,0,-.20f},cheek,20);
    ellipsoid(&m,(V3){.775f,0,head_z-.158f},(V3){.236f,.17f,.087f},(V3){1,0,-.12f},jaw,16);
    ellipsoid(&m,(V3){.81f,0,head_z-.065f},(V3){.24f,.19f,.143f},(V3){1,0,-.24f},cheek,18);
    for (int side=-1;side<=1;side+=2) {
        const float y = (float)side;
        V3 ear_axis = {boss?-.52f:-.28f,.32f*y,.86f};
        ellipsoid(&m,(V3){.42f,.211f*y,head_z+.247f},(V3){boss?.179f:.193f,.102f,.050f},ear_axis,mane,14);
        ellipsoid(&m,(V3){.442f,.211f*y,head_z+.270f},(V3){boss?.125f:.141f,.066f,.031f},ear_axis,ear,12);
        ellipsoid(&m,(V3){.676f,.231f*y,head_z+.052f},(V3){.079f,.034f,boss?.052f:.069f},front,eyelid,12);
        ellipsoid(&m,(V3){.700f,.254f*y,head_z+.045f},(V3){.050f,.020f,boss?.032f:.043f},front,pupil,12);
        ellipsoid(&m,(V3){.716f,.267f*y,head_z+.060f},(V3){.015f,.010f,.014f},high,ivory,8);
        float reach = boss ? .88f+.12f*growth : .18f+.70f*growth;
        pointed(&m,(V3){.813f,.151f*y,head_z-.155f},(V3){.865f,.185f*y,head_z-.138f},
            (V3){.899f+.074f*reach,(.204f+.038f*reach)*y,head_z-.10f+.12f*reach}, .018f+.030f*reach,ivory);
    }
    ellipsoid(&m,(V3){.997f,0,head_z-.105f},(V3){.069f,.180f,.115f},front,nose,18);
    for (int side=-1;side<=1;side+=2) {
        ellipsoid(&m,(V3){1.052f,.075f*side,head_z-.105f},(V3){.015f,.041f,.025f},front,eyelid,10);
    }
    {
        float crest = boss ? 1.0f : .28f+.48f*growth;
        ellipsoid(&m,(V3){.04f,0,body_z+.32f},(V3){.43f,.12f,.08f*crest},front,mane,16);
        for (int i = 0; i < 8; ++i) {
            float x = .31f-.10f*i;
            float z = body_z+.35f-.008f*i;
            pointed(&m,(V3){x,0,z},(V3){x-.043f,0,z+.084f*crest},
                (V3){x-.13f,0,z+(.16f-.009f*i)*crest},.057f,mane);
        }
    }
    const uint16_t *indices=unique_depth_order(&m);
    if (!indices) qsort(m.triangles,m.count,sizeof m.triangles[0],order);
    SDL_Vertex vertices[TRI_CAP*3];
    for (size_t i=0;i<m.count;++i)
        memcpy(vertices+3*i,m.triangles[indices?indices[i]:i].vertex,3*sizeof *vertices);
    /* Every mesh vertex is opaque; skip the software backend's blend surfaces. */
    SDL_BlendMode previous = SDL_BLENDMODE_BLEND;
    SDL_GetRenderDrawBlendMode(r,&previous);
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    SDL_RenderGeometry(r,NULL,vertices,(int)m.count*3,NULL,0);
    SDL_SetRenderDrawBlendMode(r,previous);
}
