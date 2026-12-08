#include "scene.h"
#include "ui.h"
#include "boar.h"

#include <math.h>
#include <stdlib.h>

#define TAU 6.28318530718f
#define RGB(r,g,b) ((SDL_Color){r,g,b,255})
#define RGBA(r,g,b,a) ((SDL_Color){r,g,b,a})

typedef SDL_FPoint Point;
enum { BATCH_VERTICES=1024, BATCH_INDICES=3072, OVAL_MAX_SEGMENTS=40, ARENA_SEGMENTS=96 };
typedef struct {
    SDL_Renderer *renderer;
    SDL_Vertex vertices[BATCH_VERTICES];
    int indices[BATCH_INDICES];
    int vertex_count, index_count;
} GeometryBatch;
typedef enum { ITEM_TREE, ITEM_ROCK, ITEM_FOOD, ITEM_PLAYER, ITEM_BOSS, ITEM_DEBRIS } ItemKind;
typedef struct { Vec2 pos; ItemKind kind; int index; float size; } Item;

Point scene_project(Vec2 p, float h)
{
    const float horizontal_scale = 48.0f + 1.45f * p.y;
    return (Point){VIEW_WIDTH / 2.0f + p.x * horizontal_scale, 371 + p.y * 40 - h * 43};
}

static float sat(float x) { return fminf(1,fmaxf(0,x)); }
static void color(SDL_Renderer *r, SDL_Color c) { SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a); }

static SDL_Color mix(SDL_Color a, SDL_Color b, float t)
{
    return (SDL_Color){(Uint8)(a.r+(b.r-a.r)*t),(Uint8)(a.g+(b.g-a.g)*t),
        (Uint8)(a.b+(b.b-a.b)*t),(Uint8)(a.a+(b.a-a.a)*t)};
}

static float noise(unsigned i)
{
    i ^= i >> 16; i *= 0x7feb352du; i ^= i >> 15; i *= 0x846ca68bu; i ^= i >> 16;
    return (float)(i & 65535u)/65535.0f;
}

static void batch_begin(GeometryBatch *batch,SDL_Renderer *r)
{
    batch->renderer=r;
    batch->vertex_count=batch->index_count=0;
}

/* Keep painter order across lines, meshes and UI drawn outside the batch. */
static void batch_flush(GeometryBatch *batch)
{
    if (!batch->index_count) return;
    SDL_RenderGeometry(batch->renderer,NULL,batch->vertices,batch->vertex_count,batch->indices,batch->index_count);
    batch->vertex_count=batch->index_count=0;
}

static int batch_reserve(GeometryBatch *batch,int vertices,int indices)
{
    if (batch->vertex_count+vertices>BATCH_VERTICES || batch->index_count+indices>BATCH_INDICES)
        batch_flush(batch);
    int first=batch->vertex_count;
    batch->vertex_count+=vertices;
    batch->index_count+=indices;
    return first;
}

static void polygon_vertices(SDL_Vertex *v,int *indices,int first,const Point *points,const SDL_Color *colors,int count)
{
    for (int i=0;i<count;++i) v[i]=(SDL_Vertex){points[i],colors[i],{0,0}};
    for (int i=0;i<count-2;++i) {
        indices[i*3]=first; indices[i*3+1]=first+i+1; indices[i*3+2]=first+i+2;
    }
}

static void poly(SDL_Renderer *r, const Point *points, const SDL_Color *colors, int count)
{
    SDL_Vertex v[12];
    int indices[30];
    polygon_vertices(v,indices,0,points,colors,count);
    SDL_RenderGeometry(r,NULL,v,count,indices,(count-2)*3);
}

static void batch_poly(GeometryBatch *batch,const Point *points,const SDL_Color *colors,int count)
{
    int index_count=(count-2)*3, first=batch_reserve(batch,count,index_count);
    polygon_vertices(batch->vertices+first,batch->indices+batch->index_count-index_count,first,points,colors,count);
}

static void shape(SDL_Renderer *r, const Point *p, int count, SDL_Color c)
{
    SDL_Color colors[12];
    for (int i=0;i<count;++i) colors[i]=c;
    poly(r,p,colors,count);
}

static void line(SDL_Renderer *r, Point a, Point b, SDL_Color c)
{
    color(r,c);
    SDL_RenderDrawLineF(r,a.x,a.y,b.x,b.y);
}

static void batch_line(GeometryBatch *batch,Point a,Point b,SDL_Color c)
{
    batch_flush(batch);
    line(batch->renderer,a,b,c);
}

static const Point *circle(int segments)
{
    static const int sizes[]={12,24,32,OVAL_MAX_SEGMENTS,ARENA_SEGMENTS};
    static Point points[SDL_arraysize(sizes)][ARENA_SEGMENTS+1];
    static bool ready;
    if (!ready) {
        for (unsigned k=0;k<SDL_arraysize(sizes);++k) for (int i=0;i<=sizes[k];++i) {
            float theta=TAU*i/sizes[k];
            points[k][i]=(Point){cosf(theta),sinf(theta)};
        }
        ready=true;
    }
    return points[segments==12?0:segments==24?1:segments==32?2:segments==OVAL_MAX_SEGMENTS?3:4];
}

static void ground_ring(GeometryBatch *batch,Vec2 pos,float radius,float width,SDL_Color tint,bool dashed,float angle)
{
    enum { SEGMENTS=32, BANDS=3 };
    int segments=dashed?SEGMENTS*5/8:SEGMENTS;
    int index_count=segments*(BANDS-1)*6,first=batch_reserve(batch,SEGMENTS*BANDS,index_count);
    SDL_Vertex *vertices=batch->vertices+first;
    int *indices=batch->indices+batch->index_count-index_count;
    const Point *unit=circle(SEGMENTS);
    float c=cosf(angle),s=sinf(angle);
    SDL_Color clear=tint;
    clear.a=0;
    for (int i=0;i<SEGMENTS;++i) {
        float x=unit[i].x*c-unit[i].y*s,y=unit[i].x*s+unit[i].y*c;
        for (int j=0;j<BANDS;++j) {
            float d=radius+(j-1)*width;
            Point p=scene_project((Vec2){pos.x+d*x,pos.y+d*y},0);
            vertices[i*BANDS+j]=(SDL_Vertex){p,j==1?tint:clear,{0,0}};
        }
        if (dashed && i%8>=5) continue;
        for (int j=0;j<BANDS-1;++j) {
            int a=first+i*BANDS+j,b=first+((i+1)%SEGMENTS)*BANDS+j;
            *indices++=a; *indices++=b; *indices++=b+1;
            *indices++=a; *indices++=b+1; *indices++=a+1;
        }
    }
}

static void oval(GeometryBatch *batch,float x,float y,float a,float b,float angle,SDL_Color middle,SDL_Color rim)
{
    int segments=a>40 || b>40?OVAL_MAX_SEGMENTS:a>9 || b>9?24:12;
    int first=batch_reserve(batch,segments+1,segments*3);
    SDL_Vertex *ring=batch->vertices+first;
    int *indices=batch->indices+batch->index_count-segments*3;
    const Point *unit=circle(segments);
    float ca=angle==0?1:cosf(angle),sa=angle==0?0:sinf(angle);
    ring[0]=(SDL_Vertex){{x,y},middle,{0,0}};
    for (int i=0;i<segments;++i) {
        float u=unit[i].x*a,v=unit[i].y*b;
        ring[i+1]=(SDL_Vertex){{x+u*ca-v*sa,y+u*sa+v*ca},rim,{0,0}};
        indices[i*3]=first; indices[i*3+1]=first+i+1; indices[i*3+2]=first+(i+1<segments?i+2:1);
    }
}

static void leaf_axes(GeometryBatch *batch,Point p,Point axis,Point cross,SDL_Color light,SDL_Color shade)
{
    Point vertices[]={{p.x-axis.x,p.y-axis.y},{p.x-cross.x,p.y+cross.y},
        {p.x+axis.x,p.y+axis.y},{p.x+cross.x,p.y-cross.y}};
    batch_poly(batch,vertices,(SDL_Color[]){shade,light,shade,light},4);
}

static void leaf(GeometryBatch *batch, Point p, float size, float angle, SDL_Color light, SDL_Color shade)
{
    float dx=cosf(angle)*size,dy=sinf(angle)*size;
    leaf_axes(batch,p,(Point){dx,dy},(Point){dy*.43f,dx*.43f},light,shade);
}

static void sparkle(GeometryBatch *batch,Point p,float size,SDL_Color c)
{
    leaf(batch,p,size*.74f,0,c,c);
    leaf(batch,p,size,TAU*.25f,c,c);
}

static void grass(GeometryBatch *batch, Point p, float size, unsigned seed, SDL_Color c)
{
    SDL_Color colors[]={mix(c,RGB(23,48,38),.5f),c,c,mix(c,RGB(202,185,101),.42f)};
    for (unsigned i=0;i<5;++i) {
        float bend=(noise(seed+i*3)-.5f)*29*size, height=(8+noise(seed+i*3+1)*20)*size;
        Point a={p.x+(float)i*1.9f*size-4*size,p.y}, b={a.x+bend*.35f,a.y-height*.66f};
        batch_poly(batch,(Point[]){a,{a.x+2.5f*size,a.y},b,{a.x+bend,a.y-height}},colors,4);
    }
}

static int arena_faces(int *indices,int rows,bool disk)
{
    int count=0;
    for (int j=0;j<rows-1;++j) for (int i=0;i<ARENA_SEGMENTS;++i) {
        int a=j*ARENA_SEGMENTS+i,b=j*ARENA_SEGMENTS+(i+1)%ARENA_SEGMENTS;
        if (!disk || j!=0) {
            indices[count++]=a; indices[count++]=b; indices[count++]=b+ARENA_SEGMENTS;
        }
        indices[count++]=a; indices[count++]=b+ARENA_SEGMENTS; indices[count++]=a+ARENA_SEGMENTS;
    }
    return count;
}

static void arena_border(SDL_Renderer *r,float radius,float half_width,SDL_Color rim,SDL_Color tint)
{
    enum { ROWS=4 };
    const Point *unit=circle(ARENA_SEGMENTS);
    const float offsets[]={-half_width-.036f,-half_width,half_width,half_width+.036f};
    SDL_Vertex mesh[ROWS*ARENA_SEGMENTS];
    int tris[(ROWS-1)*ARENA_SEGMENTS*6];
    for (int j=0;j<ROWS;++j) for (int i=0;i<ARENA_SEGMENTS;++i) {
        float d=radius+offsets[j];
        Point p=scene_project((Vec2){d*unit[i].x,d*unit[i].y},0);
        mesh[j*ARENA_SEGMENTS+i]=(SDL_Vertex){p,j==0 || j==ROWS-1?rim:tint,{0,0}};
    }
    int count=arena_faces(tris,ROWS,false);
    SDL_RenderGeometry(r,NULL,mesh,SDL_arraysize(mesh),tris,count);
}

static void border_draw(SDL_Renderer *r)
{
    arena_border(r,INNER_RADIUS,.029f,RGB(91,62,37),RGB(240,209,148));
    arena_border(r,ARENA_RADIUS,.052f,RGB(91,42,32),RGB(241,171,106));
}

static void arena_terrain(SDL_Renderer *r,bool outer)
{
    enum { MAX_ROWS=16 };
    int rows=outer?6:MAX_ROWS;
    const Point *unit=circle(ARENA_SEGMENTS);
    SDL_Vertex mesh[MAX_ROWS*ARENA_SEGMENTS];
    int tris[(MAX_ROWS-1)*ARENA_SEGMENTS*6];
    for (int j=0;j<rows;++j) for (int i=0;i<ARENA_SEGMENTS;++i) {
        float t=(float)j/(rows-1);
        float d=outer?INNER_RADIUS+(ARENA_RADIUS-INNER_RADIUS)*t:INNER_RADIUS*t;
        Vec2 pos={d*unit[i].x,d*unit[i].y};
        float u=.5f+pos.x/(2*ARENA_RADIUS),v=.5f+pos.y/(2*ARENA_RADIUS);
        float sun=1-sat(hypotf((u-.36f)*1.46f,(v-.34f)*1.28f));
        float grain=.5f+(noise((unsigned)(j*ARENA_SEGMENTS+i)+1190)-.5f)*sat(d/2.0f);
        float terrain=sat(.08f+.56f*sun+.17f*cosf(u*12+v*7)*sinf(v*19-u*3)+.18f*grain);
        SDL_Color c;
        if (outer) c=mix(mix(RGB(116,66,45),RGB(188,116,66),terrain),RGB(104,57,40),t*.32f);
        else c=mix(mix(RGB(78,72,50),RGB(175,153,103),terrain),RGB(83,101,62),t*.26f);
        mesh[j*ARENA_SEGMENTS+i]=(SDL_Vertex){scene_project(pos,0),c,{0,0}};
    }
    int count=arena_faces(tris,rows,!outer);
    SDL_RenderGeometry(r,NULL,mesh,rows*ARENA_SEGMENTS,tris,count);
}

static void floor_draw(GeometryBatch *batch)
{
    SDL_Renderer *r=batch->renderer;
    color(r,RGB(15,32,32));
    SDL_RenderClear(r);
    poly(r,(Point[]){{0,0},{VIEW_WIDTH,0},{VIEW_WIDTH,VIEW_HEIGHT},{0,VIEW_HEIGHT}},
        (SDL_Color[]){RGB(36,75,70),RGB(32,62,59),RGB(16,35,31),RGB(16,35,31)},4);
    oval(batch,460,178,703,287,-.05f,RGBA(113,150,102,137),RGBA(113,150,102,0));
    for (unsigned i=0;i<56;++i) {
        unsigned n=410+i*4;
        float x=noise(n)*VIEW_WIDTH,y=56+noise(n+1)*143,width=2+noise(n+2)*8;
        SDL_Color shade=RGBA(19,53,48,151);
        batch_poly(batch,(Point[]){{x-width,y},{x-width*.64f,-30},{x+width*.32f,-30},{x+width,y}},
            (SDL_Color[]){shade,shade,shade,shade},4);
    }
    for (unsigned i=0;i<560;++i) {
        unsigned n=i*7+8100;
        float x=noise(n)*VIEW_WIDTH,y=130+noise(n+1)*(VIEW_HEIGHT-130),s=.35f+noise(n+2);
        if (i%3==0) oval(batch,x,y,s*25,s*8,0,RGBA(83,119,70,87),RGBA(83,119,70,0));
        if (i%5==0) grass(batch,(Point){x,y},s*.73f,n,RGB(65,104,69));
        else leaf(batch,(Point){x,y},2.5f*s,noise(n+3)*TAU,RGBA(127,153,91,128),RGBA(52,94,65,134));
    }
    batch_flush(batch);
    arena_terrain(r,false);
    arena_terrain(r,true);
    for (unsigned i=0;i<1150;++i) {
        unsigned n=i*5+3600;
        float d=(ARENA_RADIUS-.14f)*sqrtf(noise(n)),theta=TAU*noise(n+1);
        Point p=scene_project((Vec2){d*cosf(theta),d*sinf(theta)},0);
        float s=noise(n+2);
        if (i%48==0 && d<INNER_RADIUS-1.60f)
            oval(batch,p.x,p.y,26+s*48,9+s*11,-.26f,RGBA(217,179,107,52),RGBA(217,179,107,0));
        else if ((i%61==0 && d<INNER_RADIUS-.50f) || (d>ARENA_RADIUS-.54f && i%5==0))
            grass(batch,p,.35f+s*.38f,n,RGB(95,110,66));
        else if (i%7==0) leaf(batch,p,1.8f+s*2.8f,s*TAU,RGBA(184,146,80,176),RGBA(106,80,50,158));
        else batch_line(batch,p,(Point){p.x+.5f+s*3.6f,p.y+s-.2f},i%2==0?RGBA(50,47,33,65):RGBA(218,185,122,68));
    }
    batch_flush(batch);
    border_draw(r);
}

SDL_Texture *scene_create_ground(SDL_Renderer *r)
{
    SDL_Texture *previous=SDL_GetRenderTarget(r);
    float sx,sy;
    SDL_RenderGetScale(r,&sx,&sy);
    SDL_Texture *ground=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,FRAME_WIDTH,FRAME_HEIGHT);
    if (!ground) return NULL;
    if (SDL_SetRenderTarget(r,ground)!=0) { SDL_DestroyTexture(ground); return NULL; }
    SDL_RenderSetScale(r,(float)FRAME_WIDTH/VIEW_WIDTH,(float)FRAME_HEIGHT/VIEW_HEIGHT);
    GeometryBatch batch;
    batch_begin(&batch,r);
    floor_draw(&batch);
    SDL_SetRenderTarget(r,previous);
    SDL_RenderSetScale(r,sx,sy);
    return ground;
}

static const Point crown_centers[]={{-29,-91},{25,-91},{-9,-118},{27,-112},{-36,-112},{5,-139},{-20,-131}};

typedef struct { Point offset,axis,cross; } TreeLeaf;
typedef struct {
    Point center,radii;
    SDL_Color middle,rim;
    TreeLeaf leaves[11];
} TreeCrown;
typedef struct {
    unsigned seed;
    float size,wind_phase;
    TreeCrown crowns[SDL_arraysize(crown_centers)];
} TreeShape;

/* All offsets are relative: a repositioned tree reuses the same shape. No
   renderer, screen position or animation state survives in these entries. */
static const TreeShape *tree_shape(unsigned seed,float s)
{
    static TreeShape cache[16]; /* 11 scenery trees plus at most 4 obstacles. */
    static unsigned used,next;
    for (unsigned i=0;i<used;++i)
        if (cache[i].seed==seed && cache[i].size==s) return &cache[i];
    TreeShape *shape=&cache[next];
    next=(next+1)%SDL_arraysize(cache);
    if (used<SDL_arraysize(cache)) ++used;
    shape->seed=seed; shape->size=s; shape->wind_phase=noise(seed)*TAU;
    for (unsigned i=0;i<SDL_arraysize(shape->crowns);++i) {
        TreeCrown *c=&shape->crowns[i];
        c->center=(Point){crown_centers[i].x*s,crown_centers[i].y*s};
        c->radii=(Point){(31+noise(seed+i)*15)*s,(22+noise(seed+i+70)*10)*s};
        c->middle=mix(RGB(62,99,66),RGB(153,163,81),i*.119f);
        c->rim=mix(RGB(27,54,47),RGB(66,105,64),i*.142f);
        for (unsigned j=0;j<SDL_arraysize(c->leaves);++j) {
            TreeLeaf *l=&c->leaves[j];
            unsigned k=seed+101*i+7*j;
            float size=(3+noise(k+2)*5)*s,angle=noise(k+3)*TAU;
            l->offset=(Point){(noise(k)-.5f)*45*s,(noise(k+1)-.5f)*25*s};
            l->axis=(Point){cosf(angle)*size,sinf(angle)*size};
            l->cross=(Point){l->axis.y*.43f,l->axis.x*.43f};
        }
    }
    return shape;
}

static void tree(GeometryBatch *batch,Point p,float s,unsigned seed,float time)
{
    float x=p.x,y=p.y;
    oval(batch,x+30*s,y+7*s,85*s,31*s,.23f,RGBA(23,27,22,137),RGBA(23,27,22,0));
    oval(batch,x+5*s,y+3*s,30*s,11*s,0,RGBA(28,29,22,155),RGBA(28,29,22,0));
    Point trunk[]={{x-16*s,y+3*s},{x-7*s,y-19*s},{x-9*s,y-88*s},{x+4*s,y-105*s},
        {x+9*s,y-58*s},{x+13*s,y-13*s},{x+23*s,y+4*s},{x+1*s,y+1*s}};
    batch_poly(batch,trunk,(SDL_Color[]){RGB(76,55,44),RGB(113,81,53),RGB(130,92,57),RGB(94,72,51),
        RGB(52,43,37),RGB(50,40,34),RGB(49,42,32),RGB(78,57,42)},8);
    batch_flush(batch);
    for (unsigned i=0;i<8;++i) {
        float f=noise(seed+8*i+3), h=8+noise(seed+8*i+5)*50;
        line(batch->renderer,(Point){x+(f-.65f)*15*s,y-5*s},(Point){x+(f-.6f)*12*s,y-h*s},RGBA(32,29,29,105));
    }
    const TreeShape *shape=tree_shape(seed,s);
    float wind=time*1.6f+shape->wind_phase;
    for (unsigned i=0;i<SDL_arraysize(shape->crowns);++i) {
        const TreeCrown *c=&shape->crowns[i];
        /* Wind moves the canopy but leaves the tree base and collision point fixed. */
        float sway=sinf(wind+crown_centers[i].y*.013f)*(2.3f+i*.16f)*s;
        float xx=x+c->center.x+sway, yy=y+c->center.y;
        oval(batch,xx,yy,c->radii.x,c->radii.y,-.11f,c->middle,c->rim);
        for (unsigned j=0;j<SDL_arraysize(c->leaves);++j) {
            const TreeLeaf *l=&c->leaves[j];
            Point q={xx+l->offset.x,yy+l->offset.y};
            leaf_axes(batch,q,l->axis,l->cross,RGBA(193,189,99,103),RGBA(81,114,63,66));
        }
    }
    grass(batch,(Point){x-20*s,y+4*s},s*.58f,seed,RGB(102,133,62));
    grass(batch,(Point){x+20*s,y+8*s},s*.69f,seed+501,RGB(98,133,72));
}

static void rock(GeometryBatch *batch,Point p,float s,unsigned seed)
{
    float x=p.x,y=p.y;
    oval(batch,x+9*s,y+5*s,43*s,15*s,.08f,RGBA(26,29,27,152),RGBA(26,29,27,0));
    Point a={x-29*s,y-4*s},b={x-20*s,y-30*s},c={x-2*s,y-40*s},d={x+20*s,y-32*s};
    Point e={x+30*s,y-10*s},f={x+18*s,y+8*s},h={x-12*s,y+9*s},top={x+7*s,y-16*s};
    batch_poly(batch,(Point[]){a,b,c,d,top},(SDL_Color[]){RGB(109,126,110),RGB(168,183,147),RGB(184,186,151),RGB(132,151,130),RGB(121,140,126)},5);
    batch_poly(batch,(Point[]){d,e,f,top},(SDL_Color[]){RGB(119,143,124),RGB(78,99,91),RGB(58,75,70),RGB(106,123,110)},4);
    batch_poly(batch,(Point[]){a,top,f,h},(SDL_Color[]){RGB(120,137,113),RGB(141,150,121),RGB(70,91,79),RGB(93,112,91)},4);
    for (unsigned i=0;i<19;++i) {
        unsigned n=seed+i*5;
        float xx=x+(noise(n)-.5f)*36*s,yy=y-(9+noise(n+1)*18)*s;
        leaf(batch,(Point){xx,yy},(1+noise(n+2)*2.7f)*s,.3f,RGBA(144,168,100,167),RGBA(97,111,84,147));
    }
    grass(batch,(Point){x+25*s,y+7*s},.76f*s,seed,RGB(113,135,70));
}

static void stone_chip(GeometryBatch *batch,Point p,float size,float angle,SDL_Color light,SDL_Color shade)
{
    float x=cosf(angle)*size,y=sinf(angle)*size;
    batch_poly(batch,(Point[]){{p.x-x*.82f,p.y-y*.82f},{p.x+y*.70f,p.y-x*.70f},
        {p.x+x,p.y+y},{p.x+x*.30f-y*.55f,p.y+y*.30f+x*.55f}},
        (SDL_Color[]){shade,light,light,shade},4);
}

static void broken_ground(GeometryBatch *batch,const Obstacle *o,unsigned seed)
{
    Point p=scene_project(o->pos,0);
    oval(batch,p.x,p.y,18+13*o->radius,8+4*o->radius,-.09f,RGBA(47,40,30,134),RGBA(47,40,30,0));
    for (unsigned i=0;i<5;++i) {
        float a=noise(seed+i*3)*TAU,d=(.17f+.53f*noise(seed+i*3+1))*o->radius;
        Point q=scene_project((Vec2){o->pos.x+d*cosf(a),o->pos.y+d*sinf(a)},0);
        float s=3+4*noise(seed+i*3+2);
        if (o->tree) leaf(batch,q,s,a,RGB(167,122,72),RGB(89,65,43));
        else stone_chip(batch,q,s,a,RGB(143,147,126),RGB(73,85,78));
    }
}

static void food_draw(GeometryBatch *batch,const Game *g,int index,float time)
{
    const Food *food=&g->food[index];
    Point p=scene_project(food->pos,0);
    if (!food->ripe) {
        oval(batch,p.x,p.y,13,6,0,RGBA(62,59,39,174),RGBA(62,59,39,0));
        grass(batch,p,.43f,374u+(unsigned)index,RGB(119,136,73));
        return;
    }
    oval(batch,p.x,p.y,29,17,0,RGBA(253,218,120,155),RGBA(255,219,113,0));
    oval(batch,p.x+3,p.y+5,15,6,0,RGBA(54,40,34,156),RGBA(54,40,34,0));
    float y=p.y-8-sinf(time*3+index*1.7f)*1.9f;
    if (index>=FOOD_COUNT) {
        int slot=index-FOOD_COUNT;
        float t=sat((g->time-g->fruit_dropped_at[slot])/.28f);
        Point branch=scene_project(g->obstacles[slot].pos,0);
        p.x+=(branch.x-p.x)*(1-t);
        y+=(branch.y-90*.65f-y)*(1-t*t);
    }
    if (food->kind==BERRY) {
        for (int i=0;i<4;++i) {
            float x=p.x+(i%2==0?-5:4),yy=y-6+i*3.2f;
            oval(batch,x,yy,6.6f,6.0f,-.12f,RGB(245,127,119),RGB(135,42,62));
            oval(batch,x-1.3f,yy-2.1f,2,1.5f,0,RGBA(255,217,164,221),RGBA(255,217,164,0));
        }
    } else if (food->kind==APPLE) {
        oval(batch,p.x,y,11,10,.10f,RGB(255,166,88),RGB(181,50,44));
        oval(batch,p.x-4,y-4,3.3f,2.5f,0,RGBA(255,226,167,235),RGBA(255,226,167,0));
    } else {
        oval(batch,p.x,y+2,8,10,.30f,RGB(242,184,103),RGB(140,76,43));
        oval(batch,p.x,y-5,9,4,.13f,RGB(169,158,87),RGB(89,78,44));
        batch_flush(batch);
        for (int i=-2;i<=2;++i) line(batch->renderer,(Point){p.x+i*3,y-6},(Point){p.x+i*3+1,y-4},RGBA(216,174,111,157));
    }
    batch_line(batch,(Point){p.x,y-6},(Point){p.x+1,y-14},RGB(90,62,37));
    leaf(batch,(Point){p.x+5,y-13},6,-.43f,RGB(173,209,98),RGB(75,125,56));
}

static void stroke(SDL_Renderer *r,Point a,Point b,float width,SDL_Color c)
{
    float dx=b.x-a.x,dy=b.y-a.y,length=hypotf(dx,dy);
    if (length<=.01f) return;
    float nx=-dy*width/(2*length),ny=dx*width/(2*length);
    shape(r,(Point[]){{a.x+nx,a.y+ny},{b.x+nx,b.y+ny},{b.x-nx,b.y-ny},{a.x-nx,a.y-ny}},4,c);
}

/* Low rosettes are passable cover, not solid trees. The entire patch is drawn
   in the ground pass, before charge lanes, melee arcs, food and either boar. */
static void bush_draw(GeometryBatch *batch,const Game *g,int index,float time)
{
    Vec2 pos=g->bushes[index];
    bool inside=g->phase==GAME_RUNNING && g->bush_index==index;
    bool exposed=inside && game_bush_exposed(g),hidden=inside && game_player_hidden(g);
    bool spent=g->bush_cooldown>0;
    SDL_Color tip=spent?RGB(146,148,106):RGB(177,222,156);
    SDL_Color base=spent?RGB(75,92,72):RGB(50,100,77);
    Point center=scene_project(pos,0);
    oval(batch,center.x,center.y+2,BUSH_RADIUS*(48+1.45f*pos.y),BUSH_RADIUS*40,0,
        RGBA(37,72,52,205),RGBA(37,72,52,8));
    for (int i=0;i<8;++i) {
        float a=i*TAU/8+.25f*index, radius=i%2?.28f:.40f;
        Point stem=scene_project((Vec2){pos.x+radius*cosf(a),pos.y+radius*sinf(a)},.03f);
        float sway=sinf(time*(hidden?4:1.8f)+i)*.066f;
        for (int j=-1;j<=1;++j) {
            float angle=-TAU*.25f+j*.76f+.28f*cosf(a)+sway;
            float size=j?6.5f:8;
            Point p={stem.x+size*cosf(angle),stem.y+size*sinf(angle)};
            leaf(batch,p,size,angle,tip,base);
        }
    }
    SDL_Color rim=exposed?RGBA(255,151,106,220):hidden?RGBA(174,247,187,238):
        spent?RGBA(157,151,116,128):RGBA(162,209,142,180);
    ground_ring(batch,pos,BUSH_RADIUS,.045f,rim,true,.14f);
}

static void terrain_marker(GeometryBatch *batch,const Pig *pig,float radius,float time)
{
    if (pig->counter_window<=0) return;
    float left=sat(pig->counter_window/TERRAIN_OPENING_TIME);
    ground_ring(batch,pig->pos,radius+.24f,.072f,RGBA(124,250,215,(Uint8)(112+114*left)),true,time*1.9f);
}

static void combo_marker(GeometryBatch *batch,const Game *g,float time)
{
    /* Opening taps have their own measured contact effects. The orbit tracks
       only the king's independent, rhythm-based combo. */
    if (!g->ascended || !g->combo_count || g->combo_notice<=0) return;
    unsigned count=SDL_min(g->combo_count,5u);
    float fade=sat(g->combo_notice/(.48f*COMBO_NOTICE_TIME)),radius=game_boss_radius(g)+.51f;
    SDL_Color tint=RGBA(255,211,109,(Uint8)(218*fade));
    for (unsigned i=0;i<count;++i) {
        float a=time*2.5f+TAU*i/count;
        Point p=scene_project((Vec2){g->boss.pos.x+radius*cosf(a),g->boss.pos.y+radius*sinf(a)},.06f);
        leaf(batch,p,4.2f+count*.50f,a,tint,tint);
    }
}

static void trail_segment(GeometryBatch *batch,TrailPoint a,TrailPoint b)
{
    Point p=scene_project(a.pos,.06f),q=scene_project(b.pos,.06f);
    float dx=q.x-p.x,dy=q.y-p.y,length=hypotf(dx,dy);
    if (length<.6f) return;
    float x=-dy/length,y=dx/length,ap=sat(a.remaining/KING_TRAIL_TIME),aq=sat(b.remaining/KING_TRAIL_TIME);
    for (int edge=0;edge<2;++edge) {
        float wp=(edge?3.4f:13.5f)*ap,wq=(edge?3.4f:13.5f)*aq;
        SDL_Color c=edge?RGB(255,240,165):RGB(251,156,55),d=c;
        c.a=(Uint8)((edge?218:110)*ap);
        d.a=(Uint8)((edge?218:110)*aq);
        batch_poly(batch,(Point[]){{p.x+x*wp,p.y+y*wp},{q.x+x*wq,q.y+y*wq},
            {q.x-x*wq,q.y-y*wq},{p.x-x*wp,p.y-y*wp}},(SDL_Color[]){c,d,d,c},4);
    }
}

static void king_trail(GeometryBatch *batch,const Game *g,const SceneEffects *fx)
{
    unsigned count=SDL_min(fx->next_trail,KING_TRAIL_CAP);
    if (!count) return;
    for (unsigned i=fx->next_trail-count+1;i<fx->next_trail;++i) {
        TrailPoint a=fx->trail[(i-1)%KING_TRAIL_CAP],b=fx->trail[i%KING_TRAIL_CAP];
        if (!b.starts && a.remaining>0 && b.remaining>0) trail_segment(batch,a,b);
    }
    TrailPoint tail=fx->trail[(fx->next_trail-1)%KING_TRAIL_CAP];
    if (fx->trailing && tail.remaining>0) trail_segment(batch,tail,(TrailPoint){g->player.pos,KING_TRAIL_TIME,false});
}

static void king_halo(GeometryBatch *batch,const Game *g,const SceneEffects *fx,float time,float victory)
{
    if (!g->ascended) return;
    Vec2 pos=g->player.pos;
    Point p=scene_project(pos,0);
    float radius=game_player_radius(g),wave=.5f+.5f*sinf(time*7);
    float extent=radius*1.34f+.06f*wave;
    oval(batch,p.x,p.y,extent*(52+pos.y*1.45f),extent*44,0,
        RGBA(255,174,48,(Uint8)(120+46*wave)),RGBA(255,194,72,0));
    ground_ring(batch,pos,extent,.085f,RGBA(255,210,103,227),false,0);
    ground_ring(batch,pos,extent+.20f,.060f,RGBA(255,239,154,218),true,-time*1.9f);
    if (fx->ascension_remaining>0 && victory<0) {
        float life=sat(fx->ascension_remaining/ASCENSION_EFFECT_TIME);
        ground_ring(batch,fx->ascension_pos,extent+.12f+3.0f*(1-life),.10f+.12f*life,
            RGBA(255,201,80,(Uint8)(230*life)),false,0);
        ground_ring(batch,fx->ascension_pos,extent+.07f+1.65f*(1-life),.082f,
            RGBA(255,249,191,(Uint8)(246*life)),true,time*4);
    }
    if (victory>=0 && victory<SCENE_VICTORY_TIME) {
        float age=victory/SCENE_VICTORY_TIME,fade=sat(2.7f*(1-age));
        ground_ring(batch,pos,extent+.13f+age*2.95f,.065f+.08f*fade,
            RGBA(255,235,146,(Uint8)(232*fade)),false,0);
    }
}

static float melee_progress(const Game *g)
{
    return sat(1-g->boss_timer/(g->boss_melee_swing==2?BOSS_MELEE_REPEAT_TIME:BOSS_MELEE_WINDUP_TIME));
}

/* The curved rim marks reach for the player's centre, not the rival's tusk tip.
 * The sector is locked to the same heading and half angle as the contact test. */
static void melee_fan(SDL_Renderer *r,const Game *g)
{
    float reach=game_boss_melee_reach(g),heading=atan2f(g->boss.face.y,g->boss.face.x);
    float t=melee_progress(g);
    bool second=g->boss_melee_swing==2;
    Point root=scene_project(g->boss.pos,0),prev=root;
    SDL_Color fill=second?RGBA(246,125,58,130):RGBA(246,166,56,100);
    SDL_Color rim=RGB(255,223,142);
    for (int i=0;i<=12;++i) {
        float a=heading+BOSS_MELEE_HALF_ANGLE*(i/6.0f-1);
        Point tip=scene_project((Vec2){g->boss.pos.x+reach*cosf(a),g->boss.pos.y+reach*sinf(a)},0);
        if (i>0) {
            shape(r,(Point[]){root,prev,tip},3,fill);
            stroke(r,prev,tip,2+2*t,rim);
            if (second) {
                Point p={root.x+.89f*(prev.x-root.x),root.y+.89f*(prev.y-root.y)};
                Point q={root.x+.89f*(tip.x-root.x),root.y+.89f*(tip.y-root.y)};
                stroke(r,p,q,1.5f,rim);
            }
        }
        if (i==0 || i==12) stroke(r,root,tip,2,rim);
        prev=tip;
    }
}

static void telegraph(SDL_Renderer *r,const Game *g)
{
    if (g->boss_mode==BOSS_MELEE_WINDUP) { melee_fan(r,g); return; }
    float reach=game_charge_reach(g);
    if (reach<=0) return;
    Vec2 v=g->boss.face,p=g->boss.pos;
    bool locked=g->boss_mode==BOSS_DASH || g->boss_timer<=game_aim_lock(g);
    bool lethal=game_charge_lethal(g);
    float radius=game_boss_radius(g)+CHARGE_GRAZE;
    Vec2 e={p.x+v.x*reach,p.y+v.y*reach},n={-v.y*radius,v.x*radius};
    Uint8 alpha=lethal?166:locked?114:(Uint8)(77+81*sat(1-g->boss_timer/AIM_TIME));
    Point strip[]={scene_project((Vec2){p.x+n.x,p.y+n.y},0),scene_project((Vec2){e.x+n.x,e.y+n.y},0),
        scene_project((Vec2){e.x-n.x,e.y-n.y},0),scene_project((Vec2){p.x-n.x,p.y-n.y},0)};
    SDL_Color start=lethal?RGBA(226,55,42,alpha):RGBA(215,86,46,alpha), end=RGBA(211,83,51,39);
    SDL_Color edge=lethal?RGBA(255,121,96,228):RGBA(255,188,121,alpha);
    poly(r,strip,(SDL_Color[]){start,end,end,start},4);
    stroke(r,strip[0],strip[1],locked?3.0f:1.6f,edge);
    stroke(r,strip[3],strip[2],locked?3.0f:1.6f,edge);
    for (float t=.6f;t<reach-.2f;t+=.65f) {
        Vec2 q={p.x+v.x*t,p.y+v.y*t};
        Point tip=scene_project((Vec2){q.x+v.x*.30f,q.y+v.y*.30f},0);
        stroke(r,scene_project((Vec2){q.x+n.x*.57f,q.y+n.y*.57f},0),tip,2.0f,RGBA(255,218,165,181));
        stroke(r,scene_project((Vec2){q.x-n.x*.57f,q.y-n.y*.57f},0),tip,2.0f,RGBA(255,218,165,181));
        if (g->boss_returning) {
            /* A smaller nested chevron denotes the second charge, without
             * changing the warning colour, its edges, or the locked direction. */
            Point inner=scene_project((Vec2){q.x+v.x*.12f,q.y+v.y*.12f},0);
            for (int side=-1;side<=1;side+=2)
                stroke(r,scene_project((Vec2){q.x-v.x*.05f+side*n.x*.29f,
                    q.y-v.y*.05f+side*n.y*.29f},0),inner,1.8f,RGBA(255,225,178,191));
        }
    }
}

/* All scrape marks stay within a hoof-length of the boar; only the charge
 * telegraph should read as a threat extending along the ground. */
static Point hoof_ground(Vec2 origin,Vec2 face,float forward,float across,float h)
{
    return scene_project((Vec2){origin.x+face.x*forward-face.y*across,
        origin.y+face.y*forward+face.x*across},h);
}

static void rival_footwork(GeometryBatch *batch,const Game *g,BoarPose *pose)
{
    bool paw=g->boss_mode==BOSS_CHALLENGE;
    if (!paw && g->boss_mode!=BOSS_PIVOT) return;
    float t=sat(1-g->boss_timer/(paw?BOSS_CHALLENGE_TIME:BOSS_PIVOT_TIME));
    float cycle=paw?fmodf(2*t,1.0f):t;
    Vec2 face=pose->facing,pos=g->boss.pos;
    float r=game_boss_radius(g),near_side=face.x>=0?1:-1;
    if (paw) {
        pose->stride=cycle*TAU;
        pose->effort=0; /* Only the near forehoof paws; the others bear the weight. */
        pose->brake=0;
        pose->lean=.52f+.52f*(1-cosf(pose->stride));
    } else {
        pose->brake=fmaxf(pose->brake,1-.55f*t);
        pose->lean=.30f+.70f*t;
    }
    /* The hoof drags on the second half of each paw stroke. The pivot
     * instead kicks up two continuous skid marks as the hocks settle. */
    float slide=paw?sat(2*cycle-1):t;
    if (slide<=0) return;
    for (int i=0;i<(paw?1:2);++i) {
        float side=(i?-near_side:near_side),across=side*(paw?.57f:.64f)*r;
        float start=(paw?.82f:-.28f)*r,length=(paw?1.10f:1.55f)*r*slide;
        Point a=hoof_ground(pos,face,start,across,0);
        Point b=hoof_ground(pos,face,start-length,across+side*.22f*r*slide,0);
        float angle=atan2f(b.y-a.y,b.x-a.x),extent=hypotf(b.x-a.x,b.y-a.y)*.50f;
        oval(batch,(a.x+b.x)*.50f,(a.y+b.y)*.50f,extent,2.8f,angle,RGBA(70,47,34,204),RGBA(84,57,38,0));
        for (unsigned j=0;j<4;++j) {
            float f=(j+1)*.25f,off=side*(.18f+.42f*f)*r*slide;
            Point p=hoof_ground(pos,face,start-length*(.68f+.54f*f),across+off,.16f*slide*(1-f));
            float size=(4+6*f)*sinf(slide*TAU*.5f);
            oval(batch,p.x,p.y,size,size*.62f,angle,RGBA(226,189,137,145),RGBA(204,165,115,0));
        }
    }
}

static void pig_draw(GeometryBatch *batch,const Game *g,bool boss,SceneLanguage language,BoarPose pose,float time)
{
    SDL_Renderer *r=batch->renderer;
    const Pig *pig=boss?&g->boss:&g->player;
    bool king=!boss && g->ascended;
    Point p=scene_project(pig->pos,0);
    float radius=boss?game_boss_radius(g):game_player_radius(g);
    float rx=radius*(48+1.45f*pig->pos.y),ry=radius*40;
    float heading=atan2f(pose.facing.y*.7f,pose.facing.x);
    oval(batch,p.x+rx*.34f,p.y+ry*.24f,rx*1.72f,ry*.93f,.15f,RGBA(29,27,25,121),RGBA(29,27,25,0));
    oval(batch,p.x,p.y,rx*1.45f,ry*.70f,heading,RGBA(29,25,23,173),RGBA(29,25,23,0));
    if (boss && g->phase==GAME_RUNNING) rival_footwork(batch,g,&pose);
    /* Preserve the role shapes while matching the HUD's outer-ring warning. */
    bool outer=!king && g->phase==GAME_RUNNING && game_in_outer_ring(pig->pos);
    bool critical=!boss && !king && g->phase==GAME_RUNNING && pig->energy<DASH_COST;
    SDL_Color accent=king?RGB(255,226,124):outer || critical?RGB(255,124,101):
        boss?RGBA(224,143,105,205):RGBA(245,188,99,220);
    const Point *unit=circle(32);
    Point outline[33];
    for (int i=0;i<33;++i)
        outline[i]=scene_project((Vec2){pig->pos.x+radius*unit[i].x,pig->pos.y+radius*unit[i].y},0);
    batch_flush(batch);
    for (int i=0;i<32;++i) {
        if (boss && i%4==3) continue;
        line(r,outline[i],outline[i+1],accent);
    }
    if ((boss && g->boss_mode==BOSS_AIM) || (boss && g->boss_mode==BOSS_EAT) || (!boss && g->eat_slot>=0))
        pose.lean=fmaxf(pose.lean,boss && g->boss_mode==BOSS_AIM?.52f:.83f);
    if (boss && g->boss_mode==BOSS_MELEE_WINDUP) {
        /* Plant the forefeet, lower the tusks, then snap the head up. */
        float t=melee_progress(g);
        pose.facing=g->boss.face;
        pose.brake=1;
        pose.effort=0;
        pose.lean=t<.78f ? .6f+1.6f*t : 1.85f-8*(t-.78f);
    }
    boar_draw(r,g,boss,pose);
    if (boss && g->phase==GAME_RUNNING && g->boss_rage_left>0) {
        /* Steam rises over the shoulders, not along the ground charge lane. */
        Point shoulder=hoof_ground(pig->pos,pose.facing,-.25f*radius,0,1.85f*radius);
        for (int i=0;i<3;++i) {
            float t=fmodf(time*1.45f+i/3.0f,1),w=3+3*t;
            float x=shoulder.x+(i-1)*7+2*sinf(TAU*t), y=shoulder.y-15*t;
            oval(batch,x,y,w,.82f*w,0,RGBA(255,237,207,(Uint8)(220*(1-t))),RGBA(255,211,173,0));
        }
    }
    Point a={p.x,p.y+ry+4};
    if (boss) shape(r,(Point[]){{a.x,a.y-3},{a.x+4,a.y},{a.x,a.y+3},{a.x-4,a.y}},4,accent);
    else shape(r,(Point[]){{a.x-6,a.y+3},{a.x+6,a.y+3},{a.x,a.y-3}},3,RGBA(255,238,183,232));
    if (king) {
        Point cap={p.x,p.y-87*radius-8+2*sinf(time*5)};
        oval(batch,cap.x,cap.y,18,13,0,RGBA(255,193,71,130),RGBA(255,222,136,0));
        SDL_Color gold=RGB(255,190,65),ivory=RGB(255,247,193);
        batch_poly(batch,(Point[]){{cap.x-10,cap.y},{cap.x+10,cap.y},{cap.x+8,cap.y+5},{cap.x-8,cap.y+5}},
            (SDL_Color[]){ivory,ivory,gold,gold},4);
        for (int i=-1;i<=1;++i) {
            float x=cap.x+6*i;
            batch_poly(batch,(Point[]){{x-4,cap.y},{x+3*i,cap.y-(i==0?9:6)},{x+4,cap.y}},
                (SDL_Color[]){gold,ivory,gold},3);
        }
    }
    if (g->phase==GAME_RUNNING && pig->stun>0) {
        float life=sat(pig->stun/.15f);
        for (int i=0;i<3;++i) {
            float spin=time*10+TAU*i/3;
            Point q={p.x+(11+30*radius)*cosf(spin),p.y-78*radius-5+5*sinf(spin)};
            sparkle(batch,q,4.8f+sinf(spin)*1.2f,RGBA(255,234,160,(Uint8)(244*life)));
        }
    }
    batch_flush(batch);
    int x=(int)p.x,y=(int)(p.y-101*radius-24);
    bool zh=language==SCENE_ZH;
    if (boss && g->boss_mode==BOSS_AIM) {
        bool locked=g->boss_timer<=game_aim_lock(g);
        const char *label=locked?(zh?"已锁定！侧闪":"LOCKED! DODGE"):(zh?"要冲了！":"CHARGE!");
        ui_marker(r,x,y,label,locked?RGB(255,197,113):RGB(255,157,107),1-g->boss_timer/AIM_TIME);
    } else if (boss && g->boss_mode==BOSS_MELEE_WINDUP) {
        const char *label=g->boss_melee_swing==2?(zh?"第二顶！":"TUSK 2/2!"):(zh?"近身顶击！":"TUSK 1/2!");
        ui_marker(r,x,y,label,RGB(255,216,127),melee_progress(g));
    } else if (pig->impact.time<=0) {
        if (boss && g->boss_mode==BOSS_EAT) ui_marker(r,x,y,zh?"大野猪在吃":"RIVAL EATING",RGB(242,189,109),g->boss_eat_progress);
        if (!boss && g->eat_slot>=0) ui_marker(r,x,y,zh?"进食中":"EATING",RGB(177,225,136),g->eat_progress);
    }
}

static void debris_draw(GeometryBatch *batch,const Debris *d)
{
    Point p=scene_project(d->pos,d->height),contact=scene_project(d->pos,0);
    float life=sat(d->remaining/d->lifetime),s=d->size;
    if (d->kind==DUST) {
        float extent=s*(3.15f-2.25f*life);
        oval(batch,p.x,p.y,extent,extent*.65f,-.18f,RGBA(220,185,133,(Uint8)(77*life)),RGBA(220,185,133,0));
    } else if (d->kind==GOLD) {
        sparkle(batch,p,s*(.65f+.35f*life),RGBA(255,237,148,(Uint8)(255*life)));
    } else {
        oval(batch,contact.x,contact.y,s*1.19f,s*.52f,0,RGBA(30,25,23,(Uint8)(90*life)),RGBA(30,25,23,0));
        Uint8 alpha=(Uint8)(255*life);
        float spin=d->remaining*15;
        if (d->kind==STONE) stone_chip(batch,p,s,spin,RGBA(196,204,184,alpha),RGBA(85,101,101,alpha));
        else if (d->kind==WOOD) leaf(batch,p,s*1.4f,spin,RGBA(224,160,92,alpha),RGBA(114,71,44,alpha));
        else {
            SDL_Color c=d->kind==LEAF?RGBA(168,183,90,alpha):RGBA(164,117,77,alpha);
            leaf(batch,p,s,spin,c,mix(c,RGBA(80,58,46,alpha),.54f));
        }
    }
}

static void ripple_draw(GeometryBatch *batch,const ImpactRipple *wave)
{
    float life=sat(wave->remaining/wave->lifetime),age=1-life;
    if (wave->opening_hit) {
        unsigned n=wave->opening_hit;
        bool peak=n==OPENING_HIT_LIMIT;
        SDL_Color tint=n<5 ? RGB(141,227,200) : peak ? RGB(255,227,147) : RGB(239,178,122);
        tint.a=(Uint8)(197*life);
        float radius=.26f+age*(.53f+.06f*n);
        ground_ring(batch,wave->pos,radius,peak?.09f:.056f,tint,true,age*.55f);
        if (n==5 || peak) {
            tint.a=(Uint8)(139*life);
            ground_ring(batch,wave->pos,.21f+.66f*radius,.047f,tint,false,0);
        }
        return;
    }
    if (wave->kind==IMPACT_GRAZE) {
        batch_flush(batch);
        Vec2 d=wave->direction;
        for (int i=-1;i<=1;++i) {
            float width=.18f+.28f*age+.10f*(i==0);
            Vec2 p={wave->pos.x+d.x*i*.11f,wave->pos.y+d.y*i*.11f};
            Point a=scene_project((Vec2){p.x-d.y*width,p.y+d.x*width},.20f);
            Point b=scene_project((Vec2){p.x+d.y*width,p.y-d.x*width},.20f);
            stroke(batch->renderer,a,b,i==0?3.0f:1.5f,RGBA(255,224,153,(Uint8)(237*life)));
        }
        return;
    }
    bool divine=wave->kind==IMPACT_DIVINE;
    if (wave->kind==IMPACT_BREAK) {
        Uint8 alpha=(Uint8)(230*life);
        SDL_Color tone=wave->tree?RGBA(242,176,92,alpha):RGBA(201,227,221,alpha);
        ground_ring(batch,wave->pos,.45f+2.10f*age,.10f,tone,true,-age*.8f);
        tone.a=(Uint8)(128*life);
        ground_ring(batch,wave->pos,.39f+1.41f*age,.065f,tone,false,0);
        return;
    }
    SDL_Color tone=wave->kind==IMPACT_COUNTER?RGB(140,237,197):divine?RGB(255,224,118):RGB(255,207,139);
    if (wave->combo) {
        unsigned tier=SDL_min(wave->combo,5u);
        bool finisher=divine && wave->combo%3==0;
        if (wave->kind==IMPACT_MELEE) tone=RGB(255,177,100);
        else if (!divine) tone=mix(RGB(201,158,255),RGB(255,159,205),(tier-1)*.24f);
        tone.a=(Uint8)((122+16*tier)*life);
        float radius=.34f+age*(.87f+.22f*tier+finisher*.86f);
        ground_ring(batch,wave->pos,radius,.044f+.013f*tier,tone,true,(wave->combo%2?1:-1)*age*2);
        if (tier>=3) ground_ring(batch,wave->pos,radius*.70f,.052f,tone,false,0);
        if (life>.30f) {
            Vec2 v=wave->direction;
            for (unsigned i=0;i<tier;++i) {
                float off=(i-(tier-1)*.5f)*(.13f+.25f*age);
                Point p=scene_project((Vec2){wave->pos.x-v.y*off,wave->pos.y+v.x*off},.26f+.45f*age);
                float tilt=atan2f(v.y*.75f,v.x)+(wave->combo%2?.55f:-.55f);
                leaf(batch,p,5+2.0f*tier+(finisher?5:0),tilt,tone,mix(tone,RGBA(255,247,216,tone.a),.62f));
            }
        }
        return;
    }
    tone.a=(Uint8)(217*life);
    float radius=.37f+age*(.87f+.49f*wave->energy),width=.057f+.028f*wave->energy;
    ground_ring(batch,wave->pos,radius,width,tone,false,0);
    if (divine) ground_ring(batch,wave->pos,radius*.72f,width*.59f,tone,true,age*2);
    if ((wave->kind==IMPACT_HIT || wave->kind==IMPACT_COUNTER || divine) && life>.45f) {
        tone.a=(Uint8)(230*sat((life-.45f)/.55f));
        const Point *unit=circle(32);
        for (int i=0;i<32;i+=4) {
            float dx=unit[i].x,dy=unit[i].y,h=.25f+(i%3)*.09f;
            float inner=.14f+.68f*age,outer=inner+.21f+.06f*wave->energy;
            Point a=scene_project((Vec2){wave->pos.x+inner*dx,wave->pos.y+inner*dy},h);
            Point b=scene_project((Vec2){wave->pos.x+outer*dx,wave->pos.y+outer*dy},h+.11f);
            leaf(batch,(Point){(a.x+b.x)*.5f,(a.y+b.y)*.5f},hypotf(b.x-a.x,b.y-a.y)*.5f,
                atan2f(b.y-a.y,b.x-a.x),tone,tone);
        }
    }
}

/* Pin the bright contact to the strike, not to the camera. Only the opening's
   tenth hit gets the ivory star; its long tail is the quieter ground ring. */
static void opening_contact(GeometryBatch *batch,const ImpactRipple *wave)
{
    if (!wave->opening_hit || wave->remaining<=0) return;
    float age=wave->lifetime-wave->remaining;
    bool peak=wave->opening_hit==OPENING_HIT_LIMIT,half=wave->opening_hit==5;
    float fade=sat(1-age/(peak?.18f:.11f));
    if (fade<=0) return;
    SDL_Color c=peak?RGB(255,247,207):wave->opening_hit>=5?RGB(255,190,135):RGB(177,243,213);
    c.a=(Uint8)(240*fade);
    Point p=scene_project(wave->pos,.60f);
    float tilt=atan2f(wave->direction.y*.83f,wave->direction.x)+.72f;
    float size=(8+.6f*wave->opening_hit+8*peak)*(.7f+.3f*fade);
    leaf(batch,p,size,tilt,c,c);
    if (half || peak) leaf(batch,p,size*.73f,tilt+TAU*.25f,c,c);
    if (peak) {
        for (int i=0;i<4;++i) {
            float a=tilt+(i+.5f)*TAU/4;
            Point end={p.x+cosf(a)*(16+9*(1-fade)),p.y+sinf(a)*(16+9*(1-fade))};
            leaf(batch,end,4.2f*fade,a,c,c);
        }
    }
}

static void victory_confetti(GeometryBatch *batch,Vec2 pos,float time)
{
    if (time<0 || time>=SCENE_VICTORY_TIME) return;
    for (unsigned i=0;i<24;++i) {
        unsigned n=12007+5*i;
        float t=time-.19f*noise(n);
        if (t<0) continue;
        float theta=(i+noise(n+1))*TAU/24;
        float d=.25f+t*(1.0f+1.8f*noise(n+2)),h=fmaxf(.10f,.65f+t*(4.4f+noise(n+3)*1.8f-4.8f*t));
        Point p=scene_project((Vec2){pos.x+cosf(theta)*d,pos.y+sinf(theta)*d},h);
        Uint8 alpha=(Uint8)(242*sat(3.7f*(SCENE_VICTORY_TIME-time)));
        SDL_Color c=i%4==0?RGBA(255,252,203,alpha):RGBA(255,207,82,alpha);
        if (i%3==0) sparkle(batch,p,4+3*noise(n+4),c);
        else leaf(batch,p,3+4*noise(n+4),theta+t*11,c,RGBA(255,164,68,alpha));
    }
}

static void impact_markers(SDL_Renderer *r,const Game *g,SceneLanguage language)
{
    if (g->phase!=GAME_RUNNING) return;
    Point p=scene_project(g->player.pos,0),b=scene_project(g->boss.pos,0);
    int py=SDL_max(191,(int)(p.y-101*game_player_radius(g)-29));
    int by=SDL_max(191,(int)(b.y-101*game_boss_radius(g)-29));
    if (g->player.impact.time>0 && g->boss.impact.time>0 && fabsf(p.x-b.x)<308 && abs(py-by)<42)
        by=py+42;
    ui_impact_marker(r,(int)p.x,py,&g->player.impact,language);
    ui_impact_marker(r,(int)b.x,by,&g->boss.impact,language);
}

static int depth_order(const void *left,const void *right)
{
    const Item *a=left,*b=right;
    if (a->pos.y!=b->pos.y) return a->pos.y<b->pos.y?-1:1;
    return (int)a->kind-(int)b->kind;
}

void scene_draw(SDL_Renderer *r,SDL_Texture *ground,const Game *g,const SceneEffects *fx,
    const SceneView *view,bool paused,SceneLanguage language)
{
    static const Item scenery[]={
        {{-10.7f,-4.6f},ITEM_TREE,0,1.29f},{{-7.7f,-5.6f},ITEM_TREE,0,1.01f},
        {{-4.9f,-6.0f},ITEM_TREE,0,.82f},{{-2.5f,-6.3f},ITEM_TREE,0,.76f},
        {{1.8f,-6.5f},ITEM_TREE,0,.86f},{{4.1f,-6.3f},ITEM_TREE,0,.82f},
        {{7.3f,-5.8f},ITEM_TREE,0,1.11f},{{10.1f,-5.4f},ITEM_TREE,0,1.28f},
        {{8.9f,1.35f},ITEM_TREE,0,1.20f},{{7.7f,3.7f},ITEM_ROCK,0,.84f},
        {{-7.8f,2.7f},ITEM_ROCK,0,.82f},{{-9.4f,4.9f},ITEM_TREE,0,1.10f},
        {{9.7f,6.35f},ITEM_TREE,0,1.16f},{{-5.5f,5.9f},ITEM_ROCK,0,.78f},
        {{5.4f,6.0f},ITEM_ROCK,0,.71f},{{-3.2f,6.4f},ITEM_ROCK,0,.47f}
    };
    GeometryBatch geometry,*batch=&geometry;
    batch_begin(batch,r);
    if (ground) {
        SDL_Rect full={0,0,VIEW_WIDTH,VIEW_HEIGHT};
        SDL_RenderCopy(r,ground,NULL,&full);
    } else floor_draw(batch);
    float victory=g->phase==GAME_WON && g->end==END_RIVAL_EXHAUSTED?view->victory_time:-1;
    /* Ground effects go below depth-sorted scenery and boars. */
    for (int i=0;i<OBSTACLE_COUNT;++i) if (g->obstacles[i].broken)
        broken_ground(batch,&g->obstacles[i],9811u+(unsigned)i*23);
    for (int i=0;i<BUSH_COUNT;++i) bush_draw(batch,g,i,view->time);
    king_trail(batch,g,fx);
    king_halo(batch,g,fx,view->time,victory);
    unsigned ripples=SDL_min(fx->next_ripple,RIPPLE_CAP);
    for (unsigned i=fx->next_ripple-ripples;i<fx->next_ripple;++i) {
        const ImpactRipple *wave=&fx->ripples[i%RIPPLE_CAP];
        if (wave->remaining>0) ripple_draw(batch,wave);
    }
    if (g->phase==GAME_RUNNING) {
        terrain_marker(batch,&g->player,game_player_radius(g),view->time);
        terrain_marker(batch,&g->boss,game_boss_radius(g),view->time);
        combo_marker(batch,g,view->time);
        batch_flush(batch);
        telegraph(r,g); /* Threats must read over leaves and fading hit rings. */
    }
    Item items[SDL_arraysize(scenery)+OBSTACLE_COUNT+FOOD_SLOT_COUNT+DEBRIS_CAP+2];
    int count=0;
    for (unsigned i=0;i<SDL_arraysize(scenery);++i) { items[count]=scenery[i]; items[count++].index=(int)i+10; }
    for (int i=0;i<OBSTACLE_COUNT;++i) {
        const Obstacle *o=&g->obstacles[i];
        if (!o->broken) items[count++]=(Item){o->pos,o->tree?ITEM_TREE:ITEM_ROCK,i,o->tree?.65f:o->radius*1.36f};
    }
    for (int i=0;i<FOOD_SLOT_COUNT;++i)
        if (i<FOOD_COUNT || g->food[i].ripe) items[count++]=(Item){g->food[i].pos,ITEM_FOOD,i,1};
    for (int i=0;i<DEBRIS_CAP;++i) if (fx->debris[i].remaining>0) items[count++]=(Item){fx->debris[i].pos,ITEM_DEBRIS,i,1};
    items[count++]=(Item){g->player.pos,ITEM_PLAYER,0,1};
    items[count++]=(Item){g->boss.pos,ITEM_BOSS,0,1};
    qsort(items,(size_t)count,sizeof items[0],depth_order);
    BoarPose poses[2]={fx->pose[0],fx->pose[1]};
    /* Idle breathing is cosmetic only. Ease it away as live movement takes over. */
    float idle=g->phase==GAME_READY?1.0f:sat(view->intro_remaining/SCENE_INTRO_TIME);
    for (int i=0;i<2;++i)
        poses[i].lean=fmaxf(poses[i].lean,idle*(.05f+.04f*sinf(view->time*2.4f+i*1.8f)));
    for (int i=0;i<count;++i) {
        Item it=items[i];
        Point p=scene_project(it.pos,0);
        switch (it.kind) {
        case ITEM_TREE:
            tree(batch,p,it.size,3890u+(unsigned)it.index*349,view->time);
            if (it.index<OBSTACLE_COUNT && g->fruit_dropped_at[it.index]==0) {
                Point a={p.x,p.y-90*it.size};
                oval(batch,a.x,a.y,8,7,.1f,RGB(255,166,88),RGB(181,50,44));
                leaf(batch,(Point){a.x+3,a.y-7},4,-.43f,RGB(173,209,98),RGB(75,125,56));
            }
            break;
        case ITEM_ROCK: rock(batch,p,it.size,8939u+(unsigned)it.index*37); break;
        case ITEM_FOOD: food_draw(batch,g,it.index,view->time); break;
        case ITEM_PLAYER: pig_draw(batch,g,false,language,poses[0],view->time); break;
        case ITEM_BOSS: pig_draw(batch,g,true,language,poses[1],view->time); break;
        case ITEM_DEBRIS: debris_draw(batch,&fx->debris[it.index]); break;
        }
    }
    for (unsigned i=fx->next_ripple-ripples;i<fx->next_ripple;++i)
        opening_contact(batch,&fx->ripples[i%RIPPLE_CAP]);
    victory_confetti(batch,g->player.pos,victory);
    for (unsigned i=0;i<39;++i) {
        float t=view->time*(5+noise(i+1091)*9);
        float x=fmodf(50+noise(i+201)*VIEW_WIDTH+t,VIEW_WIDTH);
        float y=125+noise(i+257)*452+sinf(t*.048f+i)*10;
        float brightness=.59f+.39f*sinf(t*.061f+i);
        oval(batch,x,y,2+noise(i+272)*2,2.3f,0,RGBA(238,216,147,(Uint8)(brightness*115)),RGBA(238,216,147,0));
    }
    batch_flush(batch);
    impact_markers(r,g,language);
    ui_draw(r,g,view,paused,language);
}
