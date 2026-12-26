/* Original instrument panel, with cached optical layers and live measurements. */
#include "grid.h"
#include "../src/target.h"
#include <raymath.h>
#include <rlgl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/processor_info.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <net/if_types.h>
#include <net/route.h>
#endif

enum { FRAMES = 120, MAX_BARS = 128, ORBIT = 512, MAX_LINKS = 64 };
typedef struct { unsigned index; uint64_t rx, tx; } Link;
typedef struct { Link links[MAX_LINKS]; int count; double time; } Counters;
typedef struct {
    FcmRect panels[FCM_PANEL_COUNT];
    unsigned vao, vbo;
    int vertices;
} PanelMesh;
struct Grid {
    Type *type;
    GridInfo status;
    PanelMesh mesh;
    Texture2D saved_shapes;
    Rectangle saved_source;
    RenderTexture2D panorama, globe;
    Shader earth, sky;
    Vector4 towers[GRID_TOWERS];
    GridLot lots[GRID_TOWERS];
    int city_count, first, total, focus;
    int tower_data, lot_count, streets;
    bool sky_dirty;
    const char *folder;
    Texture2D land, logo;
    int phase;
    bool horizon, bytes;
    double next_cpu, next_ram, next_links, next_processes;
    Counters previous;
    double rx_rate, tx_rate;
    bool rates;
    int processes;
    int64_t tick;
    float frames[FRAMES], in[FRAMES], out[FRAMES];
    int next, samples, last_paint;
    float cores[MAX_BARS], cpu;
    unsigned last[MAX_BARS][4], count;
    bool ready;
    uint64_t wired, memory, compressed, active;
    char chip[64];
};

static Color alpha(Color c, int a)
{
    c.a = (unsigned char)a;
    return c;
}

static void line(float x, float y, float u, float v, float stroke, Color color)
{
    DrawLineEx((Vector2){x,y}, (Vector2){u,v}, stroke, color);
}

/* A small hot core, with a wider falloff on each side. */
static void rail(int x, int y, int w, Color color)
{
    DrawRectangleGradientV(x,y-4,w,4,alpha(color,0),alpha(color,36));
    DrawRectangleGradientV(x,y+1,w,5,alpha(color,36),alpha(color,0));
    DrawRectangle(x,y,w,1,color);
}

void grid_right(Type *t, const char *s, int x, int y, int size, Color color)
{
    label(t,s,x-label_width(t,s,size),y,size,color);
}

static void spaced(Type *t, const char *s, float x, float y, int size, float spacing, Color color)
{
    for (; *s; ++s) {
        char ch[] = {*s,0};
        label(t,ch,x,y,size,color);
        x += label_width(t,ch,size) + spacing;
    }
}

void grid_arrow(int x, int y, int dx, int dy, int size, Color color)
{
    line(x-size*dx,y-size*dy,x+size*dx,y+size*dy,1.6f,color);
    for (int i=-1; i<=1; i+=2)
        line(x+size*dx,y+size*dy,x+i*dy*size*.85f,y+i*dx*size*.85f,1.6f,color);
}

/* Keep the same diagonal and painter's order as rlgl's quads. A layout
 * change counts the quads first, then fills an exactly sized upload. */
typedef struct { float x, y; Color color; } Corner;
typedef struct { Corner v[6]; } Quad;
typedef struct { Quad *quads; int count; } Plates;

static void quad(Plates *p, Corner a, Corner b, Corner c, Corner d)
{
    if (p->quads) p->quads[p->count]=(Quad){{a,b,c,a,c,d}};
    ++p->count;
}

/* Controls and the allocation fallback draw straight into raylib's batch. */
static void plate_band(Plates *p, float y, float left, float right, float bottom,
                       float lower_left, float lower_right, Color top, Color base)
{
    if (p) {
        quad(p,(Corner){left,y,top},(Corner){lower_left,bottom,base},
             (Corner){lower_right,bottom,base},(Corner){right,y,top});
        return;
    }
    rlSetTexture(rlGetTextureIdDefault());
    rlBegin(RL_QUADS);
    rlTexCoord2f(.5f, .5f);
    rlColor4ub(top.r, top.g, top.b, top.a);
    rlVertex2f(left, y);
    rlColor4ub(base.r, base.g, base.b, base.a);
    rlVertex2f(lower_left, bottom);
    rlVertex2f(lower_right, bottom);
    rlColor4ub(top.r, top.g, top.b, top.a);
    rlVertex2f(right, y);
    rlEnd();
    rlSetTexture(0);
}

static void band(float y, float left, float right, float bottom, float lower_left,
                 float lower_right, Color top, Color base)
{
    plate_band(NULL,y,left,right,bottom,lower_left,lower_right,top,base);
}

static void bevel(int x, int y, int w, int h, int cut, Color top, Color base)
{
    int right=x+w, bottom=y+h;
    band(y,x+cut,right-cut,y+cut,x,right,top,top);
    band(y+cut,x,right,bottom-cut,x,right,top,base);
    band(bottom-cut,x,right,bottom,x+cut,right-cut,base,base);
}

/* Only the one-pixel rim is visible under an inset face. Leave the middle
 * empty, matching the end colors and gradient of a filled bevel. */
static void contour(Plates *p, FcmRect r, int inset, int cut, Color top, Color base, bool badge)
{
    int x=r.x+inset, y=r.y+inset;
    int right=r.x+r.width-inset, bottom=r.y+r.height-inset;
    int start=badge ? r.x+43 : x+cut;
    plate_band(p,y,start,right-cut,y+1,start,right-cut,top,top);
    plate_band(p,y,x+cut,x+cut+1,y+cut,x,x+1,top,top);
    plate_band(p,y,right-cut-1,right-cut,y+cut,right-1,right,top,top);
    plate_band(p,y+cut,x,x+1,bottom-cut,x,x+1,top,base);
    plate_band(p,y+cut,right-1,right,bottom-cut,right-1,right,top,base);
    plate_band(p,bottom-cut,x,x+1,bottom,x+cut,x+cut+1,base,base);
    plate_band(p,bottom-cut,right-1,right,bottom,right-cut-1,right-cut,base,base);
    plate_band(p,bottom-1,x+cut,right-cut,bottom,x+cut,right-cut,base,base);
}

static void stripes(Plates *p, int x, int y, int count, int h, Color color)
{
    for (int i=0;i<count;i++,x+=6)
        plate_band(p,y,x+4,x+7,y+h,x,x+3,color,color);
}

/* A broad reflected light and the narrow rim beside it. Both fall away
 * with the same slope, so resizing never changes the apparent light angle. */
static void reflection(Plates *p, int x, int y, int width, int height, int opacity)
{
    Color light={174,240,255,255};
    int shift=height*2/3;
    plate_band(p,y,x,x+width,y+height,x-shift,x+width-shift,alpha(light,opacity),alpha(light,0));
    plate_band(p,y,x+width+4,x+width+7,y+height,x+width+4-shift,x+width+7-shift,
               alpha(light,opacity+10),alpha(light,0));
}

void grid_key(FcmRect r, bool active, bool hover, Color accent)
{
    int x=r.x, y=r.y, w=r.width, h=r.height;
    if (w<10 || h<10) return;
    int cut=w>110 && h>=30 ? 7 : 4;
    bool lit=hover || active;
    contour(NULL,r,0,cut,lit ? accent : (Color){56,115,132,255},lit ? accent : wire,false);
    bevel(x+1,y+1,w-2,h-2,cut-1,lit ? (Color){20,73,85,255} : (Color){15,42,55,255},
          (Color){5,16,25,255});
    int mid=y+h*2/5;
    band(y+1,x+cut,x+w-cut,y+cut,x+1,x+w-1,alpha(ink,37),alpha(ink,12));
    band(y+cut,x+1,x+w-1,mid,x+1,x+w-1,alpha(ink,12),alpha(ink,5));
    if (cut==7) reflection(NULL,x+w*2/3,y+1,w/5,h/2,17);
    if (lit) {
        bevel(x+1,y+1,w-2,h-2,cut-1,alpha(accent,active ? 72 : 26),alpha(accent,8));
        rail(x+cut,y+h-2,w-2*cut,accent);
    }
}

/* The lower lip steps up to meet the symbol at the right. The surrounding
 * tray stays clickable along the same rectangle as the rest of the key. */
static void action_face(int x, int y, int right, int bottom, int cut, Color top, Color base,
                        bool border)
{
    int step=right-78;
    band(y,x+cut,right-cut,y+cut,x,right,top,top);
    if (border) {
        band(y+cut,x,x+1,bottom-18,x,x+1,top,base);
        /* The inset diagonal begins one row earlier at this shoulder. */
        band(y+cut,right-2,right,bottom-18,right-2,right,top,base);
    } else band(y+cut,x,right,bottom-18,x,right,top,base);
    band(bottom-18,x,right,bottom-10,x,right-8,base,base);
    band(bottom-10,x,step,bottom,x+10,step-10,base,base);
}

void grid_action(FcmRect r, bool hover, Color accent)
{
    if (r.width<260 || r.height<48) {
        grid_key(r,false,hover,accent);
        return;
    }
    int x=r.x, y=r.y, w=r.width, right=x+w, bottom=y+r.height;
    Color edge=hover ? accent : (Color){60,125,146,255};
    contour(NULL,r,0,12,wire,wire,false);
    contour(NULL,r,1,11,ground,ground,false);
    band(bottom-22,right-97,right-1,bottom-12,right-97,right-1,ground,ground);
    band(bottom-12,right-97,right-1,bottom-1,right-97,right-12,ground,ground);
    action_face(x+2,y+2,right-2,bottom-2,10,edge,edge,true);
    action_face(x+3,y+3,right-3,bottom-3,9,hover ? (Color){29,92,109,255} : (Color){18,54,70,255},
                hover ? (Color){13,49,62,255} : (Color){6,20,30,255},false);
    band(y+3,x+12,right-12,y+12,x+3,right-3,alpha(ink,28),alpha(ink,0));
    reflection(NULL,right-w/3,y+3,w/6,r.height-17,20);
    band(y+3,x+4+w/4,x+4+w/2,y+6,x+7+w/4,x+1+w/2,accent,alpha(accent,85));
    band(y+4,x+57,x+58,bottom-4,x+49,x+50,wire,edge);
    band(y+4,right-68,right-67,bottom-13,right-78,right-77,edge,wire);
    band(bottom-5,right-160,right-92,bottom-2,right-157,right-95,alpha(accent,90),accent);
    stripes(NULL,right-77,bottom-9,6,6,alpha(accent,160));
    if (hover) rail(x+15,bottom-4,w-116,accent);
}

static const char *asset(const char *name)
{
    return TextFormat("%sgrid/%s",GetApplicationDirectory(),name);
}

static bool compiled(Shader shader)
{
    return IsShaderValid(shader) && shader.id != rlGetShaderIdDefault();
}

static void layer(RenderTexture2D target, Shader shader, Texture2D tex, Color tint)
{
    BeginTextureMode(target);
    BeginShaderMode(shader);
    DrawTexturePro(tex,(Rectangle){0,0,tex.width,tex.height},
                   (Rectangle){0,0,target.texture.width,target.texture.height},(Vector2){0},0,tint);
    EndShaderMode();
    EndTextureMode();
}

Grid *grid_create(Type *type)
{
    if (!type) return NULL;
    Grid *g=calloc(1,sizeof(*g));
    if (!g) return NULL;
    g->type=type;
    g->horizon=true;
    g->tick=-1;
    g->land=LoadTexture(asset("land.png"));
    g->logo=LoadTexture(asset("flynn-logo.png"));
    g->earth=LoadShader(NULL,asset("globe.fs"));
    g->sky=LoadShader(NULL,asset("horizon.fs"));
    g->globe=fcm_target(ORBIT,ORBIT);
    g->panorama=fcm_target(2304,640);
    if (!IsTextureValid(g->land) || !IsTextureValid(g->logo) || !compiled(g->earth) || !compiled(g->sky) ||
        !g->globe.id || !g->panorama.id) {
        TraceLog(LOG_ERROR, "Grid: %s", !IsTextureValid(g->land) ? "cannot load grid/land.png" :
                 !IsTextureValid(g->logo) ? "cannot load grid/flynn-logo.png" :
                 !compiled(g->earth) ? "cannot compile grid/globe.fs" :
                 !compiled(g->sky) ? "cannot compile grid/horizon.fs" : "cannot allocate color framebuffer");
        grid_destroy(g);
        return NULL;
    }
    GenTextureMipmaps(&g->logo);
    SetTextureFilter(g->logo,TEXTURE_FILTER_TRILINEAR);
    SetTextureFilter(g->globe.texture,TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(g->panorama.texture,TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(g->panorama.texture,TEXTURE_WRAP_CLAMP);
    g->phase=GetShaderLocation(g->earth,"phase");
    g->tower_data=GetShaderLocation(g->sky,"towers[0]");
    g->lot_count=GetShaderLocation(g->sky,"lotCount");
    g->streets=GetShaderLocation(g->sky,"streets[0]");
    if (g->tower_data<0 || g->lot_count<0 || g->streets<0) {
        TraceLog(LOG_ERROR,"Grid: missing directory skyline uniforms");
        grid_destroy(g);
        return NULL;
    }
    g->city_count=-1;
    grid_city(g,NULL,0,0);
#ifdef __APPLE__
    size_t length=sizeof(g->chip);
    if (sysctlbyname("machdep.cpu.brand_string",g->chip,&length,NULL,0))
        g->chip[0]=0;
#endif
    /* Our labels have their own atlas. Batch raylib shapes with band()
     * using the same white pixel instead of the default font texture. */
    g->saved_shapes=GetShapesTexture();
    g->saved_source=GetShapesTextureRectangle();
    SetShapesTexture((Texture2D){rlGetTextureIdDefault(),1,1,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8},
                     (Rectangle){0,0,1,1});
    return g;
}

static void free_mesh(PanelMesh *mesh)
{
    if (mesh->vao) rlUnloadVertexArray(mesh->vao);
    if (mesh->vbo) rlUnloadVertexBuffer(mesh->vbo);
    *mesh=(PanelMesh){0};
}

void grid_destroy(Grid *g)
{
    if (!g) return;
    free_mesh(&g->mesh);
    if (g->saved_shapes.id) SetShapesTexture(g->saved_shapes,g->saved_source);
    if (g->panorama.id) UnloadRenderTexture(g->panorama);
    if (g->globe.id) UnloadRenderTexture(g->globe);
    if (IsTextureValid(g->land)) UnloadTexture(g->land);
    if (IsTextureValid(g->logo)) UnloadTexture(g->logo);
    UnloadShader(g->earth);
    UnloadShader(g->sky);
    free(g);
}

/* The two curves reach half their rise at 16 entries and 1 MiB. Heights
 * depend only on the measurement and its unit, even across directories. */
float grid_height(GridLot lot)
{
    double amount=log1p((double)lot.value);
    double half=log1p(lot.bytes ? 1048576. : 16.);
    double limit=log1p(lot.bytes ? (double)UINT64_MAX : (double)UINT32_MAX);
    double rise=amount<=half ? amount/half : 1.+(fmin(amount,limit)-half)/(limit-half);
    return .068f+.259f*(float)rise;
}

int grid_address(int index, int count)
{
    if (count==1) return 10;
    int left=(count+1)/2;
    int bank=index>=left;
    int offset=bank ? index-left : index;
    int n=bank ? count-left : left;
    return bank*(GRID_TOWERS/2)+(2*offset+1)*GRID_TOWERS/(4*n);
}

/* Assign free columns on both sides of each building. Keep its axis
 * fixed while letting the shoulders fill free space. Leave a central road. */
static void draw_city(Grid *g)
{
    int count=g->city_count;
    int streets[GRID_TOWERS], slots[GRID_TOWERS];
    for (int j=0;j<GRID_TOWERS;++j) streets[j]=-1;
    for (int i=0;i<count;++i) {
        int slot=g->lots[i].address ? g->lots[i].address-1 : grid_address(i,count);
        if (slot>=GRID_TOWERS) slot=0;
        while (streets[slot]>=0) slot=(slot+1)%GRID_TOWERS;
        slots[i]=slot;
        streets[slot]=i;
    }
    const float step=.9f/GRID_TOWERS;
    for (int i=0;i<count;++i) {
        int at=slots[i];
        int bank=at<GRID_TOWERS/2 ? 0 : GRID_TOWERS/2;
        int reach=0;
        for (int j=1;j<=2;++j) {
            if (at-j<bank || at+j>=bank+GRID_TOWERS/2 ||
                streets[at-j]>=0 || streets[at+j]>=0) break;
            streets[at-j]=streets[at+j]=i;
            reach=j;
        }
        GridLot lot=g->lots[i];
        float x=(at+.5f)*step+(bank?.1f:0.f);
        float radius=fminf(.055f,step*(reach+.45f));
        float seed=1.f+(float)(lot.seed & 65535u);
        g->towers[i]=(Vector4){x,radius,grid_height(lot),lot.partial ? -seed : seed};
    }
    SetShaderValueV(g->sky,g->streets,streets,SHADER_UNIFORM_INT,GRID_TOWERS);
    SetShaderValue(g->sky,g->lot_count,&count,SHADER_UNIFORM_INT);
    if (count) SetShaderValueV(g->sky,g->tower_data,g->towers,SHADER_UNIFORM_VEC4,count);
    layer(g->panorama,g->sky,g->land,ground);
    g->sky_dirty=false;
}

void grid_city(Grid *g, const GridLot *lots, int first, int total)
{
    if (first<0 || first>total || (!lots && total!=first)) return;
    int count=total-first;
    if (count>GRID_TOWERS) count=GRID_TOWERS;
    g->first=first;
    g->total=total;
    g->focus=-1;
    g->folder=NULL;
    bool same=count==g->city_count;
    for (int i=0;i<count;++i) {
        GridLot a=g->lots[i], b=lots[i];
        if (a.value!=b.value || a.seed!=b.seed || a.partial!=b.partial ||
            a.address!=b.address || a.bytes!=b.bytes) same=false;
    }
    if (!same) {
        g->city_count=count;
        if (count) memcpy(g->lots,lots,(size_t)count*sizeof(*lots));
        g->sky_dirty=true;
    }
    if (g->horizon && g->sky_dirty) draw_city(g);
}

static Rectangle panorama(FcmRect area, int cols)
{
    float w=cols*(float)CELL_W, h=fminf(area.height*SCALE,w*(640.f/2304.f));
    return (Rectangle){area.x*SCALE,(area.y+area.height)*SCALE-h,w,h};
}

static Rectangle building(Vector4 tower, Rectangle sky)
{
    return (Rectangle){sky.x+sky.width*(tower.x-tower.y),sky.y+sky.height*(.64f-tower.z),
                       2*sky.width*tower.y,sky.height*tower.z};
}

/* Normalized silhouette shared with roofline() in horizon.fs. The mirrored
 * floor, sky beside the sloping crowns and empty lots are never targets. */
static float roofline(float x, int design)
{
    float u=fabsf(x);
    if (u>.86f) return .105f;
    if (design==0 && x<-.40f) return .84f-1.26f*(u-.4f);
    if (design==1 && u>.40f) return .18f+.33f*(.86f-u);
    if (design==2 && u>.40f) return .51f+.20f*(u>=.60f)-.35f*(u-.40f);
    if (u>.61f) return (x>0 ? .29f : .42f)-.24f*(u-.61f);
    if (u>.40f) return (x>0 ? .67f : .56f)-.42f*(u-.40f);
    switch (design) {
    case 0: return 1.f-.36f*fmaxf(0.f,x+.16f);
    case 1: return 1.f-.48f*fmaxf(0.f,u-.15f);
    case 2: return u<.10f ? .56f : x<0 ? .89f : 1.f;
    default: return 1.f-.22f*(x>.12f)-.10f*(x<-.25f);
    }
}

int grid_cell(const FcmTermView *v, FcmRect area, Vector2 point)
{
    /* A 17-pixel cell is 8.5 points. Keep the fraction until after scaling,
     * and exclude the half-point of padding on odd-width grids. */
    float dx=(point.x-area.x)*SCALE, dy=(point.y-area.y)*SCALE;
    if (!(dx>=0 && dy>=0 && dx<v->columns*CELL_W && dy<v->rows*CELL_H)) return -1;
    return (int)dy/CELL_H*v->columns+(int)dx/CELL_W;
}

bool grid_exposed(const FcmTermView *v, FcmSpan selected, FcmRect area, Vector2 point)
{
    if (!v) return true;
    int index=grid_cell(v,area,point);
    if (v->alternate || index<0) return false;
    size_t i=(size_t)index;
    const FcmCell *c=&v->cells[i];
    return (i<selected.first || i>=selected.end) && (c->style&FCM_DEFAULT_BG) &&
           c->cursor!=FCM_CURSOR_BLOCK;
}

int grid_pick(const Grid *g, FcmRect area, int cols, Vector2 point)
{
    if (!g->horizon || g->sky_dirty) return -1;
    Rectangle sky=panorama(area,cols);
    point.x*=SCALE;
    point.y*=SCALE;
    if (CheckCollisionPointRec(point,sky))
        for (int i=0;i<g->city_count;++i) {
            Vector4 t=g->towers[i];
            Rectangle b=building(t,sky);
            if (!CheckCollisionPointRec(point,b)) continue;
            float x=((point.x-b.x)*2/b.width-1)*(t.x<.5f?1.f:-1.f);
            float roof=roofline(x,(int)fabsf(t.w)%4);
            if (point.y>=b.y+b.height*(1-roof)) return g->first+i;
        }
    return -1;
}

void grid_focus(Grid *g, int index, const char *name, bool bytes)
{
    if (index!=-1 && (index<g->first || index>=g->first+g->city_count)) return;
    g->focus=index==-1 ? -1 : index-g->first;
    g->folder=name; /* Borrowed for this frame only. */
    g->bytes=bytes;
}

const char *grid_measurement(GridLot lot, bool bytes)
{
    if (lot.partial && !bytes) return "COUNT UNAVAILABLE";
    return TextFormat("%s%llu %s",lot.partial ? "PARTIAL  " : "",
                      (unsigned long long)lot.value,bytes ? "B" : lot.value==1 ? "ITEM" : "ITEMS");
}

#ifdef __APPLE__
/* Keep only link counters. No packet capture, process names, addresses,
 * network requests or helper processes. Interface IDs may be sparse. */
static bool links(Counters *out, const unsigned char *p, size_t size)
{
    while (size) {
        struct if_msghdr2 msg;
        if (size<4) return false;
        memcpy(&msg,p,4);
        size_t length=msg.ifm_msglen;
        if (length<4 || length>size || msg.ifm_version!=RTM_VERSION) return false;
        if (msg.ifm_type==RTM_IFINFO2) {
            if (length<sizeof(msg)) return false;
            memcpy(&msg,p,sizeof(msg));
            int flags=IFF_UP|IFF_RUNNING;
            if ((msg.ifm_flags&flags)==flags && msg.ifm_data.ifi_type==IFT_ETHER) {
                if (out->count==MAX_LINKS) return false;
                out->links[out->count++]=(Link){msg.ifm_index,
                    msg.ifm_data.ifi_ibytes,msg.ifm_data.ifi_obytes};
            }
        }
        p+=length;
        size-=length;
    }
    return out->count>0;
}

static bool link_rates(Grid *g, const Counters *now)
{
    const Counters *old=&g->previous;
    double seconds=now->time-old->time;
    if (!now->count || now->count!=old->count || seconds<=0) return false;
    double rx=0,tx=0;
    for (int i=0;i<now->count;++i) {
        Link a=old->links[i], b=now->links[i];
        if (a.index!=b.index || b.rx<a.rx || b.tx<a.tx) return false;
        rx+=(double)(b.rx-a.rx);
        tx+=(double)(b.tx-a.tx);
    }
    g->rx_rate=rx/seconds;
    g->tx_rate=tx/seconds;
    return true;
}

static void network(Grid *g)
{
    int mib[]={CTL_NET,PF_ROUTE,0,0,NET_RT_IFLIST2,0};
    size_t size=0;
    Counters current={0};
    if (!sysctl(mib,6,NULL,&size,NULL,0) && size && size<=1024*1024) {
        unsigned char *p=malloc(size);
        if (p && !sysctl(mib,6,p,&size,NULL,0) && links(&current,p,size))
            current.time=GetTime();
        else current.count=0;
        free(p);
    }
    g->rates=link_rates(g,&current);
    g->previous=current;
}

static int process_count(void)
{
    /* An empty proc_listallpids query includes spare slots. Count the
     * actual records returned and decline to display a truncated list. */
    int capacity=proc_listallpids(NULL,0);
    if (capacity<=0 || capacity>1024*1024) return 0;
    int *pids=malloc((size_t)capacity*sizeof(*pids));
    if (!pids) return 0;
    int count=proc_listallpids(pids,capacity*(int)sizeof(*pids));
    free(pids);
    return count>0 && count<capacity ? count : 0;
}

static void processors(Grid *g, mach_port_t host)
{
    processor_info_array_t data=NULL;
    mach_msg_type_number_t length=0;
    natural_t count=0;
    _Static_assert(CPU_STATE_MAX==4,"check CPU tick storage");
    if (host_processor_info(host,PROCESSOR_CPU_LOAD_INFO,&count,&data,&length)!=KERN_SUCCESS) {
        g->count=0;
        g->ready=false;
        return;
    }
    processor_cpu_load_info_t cores=(processor_cpu_load_info_t)data;
    uint64_t busy=0, ticks=0;
    g->ready=count==g->count;
    g->count=count;
    for (unsigned i=0;i<count && i<MAX_BARS;++i) {
        uint64_t total=0, idle=0;
        for (int k=0;k<CPU_STATE_MAX;++k) {
            unsigned next=cores[i].cpu_ticks[k];
            unsigned delta=next-g->last[i][k];
            g->last[i][k]=next;
            total+=delta;
            if (k==CPU_STATE_IDLE) idle=delta;
        }
        g->cores[i]=total ? (float)(total-idle)/total : 0;
        busy+=total-idle;
        ticks+=total;
    }
    g->ready=g->ready && ticks && count<=MAX_BARS;
    g->cpu=ticks ? (float)busy/ticks : 0;
    vm_deallocate(mach_task_self(),(vm_address_t)data,length*sizeof(*data));
}

static void sample(Grid *g, double now)
{
    if (now>=g->next_links) {
        network(g);
        g->next_links=floor(now)+1;
    }
    if (now>=g->next_processes) {
        g->processes=process_count();
        g->next_processes=(floor(now/2)+1)*2;
    }
    if (now < g->next_cpu && now < g->next_ram) return;
    mach_port_t host=mach_host_self();
    if (now>=g->next_cpu) {
        processors(g,host);
        g->next_cpu=(floor(now*2)+1)/2;
    }
    if (now>=g->next_ram) {
        vm_statistics64_data_t vm;
        mach_msg_type_number_t n=HOST_VM_INFO64_COUNT;
        size_t size=sizeof(g->memory);
        vm_size_t page;
        if (host_statistics64(host,HOST_VM_INFO64,(host_info64_t)&vm,&n)==KERN_SUCCESS &&
            host_page_size(host,&page)==KERN_SUCCESS &&
            sysctlbyname("hw.memsize",&g->memory,&size,NULL,0)==0) {
            g->wired=(uint64_t)vm.wire_count*page;
            g->active=(uint64_t)vm.active_count*page;
            g->compressed=(uint64_t)vm.compressor_page_count*page;
        } else g->memory=0;
        g->next_ram=(floor(now/1.5)+1)*1.5;
    }
    mach_port_deallocate(mach_task_self(),host);
}
#endif

void grid_update(Grid *g, GridInfo status)
{
    double now=GetTime();
    int64_t tick=(int64_t)(now*20);
    if (g->tick!=tick) {
        g->tick=tick;
        float phase=(tick%900)/900.f;
        SetShaderValue(g->earth,g->phase,&phase,SHADER_UNIFORM_FLOAT);
        layer(g->globe,g->earth,g->land,WHITE);
    }
#ifdef __APPLE__
    sample(g,now);
#endif
    int i=g->next;
    g->frames[i]=GetFrameTime()*1000;
    g->in[i]=status.lab ? (float)status.painted : (float)(status.received-g->status.received);
    g->out[i]=(float)(status.sent-g->status.sent);
    g->next=(i+1)%FRAMES;
    if (g->samples<FRAMES) ++g->samples;
    if (status.painted) g->last_paint=status.painted;
    g->status=status;
}

static void plate_fill(Plates *p, int x, int y, int w, int h, Color color)
{
    plate_band(p,y,x,x+w,y+h,x,x+w,color,color);
}

static void plate_fade(Plates *p, int x, int y, int w, int h, Color left, Color right)
{
    if (p) quad(p,(Corner){x,y,left},(Corner){x,y+h,left},
                (Corner){x+w,y+h,right},(Corner){x+w,y,right});
    else DrawRectangleGradientH(x,y,w,h,left,right);
}

/* The side rails only use the margin outside the cell and key rectangles. */
static void side_tab(Plates *p, int x, int y, int direction, int length)
{
    int end=y+length, left=direction>0 ? x : x-7;
    int outer=direction>0 ? x : x-1, inner=direction>0 ? x+6 : x-7;
    plate_fill(p,left,y-5,7,length+10,ground);
    plate_band(p,y-5,outer,outer+1,y+1,inner,inner+1,wire,muted);
    plate_band(p,y+1,inner,inner+1,end-1,inner,inner+1,muted,wire);
    plate_band(p,end-1,inner,inner+1,end+5,outer,outer+1,wire,muted);
    int lamp=direction>0 ? x+1 : x-5;
    plate_band(p,y,lamp+1,lamp+3,y+4,lamp,lamp+4,muted,cyan);
    plate_band(p,y+4,lamp,lamp+4,end-4,lamp,lamp+4,ink,cyan);
    plate_band(p,end-4,lamp,lamp+4,end,lamp+1,lamp+3,cyan,muted);
    Color glow=alpha(cyan,75), clear=alpha(cyan,0);
    plate_fade(p,left,y+2,7,length-4,direction>0 ? glow : clear,direction>0 ? clear : glow);
}

/* Two polished diagonals catch the light on opposite corners. */
static void rim(Plates *p, int x, int y, int w, int h, int cut, bool badge)
{
    int right=x+w, bottom=y+h;
    Color light={144,242,255,255}, steel={77,128,152,255};
    if (!badge) {
        plate_fade(p,x+cut,y,54,2,light,alpha(light,0));
        plate_band(p,y,x+cut,x+cut+3,y+cut,x,x+3,light,cyan);
        plate_band(p,y+3,x+cut+2,x+cut+6,y+cut,x+5,x+9,steel,alpha(steel,0));
    }
    plate_band(p,y+cut,x,x+2,y+cut+43,x,x+2,light,alpha(light,0));
    plate_fade(p,right-cut-54,bottom-2,54,2,alpha(light,0),light);
    plate_band(p,bottom-cut-43,right-2,right,bottom-cut,right-2,right,alpha(light,0),light);
    plate_band(p,bottom-cut,right-3,right,bottom,right-cut-3,right-cut,cyan,light);
    plate_band(p,bottom-cut,right-9,right-5,bottom-3,right-cut-6,right-cut-2,alpha(steel,0),steel);
}

/* Faint registration marks in the glass behind the instruments. */
static void lattice(Plates *p, FcmRect r)
{
    int x=r.x+8, y=r.y+36, w=r.width-16, h=r.height-46;
    Color rule=alpha(cyan,9), dot=alpha(cyan,43);
    for (int u=x+35;u<x+w;u+=72) plate_fill(p,u,y,1,h,rule);
    for (int v=y+35;v<y+h;v+=72) {
        plate_fill(p,x,v,w,1,rule);
        for (int u=x+35;u<x+w;u+=72) {
            plate_fill(p,u-1,v,3,1,dot);
            plate_fill(p,u,v-1,1,3,dot);
        }
    }
}

/* The side panels face inward. Stagger the two lights so each frame has
 * a distinct profile, keeping the long center panel balanced. */
static void rails(Plates *p, FcmRect r, FcmPanel id)
{
    int x=r.x, y=r.y, w=r.width, h=r.height, bottom=y+h;
    int facing=id==FCM_TERMINAL ? 0 : id==FCM_SYSTEM || id==FCM_FILES ? 1 : -1;
    int span=facing ? w/4 : w/5;
    if (span>168) span=168;
    int shift=facing*w/8;
    int a=x+(w-span)/2+shift, b=a+span;
    plate_band(p,y,a-8,b+8,y+6,a-2,b+2,ground,ground);
    plate_band(p,y+1,a-4,b+4,y+5,a,b,(Color){135,249,255,255},cyan);
    plate_band(p,y+5,a,b,y+11,a,b,alpha(cyan,80),alpha(cyan,0));
    if (!facing) {
        plate_band(p,y,a-38,a-9,y+3,a-35,a-6,muted,cyan);
        plate_band(p,y,b+9,b+38,y+3,b+6,b+35,muted,cyan);
    }
    if (w>=200) {
        int strip=facing>0 ? a-46 : b+11;
        if (!facing) strip+=32;
        plate_band(p,y,strip-4,strip+36,y+4,strip,strip+32,ground,ground);
        for (int i=0;i<8;i++) plate_fill(p,strip+i*4+1,y+1,2,2,alpha(amber,170));
    }
    a-=2*shift;
    b=a+span;
    plate_band(p,bottom-6,a-2,b+2,bottom,a-8,b+8,ground,ground);
    plate_band(p,bottom-5,a,b,bottom-1,a-4,b+4,alpha(cyan,152),cyan);
    plate_band(p,bottom-9,a,b,bottom-5,a,b,alpha(cyan,0),alpha(cyan,46));
    if (w>=200 && facing) stripes(p,facing>0 ? b+12 : a-36,bottom-6,4,5,muted);
    int length=facing ? 38 : 58;
    int middle=y+(h-length)/2, offset=facing*h/5;
    side_tab(p,x,middle-offset,1,length);
    side_tab(p,x+w,middle+offset,-1,length);
}

static void plate(Plates *p, FcmRect r, FcmPanel id)
{
    int x=r.x, y=r.y, w=r.width, h=r.height, right=x+w, bottom=y+h;
    bool main=id==FCM_TERMINAL, brand=id==FCM_SYSTEM;
    int cut=brand ? 8 : main ? 15 : 12;
    if (w<120 || h<160) return;
    Color lip={45,107,124,255}, glass={11,36,49,255};
    Color edge=main ? (Color){57,139,159,255} : (Color){44,96,110,255};
    if (main) {
        /* Both clients clear to ground. Leave the aperture untouched. */
        plate_band(p,bottom-24,x,right,bottom-cut,x,right,glass,(Color){8,24,34,255});
        plate_band(p,bottom-cut,x,right,bottom,x+cut,right-cut,(Color){8,24,34,255},ground);
    } else {
        if (brand) plate_band(p,y,x+8,x+43,bottom,x+8,x+43,(Color){10,29,40,255},(Color){5,14,22,255});
        Color under={4,14,23,255};
        plate_band(p,y+34,x,right,bottom-cut,x,right,(Color){14,42,55,255},under);
        plate_band(p,bottom-cut,x,right,bottom,x+cut,right-cut,under,under);
        if (brand) plate_band(p,y,x+cut,x+8,y+cut,x,x+8,glass,glass);
        if (brand) plate_fill(p,x,y+cut,8,34-cut,glass);
        if (id!=FCM_KEYBOARD) lattice(p,r);
    }
    /* Leave the owner's PNG on its original dark backing. The other
     * headings share a bevel lit along the top edge. */
    int start=brand ? x+51 : x+cut;
    int side=brand ? x+43 : x;
    plate_band(p,y,start,right-cut,y+cut,side,right,lip,(Color){23,65,78,255});
    plate_band(p,y+cut,side,right,y+34,side,right,(Color){23,65,78,255},glass);
    reflection(p,x+w*3/5,y+3,w/5,30,22);
    if (w>480) reflection(p,x+w/4,y+3,w/10,30,13);
    plate_fill(p,x+3,y+34,w-6,1,edge);
    Color inner=alpha(cyan,62);
    contour(p,r,0,cut,edge,edge,false);
    contour(p,r,2,cut-2,ground,ground,brand);
    contour(p,r,3,cut-3,inner,inner,brand);
    rim(p,x,y,w,h,cut,brand);
    rails(p,r,id);
}

static void plates(Plates *p, const FcmLayout *l)
{
    for (int i=0;i<FCM_PANEL_COUNT;i++) plate(p,l->panels[i],(FcmPanel)i);
}

/* The layout pointer can stay the same across a resize. Keep a copy of
 * the logical rectangles and leave the matching array bound for drawing. */
static bool bind_mesh(PanelMesh *mesh, const FcmLayout *l)
{
    if (mesh->vao && !memcmp(mesh->panels,l->panels,sizeof(mesh->panels)))
        return rlEnableVertexArray(mesh->vao);
    free_mesh(mesh);

    Plates p={0};
    plates(&p,l);
    if (!p.count || (size_t)p.count>INT_MAX/sizeof(Quad)) return false;
    size_t bytes=sizeof(Quad)*p.count;
    p.quads=malloc(bytes);
    if (!p.quads) return false;
    p.count=0;
    plates(&p,l);

    mesh->vao=rlLoadVertexArray();
    if (mesh->vao && rlEnableVertexArray(mesh->vao))
        mesh->vbo=rlLoadVertexBuffer(p.quads,(int)bytes,false);
    free(p.quads);
    bool ready=mesh->vbo!=0;
#ifdef __APPLE__
    /* rlgl returns a buffer name even if the driver refused its storage. */
    GLint allocated=0;
    if (ready) glGetBufferParameteriv(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&allocated);
    ready=allocated==(int)bytes;
#endif
    if (!ready) {
        free_mesh(mesh);
        return false;
    }
    unsigned pos=RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION;
    unsigned color=RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR;
    rlSetVertexAttribute(pos,2,RL_FLOAT,false,sizeof(Corner),0);
    rlSetVertexAttribute(color,4,RL_UNSIGNED_BYTE,true,sizeof(Corner),offsetof(Corner,color));
    rlEnableVertexAttribute(pos);
    rlEnableVertexAttribute(color);
    rlDisableVertexBuffer();
    mesh->vertices=6*p.count;
    memcpy(mesh->panels,l->panels,sizeof(mesh->panels));
    return true;
}

static void draw_plates(PanelMesh *mesh, const FcmLayout *l)
{
    /* Flush earlier work and apply the current target's transform on every draw. */
    rlDrawRenderBatchActive();
    if (!bind_mesh(mesh,l)) {
        plates(NULL,l);
        return;
    }
    int *loc=rlGetShaderLocsDefault();
    Matrix mv=MatrixMultiply(rlGetMatrixTransform(),rlGetMatrixModelview());
    rlEnableShader(rlGetShaderIdDefault());
    rlSetUniformMatrix(loc[RL_SHADER_LOC_MATRIX_MVP],MatrixMultiply(mv,rlGetMatrixProjection()));
    rlSetUniform(loc[RL_SHADER_LOC_COLOR_DIFFUSE],(float[]){1,1,1,1},RL_SHADER_UNIFORM_VEC4,1);
    rlSetUniform(loc[RL_SHADER_LOC_MAP_DIFFUSE],&(int){0},RL_SHADER_UNIFORM_SAMPLER2D,1);
    rlSetVertexAttributeDefault(loc[RL_SHADER_LOC_VERTEX_TEXCOORD01],(float[]){.5f,.5f},
                                RL_SHADER_ATTRIB_VEC2,2);
    rlActiveTextureSlot(0);
    rlEnableTexture(rlGetTextureIdDefault());
    rlDrawVertexArray(0,mesh->vertices);
    rlDisableTexture();
    rlDisableVertexArray();
    rlDisableShader();
}

void grid_heading(Type *t, FcmRect r, const char *name, const char *value)
{
    int x=r.x+12, y=r.y+9;
    stripes(NULL,x,y+4,2,9,cyan);
    spaced(t,name,x+21,y,15,1.65f,ink);
    grid_right(t,value,r.x+r.width-14,y+1,14,ink);
}

void grid_message(Type *t, int right, int y, const char *text, bool warning)
{
    Color color=warning ? amber : cyan;
    int w=(int)ceilf(label_width(t,text,14))+42, x=right-w;
    bevel(x,y,w,24,6,color,alpha(color,140));
    bevel(x+1,y+1,w-2,22,5,warning ? (Color){71,39,18,255} : wire,ground);
    DrawRectangleGradientV(x+7,y+1,w-14,6,alpha(color,44),alpha(color,0));
    if (warning) {
        for (int i=x+7;i<x+21;i+=7) {
            band(y+7,i,i+3,y+12,i+5,i+8,amber,amber);
            band(y+12,i+5,i+8,y+17,i,i+3,amber,amber);
        }
        stripes(NULL,right-31,y+21,3,3,amber);
    } else grid_arrow(x+15,y+12,1,0,5,color);
    label(t,text,x+30,y+5,14,color);
}

static void logo(Grid *g, FcmRect r)
{
    DrawTexturePro(g->logo,(Rectangle){0,0,g->logo.width,g->logo.height},
                   (Rectangle){r.x+9,r.y+1,32,32},(Vector2){0},0,WHITE);
    spaced(g->type,"FLYNNCOMM",r.x+48,r.y+8,17,r.width<178?1.f:2.6f,ink);
}

/* Open, chamfered numerals on a 12 x 20 grid. Fixed advances keep the clock
 * steady across a change of digit; the small labels use Share Tech. */
static void clock_face(float x, float y, float width, const char *text)
{
    static const signed char digit[10][28] = {
        {2,0, 10,0, 12,2, 12,18, 10,20, 2,20, 0,18, 0,2, 2,0, -1},
        {2,4, 6,0, 7,0, 7,20, -1},
        {0,2, 2,0, 10,0, 12,2, 12,8, 10,10, 2,10, 0,12, 0,20, 12,20, -1},
        {0,0, 10,0, 12,2, 12,8, 10,10, 3,10, 10,10, 12,12, 12,18, 10,20, 0,20, -1},
        {0,0, 0,10, 2,12, 12,12, 12,0, 12,20, -1},
        {12,0, 0,0, 0,10, 10,10, 12,12, 12,18, 10,20, 0,20, -1},
        {11,0, 2,0, 0,2, 0,18, 2,20, 10,20, 12,18, 12,12, 10,10, 0,10, -1},
        {0,0, 12,0, 12,3, 4,13, 4,20, -1},
        {2,10, 0,8, 0,2, 2,0, 10,0, 12,2, 12,8, 10,10, 2,10, -1},
        {12,10, 2,10, 0,8, 0,2, 2,0, 10,0, 12,2, 12,18, 10,20, 1,20, -1}
    };
    const float scale = width / 106;
    x += scale;
    for (; *text; ++text) {
        if (*text == ':') {
            for (int k = 5; k <= 15; k += 10)
                DrawRectangleRec((Rectangle){x,y+(k-1)*scale,2*scale,2*scale},cyan);
            x += 6*scale;
        } else {
            const signed char *p = digit[*text-'0'];
            for (int part = 0; part < (*text=='8' ? 2 : 1); ++part) {
                float top = y + part*10*scale;
                for (int i = 0; p[i+2] >= 0; i += 2) {
                    Vector2 a = {x+p[i]*scale,top+p[i+1]*scale};
                    Vector2 b = {x+p[i+2]*scale,top+p[i+3]*scale};
                    DrawLineEx(a,b,3.2f*scale,alpha(cyan,24));
                    DrawLineEx(a,b,1.55f*scale,ink);
                    DrawCircleV(b,.77f*scale,ink);
                }
            }
            x += 16*scale;
        }
    }
}

static void chart(Grid *g, FcmRect r, const float *data, Color color, bool bars)
{
    int x=r.x,y=r.y,w=r.width,h=r.height;
    for (int i=0;i<=4;++i)
        DrawRectangle(x,y+h*i/4,w,1,alpha(wire,i==4 ? 255 : 130));
    for(int i=0;i<=8;++i) {
        DrawRectangle(x+w*i/8,y,1,h,alpha(wire,100));
        DrawRectangle(x+w*i/8,y+h-2,1,4,muted);
    }
    float peak=bars ? 1 : 33.333f;
    for(int i=0;i<FRAMES;i++) peak=fmaxf(peak,data[i]);
    float a=0,b=0;
    for(int i=FRAMES-g->samples;i<FRAMES;i++) {
        float u=x+w*i/(FRAMES-1.f);
        float val=data[(g->next+i)%FRAMES];
        float v=y+h-(h-3)*val/peak;
        if (bars && val != 0) line(u,y+h,u,v,1.3f,color);
        if (!bars && i>FRAMES-g->samples) {
            line(a,b,u,v,5,alpha(color,24));
            line(a,b,u,v,1.25f,color);
        }
        a=u; b=v;
    }
    DrawCircleGradient((Vector2){a,b},6,alpha(color,140),alpha(color,0));
    DrawCircle((int)a,(int)b,1.8f,ink);
}

static void caption(Type *t, FcmRect r, int y, const char *name, const char *value)
{
    spaced(t,name,r.x+12,y+2,13,.9f,muted);
    grid_right(t,value,r.x+r.width-12,y,16,ink);
}

static void system_panel(Grid *g, FcmRect r)
{
    Type *t=g->type;
    logo(g,r);
    int x=r.x+12,y=r.y+41,w=r.width-24,h=r.height-48;
    time_t now=time(NULL);
    struct tm local=*localtime(&now);
    char clock[12],date[40];
    strftime(clock,sizeof(clock),"%H:%M:%S",&local);
    strftime(date,sizeof(date),"%a   /   %d %b %Y",&local);
    int size=(int)fminf(w*.29f,h*.135f);
    float face=fminf(w,size*3.66f);
    clock_face(x,y+(size-20*face/106)/2,face,clock);
    label(t,date,x+1,y+size+1,15,muted);
    if (w>190) grid_right(t,"LOCAL",x+w,y+size+2,13,muted);
    for (int i=0;i<60;i++) {
        int length=i%5?4:8;
        DrawRectangle(x+i*(w-1)/60,y+size+30-length,2,length,i<=local.tm_sec?cyan:wire);
    }
    y+=size+48;
    int remaining=r.y+r.height-y;
    int step=remaining/3;
    caption(t,r,y,"CPU LOAD",g->ready?TextFormat("%.1f %%",100*(double)g->cpu):"--");
    int n=g->count>MAX_BARS ? 0 : (int)g->count;
    int footer=step>=108 && n ? 20 : 0;
    for(int i=0;i<n;i++) {
        int xx=x+w*i/n, width=w*(i+1)/n-w*i/n;
        if (width>4) width-=3;
        int steps=(step-36-footer)/4;
        for(int j=0;j<steps;j++)
            DrawRectangle(xx,y+24+4*(steps-j-1),width,2,
                          !g->ready || (j+.5f)/steps>g->cores[i] ? wire : j>=steps*.8f?amber:cyan);
    }
    if (footer) {
        if (label_width(t,g->chip,13)<w-74) label(t,g->chip,x,y+step-30,13,muted);
        grid_right(t,TextFormat("%d CPUs",n),x+w,y+step-30,13,muted);
    }
    y+=step;
    const double gb=1073741824.0;
    caption(t,r,y,"WIRED RAM",g->memory?TextFormat("%.2f GiB",g->wired/gb):"--");
    for(int i=0;i<36;i++) {
        int a=x+i*w/36, b=x+(i+1)*w/36;
        DrawRectangle(a,y+24,b-a-1,step/6,g->memory && (2*i+1)*g->memory<72*g->wired ? cyan : wire);
    }
    int bottom = y+29+step/6;
    label(t,g->memory?TextFormat("%.1f GiB  /  PHYSICAL",g->memory/gb):"UNAVAILABLE",x,bottom,13,muted);
    if (g->memory && step>=132) {
        caption(t,r,bottom+27,"ACTIVE",TextFormat("%.2f GiB",g->active/gb));
        caption(t,r,bottom+51,"COMPRESSED",TextFormat("%.2f GiB",g->compressed/gb));
    }
    y+=step;
    caption(t,r,y,"PROCESSES",g->processes?TextFormat("%d",g->processes):"--");
    y+=23;
    caption(t,r,y,"FRAME",TextFormat("%.2f ms",(double)g->frames[(g->next+FRAMES-1)%FRAMES]));
    chart(g,(FcmRect){x,y+26,w,r.y+r.height-y-40},g->frames,cyan,false);
}

static void orbit(Grid *g, FcmRect r)
{
    Vector2 center={r.x+r.width*.5f,r.y+r.height*.5f};
    float s=fminf(r.width,r.height)-3, radius=s*.46f;
    BeginBlendMode(BLEND_ADDITIVE);
    DrawTexturePro(g->globe.texture,(Rectangle){0,0,ORBIT,-ORBIT},
                   (Rectangle){center.x-s/2,center.y-s/2,s,s},(Vector2){0},0,WHITE);
    EndBlendMode();
    DrawRing(center,radius-1,radius,0,360,160,wire);
    for(int i=0;i<4;i++) {
        DrawRing(center,radius-2,radius,i*90+19,i*90+47,18,alpha(cyan,170));
        DrawRing(center,radius-5,radius-4,i*90+49,i*90+82,18,wire);
    }
    for(int i=0;i<80;i++) {
        float angle=i*PI/40, dx=cosf(angle),dy=sinf(angle);
        float m=radius-(i%10 ? 2 : 6);
        line(center.x+m*dx,center.y+m*dy,center.x+(radius+2)*dx,center.y+(radius+2)*dy,
             1,i%10?wire:ink);
    }
    float a=2*PI*(g->tick%900)/900.f-.75f;
    Vector2 marker={center.x+radius*cosf(a),center.y+radius*sinf(a)};
    DrawCircleGradient(marker,9,amber,alpha(amber,0));
    DrawCircleV(marker,2.2f,ink);
}

static const char *rate(double bytes)
{
    static const char *const units[]={"B/s","KiB/s","MiB/s","GiB/s","TiB/s","PiB/s","EiB/s"};
    int i=0;
    while (bytes>=1024 && i<6) { bytes/=1024; ++i; }
    return TextFormat(i ? "%.1f %s" : "%.0f %s",bytes,units[i]);
}

static void session_panel(Grid *g,FcmRect r)
{
    Type *t=g->type;
    GridInfo st=g->status;
    grid_heading(t,r,"WORLD VIEW","");
    int x=r.x+12,y=r.y+40,w=r.width-24;
    int orbit_h=(int)((r.height-78)*.59f);
    int legend = orbit_h > r.width+38 && w>180 ? 32 : 0;
    orbit(g,(FcmRect){r.x,y,r.width,orbit_h-legend});
    if (legend) {
        /* Longitude at the center of the orthographic projection. */
        int lon=(int)(g->tick%900)*4;
        if (lon>1800) lon-=3600;
        caption(t,r,y+orbit_h-legend,"MERIDIAN",TextFormat("%.1f %c",abs(lon)/10.0,lon<0?'W':'E'));
    }
    y+=orbit_h+6;
    DrawRectangle(x,y,w,1,wire);
    label(t,"LINK RX",x,y+7,13,cyan);
    grid_right(t,g->rates?rate(g->rx_rate):"--",x+w,y+7,13,ink);
    label(t,"LINK TX",x,y+24,13,amber);
    grid_right(t,g->rates?rate(g->tx_rate):"--",x+w,y+24,13,ink);
    y+=43;
    DrawRectangle(x,y,w,1,wire);
    y+=12;
    caption(t,r,y,st.lab?"REPAINT":"PTY I/O",TextFormat("%d FRAMES",g->samples));
    int bottom=r.y+r.height-57;
    chart(g,(FcmRect){x,y+25,w,bottom-y-25},g->in,cyan,true);
    if (!st.lab) {
        float peak=1;
        for(int i=0;i<FRAMES;i++) peak=fmaxf(peak,g->out[i]);
        for(int i=0;i<FRAMES;i++) {
            float n=g->out[(g->next+i)%FRAMES];
            if (n != 0) DrawRectangle(x+w*i/FRAMES,bottom+1,2,(int)(2+7*n/peak),amber);
        }
    }
    const char *a=st.lab ? "UPDATED" : "RX";
    const char *b=st.lab ? "GRID" : "TX";
    label(t,a,x,bottom+14,14,cyan);
    label(t,b,x,bottom+32,14,st.lab?muted:amber);
    grid_right(t,st.lab?TextFormat("%d CELLS",st.painted):TextFormat("%llu B",(unsigned long long)st.received),
               x+w,bottom+14,14,ink);
    grid_right(t,st.lab?TextFormat("%d CELLS",st.cols*st.rows):TextFormat("%llu B",(unsigned long long)st.sent),
               x+w,bottom+32,14,ink);
}

void grid_toggle_horizon(Grid *g)
{
    g->horizon = !g->horizon;
}

static void console_panel(Grid *g, FcmRect r, bool interactive)
{
    Type *t=g->type;
    GridInfo st=g->status;
    int x=r.x, y=r.y, w=r.width, h=r.height;
    band(y+4,x+16,x+165,y+33,x+16,x+145,alpha(cyan,40),alpha(cyan,4));
    line(x+15,y+11,x+22,y+17,2,cyan);
    line(x+22,y+17,x+15,y+23,2,cyan);
    DrawRectangle(x+25,y+22,9,2,cyan);
    spaced(t,st.lab?"INPUT LAB":st.alternate?"ALT SCREEN":"MAIN SHELL",x+42,y+8,17,1.6f,ink);
    line(x+166,y+4,x+146,y+34,1,cyan);
    spaced(t,"FCMCPUx",x+177,y+10,14,1.3f,ink);
    int key=x+w-87;
    bool hover=interactive && CheckCollisionPointRec(GetMousePosition(),(Rectangle){key,y+4,77,27});
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) grid_toggle_horizon(g);
    Color accent=g->horizon?cyan:muted;
    if (hover) bevel(key,y+5,73,24,5,wire,ground);
    DrawRing((Vector2){key+14,y+19},5,6,180,360,16,accent);
    DrawRectangle(key+5,y+19,18,1,accent);
    DrawRectangle(key+9,y+22,10,1,accent);
    label(t,"GRID",key+30,y+9,14,accent);
    DrawCircle(key+65,y+17,2,g->horizon?cyan:wire);
    const char *status=st.lab?"NO SHELL":st.smoke?"TEST":!st.pid?"WAITING":"LOCAL  /  BASH";
    if (st.notice) grid_message(t,key-9,y+5,st.notice,st.warning);
    else {
        Color tint=st.lab || st.smoke ? amber : ink;
        grid_right(t,status,key-12,y+10,14,tint);
        if (st.lab) stripes(NULL,key-34-(int)label_width(t,status,14),y+14,3,7,amber);
        int end=key-(st.lab?45:24)-(int)ceilf(label_width(t,status,14));
        if (g->horizon && end>x+342) {
            const char *metric=g->focus>=0 ? grid_measurement(g->lots[g->focus],g->bytes) :
                g->total>g->city_count ?
                TextFormat("%d-%d / %d DIRS",g->first+1,g->first+g->city_count,g->total) :
                TextFormat("%d DIR%s",g->total,g->total==1?"":"S");
            int start=x+262, length=(int)ceilf(label_width(t,metric,14));
            if (g->focus>=0 && g->lots[g->focus].address && end-start>length+142) {
                const char *at=TextFormat("LOT %02d",g->lots[g->focus].address);
                label(t,at,start,y+10,14,amber);
                start+=(int)ceilf(label_width(t,at,14))+17;
            }
            if (length<end-start) {
                label(t,metric,start,y+10,14,cyan);
                start+=length+17;
            }
            if (g->folder && end-start>28)
                shaped_label(t,g->folder,start,y+10,end-start,14,g->focus>=0?amber:muted,false);
        }
    }
    y+=h-24;
    DrawRectangle(x+3,y,w-6,1,wire);
    DrawCircleGradient((Vector2){x+18,y+11},7,alpha(cyan,130),alpha(cyan,0));
    DrawCircle(x+18,y+11,2,cyan);
    label(t,st.lab?"ASCII":TextFormat("PID  %d",st.pid),x+28,y+5,13,ink);
    label(t,TextFormat("%d x %d",st.cols,st.rows),x+106,y+5,13,muted);
    if (!st.lab) label(t,st.offset?TextFormat("%d LINES BACK",st.offset):
        TextFormat("HISTORY   %d / 1500",st.history),x+191,y+5,13,st.offset?amber:muted);
    grid_right(t,TextFormat("LAST REPAINT   %d CELLS",g->last_paint),x+w-18,y+5,13,muted);
}

void grid_panels(Grid *g, const FcmLayout *l, bool interactive)
{
    draw_plates(&g->mesh,l);
    system_panel(g,l->panels[FCM_SYSTEM]);
    session_panel(g,l->panels[FCM_NETWORK]);
    console_panel(g,l->panels[FCM_TERMINAL],interactive);
}

void grid_dimensions(FcmRect panel, int *cols, int *rows)
{
    int w = (panel.width - 16) * SCALE / CELL_W;
    int h = (panel.height - 66) * SCALE / CELL_H;
    *cols = w < 2 ? 2 : w > FCM_SURFACE_MAX / CELL_W ? FCM_SURFACE_MAX / CELL_W : w;
    *rows = h < 2 ? 2 : h > FCM_SURFACE_MAX / CELL_H ? FCM_SURFACE_MAX / CELL_H : h;
}

FcmRect grid_area(FcmRect panel, int cols, int rows)
{
    int w=(cols*CELL_W+1)/SCALE, h=rows*CELL_H/SCALE;
    return (FcmRect){panel.x+(panel.width-w)/2,panel.y+35+(panel.height-h-59)/2,w,h};
}

static void highlight(FcmRect area, int cols, FcmSpan selected, Color tint)
{
    for (int i = (int)selected.first; i < (int)selected.end;) {
        int n = cols - i % cols;
        if (n > (int)selected.end - i) n = (int)selected.end - i;
        DrawRectangle(area.x*SCALE + i%cols*CELL_W, area.y*SCALE + i/cols*CELL_H,
                      n*CELL_W, CELL_H, tint);
        i += n;
    }
}

void grid_present(Grid *g, FcmSurface *surface, FcmRect area, FcmSpan selected)
{
    /* Keep half-point widths on odd grids, preserving all 17 physical pixels. */
    rlPushMatrix();
    rlScalef(1.f/SCALE,1.f/SCALE,1);
    /* Both the opaque panorama and the text layer can share a draw batch.
     * Finish the batch before tinting selected text with straight alpha. */
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    if (g->horizon && !g->sky_dirty) {
        Texture2D sky = g->panorama.texture;
        Rectangle dest=panorama(area,g->status.cols);
        DrawTexturePro(sky,(Rectangle){0,0,sky.width,-sky.height},dest,(Vector2){0},0,WHITE);
        if (g->focus>=0) {
            Rectangle r=building(g->towers[g->focus],dest);
            /* Selection and glyphs cover the locator just like the towers. */
            Color copper={114,62,13,255};
            float length=fminf(13,fminf(r.width,r.height)*.33f);
            for (int i=0;i<4;++i) {
                float left=i%2 ? r.x+r.width : r.x;
                float top=i/2 ? r.y+r.height : r.y;
                line(left,top,left+(i%2 ? -length : length),top,2,copper);
                line(left,top,left,top+(i/2 ? -length : length),2,copper);
            }
            float x=r.x+r.width*.5f;
            DrawTriangle((Vector2){x-10,r.y-16},(Vector2){x,r.y-5},(Vector2){x+10,r.y-16},copper);
        }
    }
    /* At 1x a screen pixel center lands exactly on the boundary between
     * two texels. A half-texel shift samples the right texel consistently,
     * including on the half-point edges shared with grid_cell(). */
    if (GetRenderWidth() == GetScreenWidth()) rlTranslatef(-.5f,0,0);
    /* Block the city under the selection without changing cached glyphs. */
    if (g->horizon && !g->sky_dirty) highlight(area, g->status.cols, selected, ground);
    fcm_surface_draw(surface, area.x*SCALE, area.y*SCALE);
    EndBlendMode();
    highlight(area, g->status.cols, selected, alpha(cyan,72));
    rlPopMatrix();
}
