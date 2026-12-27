/* First light. All timing comes from the frame input, including in Studio
 * recordings. Persist only the animation clocks and the views already seen. */
#include "motion.h"
#include <math.h>
#include <string.h>

#define TAU 6.28318530718f
#define INTRO 1.4f
#define DOCK .46f
#define REVEAL .62f
#define DEPART .12f
#define FOCUS .58f
_Static_assert(VIEW_COUNT<=32, "motion history");

static float ease(float time, float begin, float end)
{
    float u=fminf(1,fmaxf(0,(time-begin)/(end-begin)));
    return u*u*(3-2*u);
}

static void flare(FcmCanvas *c, float x, float y, float r, uint32_t color, float a)
{
    for (int i=6; i>0; --i) fcm_circle(c,x,y,r*i,2*r*i,color,a/(i*i));
    fcm_circle(c,x,y,r*.58f,2*r,0xffffff,a);
    fcm_line(c,x-7*r,y,x+7*r,y,.8f,color,a*.48f);
    fcm_line(c,x,y-3*r,x,y+3*r,.8f,color,a*.4f);
}

/* Fixed seeds make the stars travel along the same rays at any frame rate. */
static void stars(FcmCanvas *c, const FcmTheme *t, float sec, float opacity)
{
    uint32_t seed=47;
    float coast=ease(sec,0,1.12f);
    for (int i=0; i<1650; ++i) {
        seed=1664525*seed+1013904223;
        float dx=(int)(seed&2047)-1024, dy=(int)((seed>>11)&1023)-512;
        float depth=(seed>>24)/255.f, scale=.73f+depth*(.34f*coast+sec*.044f);
        float x=600+dx*scale, y=203+dy*scale;
        if (x<-extra_width(c) || x>=VIEW_W+extra_width(c) || y<0 || y>=VIEW_H) continue;
        uint32_t color=i%5 ? t->text : t->accent;
        float a=opacity*(.18f+.7f*depth*depth);
        if (y>336 && y<462) a*=.25f+.75f*ease(fabsf(x-600),222,275);
        float trail=depth*(1-coast)*.035f;
        if (i%79==0) flare(c,x,y,1.15f,color,a);
        else if (depth>.56f) fcm_line(c,x,y,x-dx*trail,y-dy*trail,.92f,color,a);
        else fcm_dot(c,(int)x,(int)y,color,a);
    }
}

/* The armillary sphere flattens into the mark in the navigation bar.
 * Draw the far half of the satellite path behind the dark disk. */
static void emblem(FcmCanvas *c, const FcmTheme *t, float sec)
{
    float dock=ease(sec,INTRO,INTRO+DOCK-.04f);
    float open=ease(sec,-.16f,.61f), flatten=ease(sec,.92f,INTRO);
    float detail=open*(1-flatten);
    float x=600-535*dock, y=203-172*dock-42*sinf(dock*TAU*.5f);
    float r=12+(49+26*open)*(1-dock);
    float stroke=1.7f+1.5f*(1-dock);
    float a=-.39852245f, u=cosf(a), v=sinf(a);
    float orbit=r*1.718f, tilt=r*.46f*detail;
    float phase=TAU*(.3585f+1.5f*ease(sec,-.37f,1.34f));
    float tail=1.2f*(1-flatten);
    for (int half=0; half<2; ++half) {
        float px=0, py=0;
        for (int i=0; i<=88; ++i) {
            float angle=TAU*.5f*(1+half+i/88.f);
            float dx=orbit*cosf(angle), dy=tilt*sinf(angle);
            float bx=x+dx*u-dy*v, by=y+dx*v+dy*u;
            if (i) fcm_line(c,px,py,bx,by,half?stroke:1,t->accent,half?1:.45f);
            px=bx; py=by;
        }
        if (half) break;
        for (int i=1; i<=25; ++i)
            fcm_circle(c,x,y,r+2*i,3,t->secondary,(1-dock)*.29f*expf(-.15f*i));
        fcm_circle(c,x,y,r,2*r,t->background,1-dock);
        if (detail>0) {
            for (int i=1; i<=16; ++i)
                fcm_arc(c,x,y,r-2*i,-3.14f,2.95f,2,t->secondary,detail*.38f*expf(-i*.16f));
            for (int i=0; i<12; ++i) {
                float angle=TAU*i/12+sec*.55f;
                if (cosf(angle)<0) continue;
                for (int j=0; j<=38; ++j) {
                    float b=TAU*(j/76.f-.25f);
                    float dx=r*sinf(angle)*cosf(b), dy=r*sinf(b);
                    float bx=x+dx*u-dy*v, by=y+dx*v+dy*u;
                    if (j) fcm_line(c,px,py,bx,by,1,t->secondary,.48f*detail);
                    px=bx; py=by;
                }
            }
            for (int i=-4; i<=4; ++i) {
                float dy=r*sinf(i*TAU/20), dx=r*cosf(i*TAU/20);
                fcm_line(c,x-dx*u-dy*v,y-dx*v+dy*u,x+dx*u-dy*v,y+dx*v+dy*u,
                         1,t->secondary,.48f*detail);
            }
        }
        fcm_circle(c,x,y,r,stroke,t->accent,1);
        fcm_arc(c,x,y,r-4,phase,.83f,1,t->text,detail);
    }
    for (int i=30; i>=0; --i) {
        float b=phase-tail*i/30;
        float dx=orbit*cosf(b), dy=tilt*sinf(b);
        if (dy<0 && dx*dx+dy*dy<r*r && detail>.5f) continue;
        float bx=x+dx*u-dy*v, by=y+dx*v+dy*u;
        if (i) fcm_circle(c,bx,by,2,4,t->highlight,(1-flatten)*(1-i/30.f));
        else {
            float radius=3+3*(1-dock);
            fcm_circle(c,bx,by,radius,2*radius,t->highlight,1);
            flare(c,bx,by,radius,t->highlight,1-dock);
        }
    }
}

static void opening(FcmCanvas *c, const FcmTheme *t, float sec)
{
    float fade=1-ease(sec,1.13f,INTRO);
    float span=ease(sec,0,.67f);
    fcm_box(c,-BLEED,0,VIEW_W+2*BLEED,VIEW_H,0,t->background,t->background,1);
    stars(c,t,sec,1);
    for (int i=0; i<120; ++i) {
        float a=i*TAU/120, dx=cosf(a), dy=sinf(a);
        float r=141-19*span, end=r+(i%10 ? 3 : 10);
        fcm_line(c,600+dx*r,203+dy*r,600+dx*end,203+dy*end,1,t->muted,
                 fade*(i%10?.5f:1)*ease(sec+.13f,0,.35f));
    }
    for (int i=0; i<4; ++i) {
        float a=i*TAU/4+sec*.41f;
        fcm_arc(c,600,203,114,a,span*1.1f,1,t->secondary,.62f*fade);
        fcm_arc(c,600,203,111,-a,.14f,2,t->accent,fade);
    }
    for (int side=-1; side<=1; side+=2) {
        float x=600+side*160;
        fcm_line(c,x,203,x+side*span*262,203,1,t->secondary,.6f*fade);
        for (int i=0; i<21; ++i) {
            float mark=x+side*i*13, length=i%5 ? 2 : 6;
            fcm_line(c,mark,203-length,mark,203+length,1,t->muted,
                     .72f*fade*ease(span*21,i,i+1));
        }
        flare(c,x+side*span*262,203,1.6f,t->accent,fade);
    }
    emblem(c,t,sec);
    const char title[]="OBSERVATORY";
    for (int i=0; title[i]; ++i) {
        float u=ease(sec,.11f+i*.027f,.46f+i*.027f);
        char letter[]={title[i],0};
        fcm_label(c,590.4f+(i-5)*(47-5*u),364+12*(1-u),32,2.45f,0,
                  fcm_mix(t->background,t->text,u*fade),letter);
    }
    /* A travelling light, not a network progress estimate. */
    float light=ease(sec,.14f,1.28f);
    for (int i=0; i<45; ++i) {
        int h=i%11 ? 3 : 7;
        float d=fabsf(i-44*light);
        fcm_box(c,445+7*i,437-h/2,3,h,0,t->accent,t->accent,span*fade*(.26f+.74f*expf(-d*.32f)));
    }
    flare(c,446+308*light,437,2.4f,t->highlight,span*fade);
}

bool motion_intro(FcmStage *s, Motion *m, const FcmTheme *t, bool disabled)
{
    if (m->seen || disabled || s->input.touch.pressed) return false;
    m->seconds+=s->elapsed;
    if (m->seconds>=INTRO) return false;
    fcm_profile(s,"First light");
    opening(&s->canvas,t,m->seconds);
    return true;
}

/* A shrinking box filter over the native RGB565 image. Three 16-bit lanes
 * hold the exact channel sums for up to 31 x 31 samples. Keep only the
 * source rows still needed by the sliding window; never blur a prior frame. */
static uint64_t lanes(uint16_t pixel)
{
    return ((uint64_t)(pixel>>11)<<32) | ((uint64_t)(pixel&0x7e0)<<11) | (pixel&31);
}

typedef struct { int x,y,w,h; } Rect;

static void focus(FcmCanvas *c, Rect area, float blur)
{
    enum { MAX_R=MAX_SCALE==3 ? 15 : 6*MAX_SCALE, MAX_W=(VIEW_W+BLEED)*MAX_SCALE };
    int radius=(int)ceilf(blur*fminf(MAX_R,6*density(c)));
    if (!radius) return;
    int left=raster_x(c,area.x), top=raster_y(c,area.y);
    int end=area.x+area.w==VIEW_W ? c->frame.width : raster_x(c,area.x+area.w);
    int width=end-left, height=raster_y(c,area.y+area.h)-top;
    unsigned side=2*radius+1, weight=(unsigned)(65536*blur/(side*side));
    unsigned keep=65536-weight*side*side;
    size_t stride=c->frame.stride;
    uint16_t *source=c->frame.pixels+top*stride+left;
    uint16_t saved[MAX_R+1][MAX_W];
    uint64_t columns[MAX_W+2*MAX_R], *col=columns+MAX_R;
    for (int i=0; i<width; ++i) col[i]=lanes(source[i])*(radius+1);
    for (int j=1; j<=radius; ++j)
        for (int i=0; i<width; ++i) col[i]+=lanes(source[j*stride+i]);
    for (int j=0; j<height; ++j) {
        uint16_t *row=source+j*stride;
        if (j) {
            const uint16_t *add=source+(j+radius<height ? j+radius : height-1)*stride;
            const uint16_t *drop=saved[j<=radius ? 0 : j%(radius+1)];
            for (int i=0; i<width; ++i) col[i]+=lanes(add[i])-lanes(drop[i]);
        }
        memcpy(saved[j%(radius+1)],row,width*sizeof *row);
        for (int i=1; i<=radius; ++i) {
            col[-i]=col[0];
            col[width-1+i]=col[width-1];
        }
        uint64_t sum=0;
        for (int i=-radius; i<radius; ++i) sum+=col[i];
        for (int i=0; i<width; ++i) {
            sum+=col[i+radius];
            unsigned p=row[i];
            unsigned r=(unsigned)(sum>>32)*weight+(p>>11)*keep+32768;
            unsigned g=(unsigned)((sum>>16)&65535)*weight+((p>>5)&63)*keep+32768;
            unsigned b=(unsigned)(sum&65535)*weight+(p&31)*keep+32768;
            row[i]=(uint16_t)(((r>>16)<<11)|((g>>16)<<5)|(b>>16));
            sum-=col[i-radius];
        }
    }
}

static void cover(FcmCanvas *c, Rect r, uint32_t color, float alpha)
{
    if (r.x+r.w==VIEW_W) r.w+=BLEED;
    if (!r.x) { r.x-=BLEED; r.w+=BLEED; }
    fcm_box(c,r.x,r.y,r.w,r.h,0,color,color,alpha);
}

/* Trace the rails, then reveal the live card behind a feathered scan line. */
static void panel(FcmCanvas *c, const FcmTheme *t, int x, int width, float time)
{
    if (time>=.55f) return;
    float u=ease(time,.06f,.53f), ink=ease(time,0,.13f)*(1-ease(time,.36f,.55f));
    int edge=62+(int)(u*449);
    /* Stars and the outer glow of chart markers can reach past the rails. */
    int start=x==40 ? 0 : x, end=x+width==1160 ? VIEW_W : x+width;
    if (edge<473) cover(c,(Rect){start,edge,end-start,473-edge},t->background,1);
    for (int i=0; i<38; i+=2)
        if (edge-i<=473 && edge-i>=64)
            cover(c,(Rect){start,edge-i-2,end-start,2},t->background,1-i/38.f);
    int y=edge<68 ? 68 : edge<467 ? edge : 467;
    int left=x+5, right=x+width-6;
    float reach=(right-left)*ease(time,0,.18f);
    fcm_line(c,left,68,left+reach,68,1,t->accent,ink*.8f);
    fcm_line(c,left,68,left,y,1,t->secondary,ink);
    fcm_line(c,right,68,right,y,1,t->secondary,ink);
    fcm_line(c,right,y,right-reach,y,1,t->accent,ink*.6f);
    flare(c,left,y,1.8f,t->accent,ink);
    flare(c,right,y,1.8f,t->accent,ink);
}

/* Use the real hit rectangles so the stagger follows each instrument's
 * controls, including optional buttons, without duplicating their layout. */
static void button(FcmCanvas *c, const FcmTheme *t, Rect r, float time)
{
    float u=ease(time,0,.24f);
    if (u>=1) return;
    cover(c,r,t->background,1-u);
    float mid=r.x+r.w*.5f, half=(r.w*.5f-5)*ease(time,0,.16f);
    float ink=4*u*(1-u);
    for (int side=-1; side<=1; side+=2) {
        float y=r.y+r.h*.5f+side*(r.h*.5f-6);
        fcm_line(c,mid-half,y,mid+half,y,1,t->accent,ink);
        fcm_line(c,mid+side*half,y,mid+side*half,y-7*side,1,t->accent,ink);
    }
}

/* Left and right edges of the central column, and the part containing the
 * actual picture. Keep controls, captions and loading messages in focus. */
typedef struct { int left,right; Rect picture; } Layout;

static Layout layout(Instrument view)
{
    switch (view) {
    case SITE_VIEW: return (Layout){363,739,{368,80,364,324}};
    case PAD_VIEW: case FLEET_VIEW: case NETWORK_VIEW: case DISH_VIEW:
        return (Layout){395,807,{395,95,412,325}};
    case PLAN_VIEW: return (Layout){395,807,{439,177,326,222}};
    case BRIEF_VIEW: case PLAN_EMPTY: return (Layout){395,807,{0}};
    case WEATHER_VIEW: return (Layout){397,870,{397,62,473,411}};
    case EARTH_VIEW: return (Layout){379,VIEW_W,{586,62,409,411}};
    case GROUND_VIEW: return (Layout){379,VIEW_W,{389,108,766,316}};
    case PASS_VIEW: return (Layout){379,VIEW_W,{379,99,821,324}};
    case CHART_VIEW: return (Layout){379,VIEW_W,{379,110,821,319}};
    case PLANE_VIEW: return (Layout){379,VIEW_W,{384,116,772,304}};
    case WATERFALL_VIEW: return (Layout){379,VIEW_W,{389,103,765,290}};
    case SPECTRUM_VIEW: return (Layout){379,VIEW_W,{434,111,692,250}};
    case FLIGHT_VIEW: return (Layout){379,VIEW_W,{427,132,681,253}};
    case DOPPLER_VIEW: case SOLAR_VIEW: case WIND_VIEW: case KP_VIEW: case XRAY_VIEW:
        return (Layout){379,VIEW_W,{449,130,641,261}};
    default: return (Layout){379,VIEW_W,{0}};
    }
}

static void reveal(FcmStage *s, const Motion *m, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    Instrument v=m->active;
    Layout l=layout(v);
    /* Start the viewer as the emblem leaves the center. On later visits
     * a new instrument is already visible under the finger on press. */
    float time=m->seconds;
    float light=m->docking ? ease(time,0,.25f) : .48f+.52f*ease(time,0,.22f);
    if (l.picture.w && light>0) focus(c,l.picture,1-ease(m->focus,.11f,FOCUS));
    if (time>=REVEAL) return;
    if (v==PASSES_VIEW || v==DETAILS_VIEW || v==SCALES_VIEW || v==BRIEF_VIEW)
        panel(c,t,l.left,(l.right==VIEW_W ? 1160 : l.right)-l.left,time-.06f);
    else cover(c,(Rect){l.left,62,l.right-l.left,411},t->background,1-light);
    panel(c,t,40,l.left-40,time);
    if (l.right<VIEW_W) panel(c,t,l.right,1160-l.right,time-.07f);
    cover(c,(Rect){914,0,286,62},t->background,1-ease(time,.1f,.32f));
    cover(c,(Rect){354,473,596,67},t->background,1-ease(time,.13f,.35f));
    if (m->docking) {
        cover(c,(Rect){0,0,914,62},t->background,1-ease(time+DEPART,.15f,.38f));
        cover(c,(Rect){0,473,354,67},t->background,1-ease(time,.15f,.38f));
        button(c,t,(Rect){950,473,250,67},time-.32f);
    }
    for (int i=0; i<s->count; ++i) {
        const FcmRegion *r=&s->regions[i];
        bool tabs=m->docking && r->y==4 && r->h==56;
        bool lower=r->y>=473 && r->x>=354 && r->x<950;
        bool viewer=r->x>=l.left && r->x+r->w<=l.right && r->y>=62 && r->y<470 &&
                    r->h>=32 && r->h<=55 && r->w<=210;
        if (tabs || lower || viewer) {
            float delay=viewer ? .04f+r->x*.00011f : .08f+r->x*.00026f;
            button(c,t,(Rect){r->x,r->y,r->w,r->h},time-delay);
        }
    }
    if (m->docking && time+DEPART<DOCK) {
        float elapsed=time+DEPART;
        cover(c,(Rect){0,0,92,59},t->background,1-ease(elapsed,DOCK-.04f,DOCK));
        if (elapsed<.27f) stars(c,t,elapsed+INTRO,1-ease(elapsed,0,.27f));
        emblem(c,t,elapsed+INTRO);
    }
}

/* Some observations arrive several frames after their controls. Let those
 * controls finish their original entrance while the new plot sharpens. */
static bool loaded(Instrument before, Instrument after)
{
    switch (before) {
    case SIGNAL_WAIT: return after==WATERFALL_VIEW || after==SPECTRUM_VIEW;
    case SCOPE_WAIT: return after==SOLAR_VIEW || after==WIND_VIEW;
    case HISTORY_WAIT: return after==KP_VIEW || after==XRAY_VIEW;
    case FLIGHT_WAIT: return after==FLIGHT_VIEW;
    case PLAN_EMPTY: return after==PLAN_VIEW;
    default: return false;
    }
}

bool motion_reveal(FcmStage *s, Motion *m, const FcmTheme *t, Instrument view, bool disabled)
{
    uint32_t bit=1u<<view;
    FcmStageTouch touch=s->input.touch;
    if (!m->seen) {
        m->docking=true;
        m->seconds=m->focus=m->seconds-INTRO-DEPART;
        if (touch.pressed) disabled=true;
    } else if (m->active!=view) {
        Instrument prev=m->active;
        m->docking=false;
        m->focus=0;
        if ((m->seen&bit) || loaded(view,prev)) disabled=true;
        else if (loaded(prev,view)) {
            m->seconds+=s->elapsed;
            if (touch.pressed) disabled=true;
        } else if (view==DISH_VIEW || view==PLANE_VIEW ||
                   (view==EARTH_VIEW && prev==GROUND_VIEW) ||
                   (view==WATERFALL_VIEW && prev==SPECTRUM_VIEW) ||
                   (view==SPECTRUM_VIEW && prev==WATERFALL_VIEW)) m->seconds=REVEAL;
        else m->seconds=0;
    } else {
        if (m->seconds>=REVEAL && m->focus>=FOCUS) return false;
        m->seconds+=s->elapsed;
        m->focus+=s->elapsed;
        if (touch.pressed && (!s->previous.pressed || s->previous.x!=touch.x ||
                             s->previous.y!=touch.y)) disabled=true;
    }
    m->active=view;
    m->seen|=bit;
    if (disabled || view==STILL_VIEW) m->seconds=m->focus=REVEAL;
    if (m->seconds>=REVEAL && m->focus>=FOCUS) return false;
    if (s->count<FCM_STAGE_REGIONS) fcm_profile(s,"Focus");
    reveal(s,m,t);
    return true;
}
