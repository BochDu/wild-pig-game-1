#include "boar.h"

#include <math.h>
#include <stdlib.h>

#define PI 3.14159265359f
#define RGB(r,g,b) ((SDL_Color){r,g,b,255})
#define TRI_CAP 3600

enum { MIN_DETAIL=8, MAX_DETAIL=24, MAX_RINGS=MAX_DETAIL/2 };
typedef struct { float x, y, z; } V3;
typedef struct { SDL_Vertex vertex; float depth, facing; } MeshPoint;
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

static MeshPoint project_point(const Mesh *m, V3 p, V3 n, Material mat)
{
    n = oriented(m, unit(n));
    /* Centre the full footprint (snout to tail) on the collision circle. */
    V3 w = mul(oriented(m, sub(p, (V3){.13f,0,0})), m->size);
    SDL_FPoint screen = scene_project((Vec2){m->origin.x+w.x,m->origin.y+w.y}, w.z);
    float diffuse = positive(dot(n,(V3){-.48f,-.52f,.70f}));
    float facing = dot(n,(V3){0,.73f,.68f});
    float rim = .16f * (1 - sat(facing)) * positive(n.x+.33f*n.z);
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
    return (MeshPoint){{screen,c,{0,0}}, w.y + w.z*.92f, facing};
}

static void emit(Mesh *m, MeshPoint a, MeshPoint b, MeshPoint c)
{
    if (a.facing+b.facing+c.facing <= 0 || m->count >= TRI_CAP) return;
    m->triangles[m->count++] = (Triangle){{a.vertex,b.vertex,c.vertex},(a.depth+b.depth+c.depth)/3};
}

static void ellipsoid(Mesh *m, V3 position, V3 radii, V3 axis, Material mat, int detail)
{
    MeshPoint v[(MAX_RINGS+1)*MAX_DETAIL];
    int rings = detail / 2;
    const V3 *grid = sphere_grid(detail);
    V3 a = unit(axis);
    V3 b = unit(cross(fabsf(a.z) > .85f ? (V3){1,0,0} : (V3){0,0,1},a));
    V3 c = cross(a,b);
    for (int i = 0; i < (rings+1)*detail; ++i) {
        V3 q = grid[i];
        V3 p = add(position,add(mul(a,q.z*radii.x),add(mul(b,q.x*radii.y),mul(c,q.y*radii.z))));
        V3 n = add(mul(a,q.z/radii.x),add(mul(b,q.x/radii.y),mul(c,q.y/radii.z)));
        v[i] = project_point(m,p,n,mat);
    }
    for (int j = 0; j < rings; ++j) for (int i = 0; i < detail; ++i) {
        int k = i+1 < detail ? i+1 : 0, row = j*detail, next = row+detail;
        if (j > 0) emit(m,v[row+i],v[next+i],v[row+k]);
        if (j+1 < rings) emit(m,v[row+k],v[next+i],v[next+k]);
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
    MeshPoint base[SIDES], bend[SIDES];
    MeshPoint point = project_point(m,tip,axis,mat);
    const V3 *equator = sphere_grid(SIDES)+SIDES*(SIDES/4);
    for (int i = 0; i < SIDES; ++i) {
        V3 n = add(mul(a,equator[i].x),mul(b,equator[i].y));
        base[i] = project_point(m,add(root,mul(n,width)),n,mat);
        bend[i] = project_point(m,add(mid,mul(n,width*.51f)),add(n,mul(axis,.26f)),mat);
    }
    for (int i = 0; i < SIDES; ++i) {
        int j = (i+1)%SIDES;
        emit(m,base[i],base[j],bend[j]);
        emit(m,base[i],bend[j],bend[i]);
        emit(m,bend[i],bend[j],point);
    }
}

static int order(const void *left, const void *right)
{
    const Triangle *a = left, *b = right;
    return (a->depth > b->depth) - (a->depth < b->depth);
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
    qsort(m.triangles,m.count,sizeof m.triangles[0],order);
    SDL_Vertex vertices[TRI_CAP*3];
    for (size_t i=0;i<m.count;++i) for (int j=0;j<3;++j) vertices[i*3+j]=m.triangles[i].vertex[j];
    SDL_RenderGeometry(r,NULL,vertices,(int)m.count*3,NULL,0);
}
