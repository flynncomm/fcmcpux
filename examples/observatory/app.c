/* FCMCPUx Observatory. Orbit and Scope use SGP4. Signal replays e-CALLISTO.
 * Weather uses timestamped NOAA products and a computed solar position.
 * Sky uses the offline J2000 catalog described in SKY.md. */
#include "app.h"
#include "gazetteer.h"
#include "missions.h"
#include "motion.h"
#include "observer.h"
#ifdef OBSERVATORY_RELEASE
#include "preferences.h"
#endif
#include "scope.h"
#include "solar_radio.h"
#include "weather.h"
#ifdef FCM_GLOBE_VULKAN
#include "android/globe.h"
#endif
#include <math.h>
#include <stdio.h>

#if !FCM_APP_WEATHER
#error "Observatory requires the weather service in fcm.json"
#endif

#define TURN 6.283185307179586
#define TAU ((float)TURN)
#define WHITE 0xf6fcff
#define DEG (TAU/360)
typedef struct {
    float lon, lat;
    int layer;
    bool pinned;
    GlobeSpin spin;
} MapView;

typedef struct {
    SolarRadio signal;
    Site earth;
    GlobeSpin spin;
    int page;
    Tracking tracking;
    float orbit_speed;
    Scope scope;
    WeatherDetail detail;
    LaunchView launch;
    NetworkView network;
    bool ready, manual;
    FcmSpring tab;
    MapView map;
    SkyView chart;
    Site site;
    SiteEditor editor;
    Motion motion;
    /* Previous static frame. Never persist a framebuffer or service pointer. */
    bool settled, remote, studio;
    unsigned theme, minute, second, generation, failed, request, controls;
    float scale;
} Observatory;

static const unsigned char land[] = {
#include "land.inc"
};
_Static_assert(sizeof land == 512 * 256 / 8, "earth map size");

static float limit(float a, float lo, float hi) { return fminf(hi, fmaxf(lo, a)); }

static void type(FcmCanvas *c, float x, float y, float h, uint32_t ink, const char *text)
{
    fcm_label(c,x,y,h,h < 14 ? 1.45f : h * .112f,h < 14 ? 1.6f : .5f,ink,text);
}

static void disc(FcmCanvas *c, float x, float y, float r, uint32_t rgb, float a)
{
    fcm_circle(c,x,y,r,2*r,rgb,a);
}

static void beacon(FcmCanvas *c, float x, float y, float r, uint32_t color)
{
    for (int i = 7; i > 1; --i) disc(c,x,y,r*i,color,.5f/i);
    disc(c,x,y,r,color,1);
    disc(c,x,y,r*.5f,WHITE,1);
}

static void hair(FcmCanvas *c, int x, int y, int w, uint32_t color, float a)
{
    fcm_box(c,x,y,w,1,0,color,color,a);
}

static void backdrop(FcmCanvas *c, const FcmTheme *t)
{
    uint32_t seed = 17;
    for (int i = 0; i < 1300; ++i) {
        seed = seed * 1664525u + 1013904223u;
        int x = 356 + (int)(seed % (841+extra_width(c))), y = 62 + (int)((seed >> 16) % 410);
        float a = (float)(seed & 63)/90 * limit((x-356)/320.f,0,1);
        fcm_dot(c,x,y,i % 2 ? t->muted : t->text,a);
        if (i % 73 == 0) {
            hair(c,x-2,y,5,t->muted,a*.6f);
            fcm_box(c,x,y-2,1,5,0,t->muted,t->muted,a*.6f);
        }
    }
}

static bool is_land(int u, int v)
{
    unsigned col = (unsigned)u & 511u;
    return (unsigned)v < 256 && (land[v*64 + col/8] & (1u << (col & 7)));
}

typedef struct {
    int layer;
    bool visible;
    float east, north, forward;
} Overlay;

static uint32_t heat(int layer, float u)
{
    static const uint32_t colors[2][5] = {
        {0x036577,0x03eb92,0xbaff3a,0xffb03e,0xff437e},
        {0x6d47bf,0xfd6486,0xff8135,0xffd241,0xffffee}
    };
    u = limit(u,0,1)*4;
    int i = u>=4 ? 3 : (int)u;
    return fcm_mix(colors[layer][i],colors[layer][i+1],u-i);
}

static uint32_t weather_pixel(const Weather *w, const Overlay *map, uint32_t base,
                              float u, float v, float light)
{
    /* Separate the gold day/night boundary from the model color scale. */
    float edge = fabsf(light);
    if (edge<.08f) {
        float glow = 1-edge/.08f;
        base = fcm_mix(base,0xffb661,glow*glow*.72f);
    }
    if (!map->visible || map->layer==SURFACE) return base;
    float value = weather_sample(w,map->layer,(u-256)*(360.f/512), (128-v)*(360.f/512));
    if (!(value>0)) return base;
    float level = map->layer==AURORA ? sqrtf(value*.01f) : value/30;
    return fcm_mix(base,heat(map->layer,level),fminf(.95f,value*.19f+.08f));
}

/* Orthographic globe. Use screen-space derivatives of longitude to fade
 * the grid toward the poles, and the limb normal for the atmosphere. */
static void earth(FcmCanvas *c, const FcmTheme *t, int cx, int cy, int r, float lon, float tilt,
                  const Weather *weather, const Overlay *map)
{
    float sn = sinf(tilt), cs = cosf(tilt);
    uint32_t water = fcm_mix(t->background,t->secondary,.105f);
    uint32_t coast = fcm_mix(t->accent,WHITE,.32f);
    int radius = raster_y(c,r), center_x = raster_x(c,cx), center_y = raster_y(c,cy);
#ifdef FCM_GLOBE_VULKAN
    GlobeParams params = {
        .radius=radius, .layer=!map ? -1 : map->visible ? map->layer : SURFACE,
        .longitude=lon, .sine=sn, .cosine=cs,
        .east=map ? map->east : 0, .north=map ? map->north : 0, .forward=map ? map->forward : 0,
        .water=water, .coast=coast, .secondary=t->secondary, .accent=t->accent, .background=t->background
    };
    bool pending = globe_submit(weather->gpu,&params,weather,land);
#endif
    /* The outer 14 rings round to alpha <= 2/256, which cannot move
     * even a six-bit channel by half a step. */
    for (int i = 38; i > 0; --i) {
        float a = .25f * expf(-i*.085f);
        fcm_circle(c,cx,cy,r+i,2,t->secondary,a);
    }
#ifdef FCM_GLOBE_VULKAN
    const uint16_t *disk = pending ? globe_finish(weather->gpu) : NULL;
#endif
    /* Unlike canvas strokes, the globe writes directly to the frame. Sample
     * the projection, illumination and weather at every physical pixel. */
    for (int j = -radius; j <= radius; ++j) {
        float y = -(float)j/radius, q = fmaxf(0,1-y*y);
        int w = (int)(radius * sqrtf(q));
        uint16_t *row = c->frame.pixels + (center_y+j)*c->frame.stride + center_x;
#ifdef FCM_GLOBE_VULKAN
        if (disk) {
            /* Both paths use the same silhouette, including the two poles. */
            const uint16_t *src = disk + (j+radius)*(2*radius+1) + radius;
            memcpy(row-w,src-w,(2*w+1)*sizeof *row);
            continue;
        }
#endif
        /* Points mirrored across the vertical axis share depth and latitude.
         * Keep a separate light, surface and weather sample at each point. */
        for (int off = 0; off <= w; ++off) {
            float dx = (float)off/radius, z = sqrtf(fmaxf(0,q-dx*dx));
            float north = y*cs+z*sn, forward = z*cs-y*sn;
            float delta = atan2f(dx,forward);
            float v = 128 - asinf(limit(north,-1,1)) * (512/TAU);
            float gy = fabsf(v*(24.f/512)-roundf(v*(24.f/512)));
            float limb = 1-z;
            int lat = (int)v;
            for (int left=0; left<(off ? 2 : 1); ++left) {
                float x = left ? -dx : dx;
                float u = 256 + ((left ? -delta : delta) + lon) * (512/TAU);
                int col = (int)floorf(u);
                float sun = limit(.42f-.53f*x+.48f*y+.1f*z,0,1);
                float light = 0;
                if (map) {
                    light = map->east*x + map->north*north + map->forward*forward;
                    sun = .12f + .7f*limit(light+.15f,0,1);
                }
                bool dry = is_land(col,lat);
                uint32_t rgb = fcm_mix(water,t->secondary,.23f*sun*sun+.27f*limb*limb);
                if (dry) {
                    bool edge = !is_land(col+1,lat) || !is_land(col-1,lat) ||
                                !is_land(col,lat+1) || !is_land(col,lat-1);
                    float du = u - floorf(u) - .5f, dv = v - lat - .5f;
                    float dot = limit(1.25f-4*(du*du+dv*dv),0,1);
                    dot = .55f + (dot-.55f)*limit(z*(1-north*north)*1.65f,0,1);
                    uint32_t base = fcm_mix(t->secondary,t->accent,sun);
                    rgb = fcm_mix(rgb,base,.23f+sun*.23f+dot*.38f);
                    if (edge) rgb = fcm_mix(rgb,coast,.18f+.37f*sun);
                }
                float gx = fabsf(u*(24.f/512)-roundf(u*(24.f/512)));
                float grid = limit(1-34*fminf(gx,gy),0,1);
                rgb = fcm_mix(rgb,t->accent,grid*(dry?.17f:.33f)*z);
                rgb = fcm_mix(rgb,t->accent,(.48f+sun*.47f)*limb*limb*limb);
                if (map) {
                    rgb = fcm_mix(t->background,rgb,.43f+.44f*sun+limb*.16f);
                    rgb = weather_pixel(weather,map,rgb,u,v,light);
                }
                row[left ? -off : off] = fcm_rgb565(rgb);
            }
        }
    }
    fcm_circle(c,cx,cy,r,1.75f,t->accent,.9f);
    if (!map) fcm_arc(c,cx,cy,r+1,-3.05f,1.9f,2,WHITE,.62f);
}

enum { EARTH_X=795, EARTH_Y=265 };
static const Site initial_earth={.27*360/TURN,.25*360/TURN,true};

static int orbit_radius(const FcmStage *s)
{
    return (int)roundf(158*limit(s->scale,.78f,1.12f));
}

/* Decide whether to open the editor before drawing the page beneath it. */
static void orbit_input(FcmStage *s, Observatory *o)
{
    if (fcm_region(s,"Find satellite",995,91,154,45)&FCM_PRESS) {
        Ground p=o->tracking.current.ground;
        o->earth=(Site){p.lat,p.lon,true};
        o->manual=true;
        o->spin=(GlobeSpin){0};
    }
    int r=orbit_radius(s);
    int ev=fcm_region(s,"Earth",EARTH_X-r,EARTH_Y-r,2*r+1,2*r+1);
    Site center=o->earth;
    int action=globe_spin(s,ev,&o->spin,&center,EARTH_X,EARTH_Y,r);
    if (action==GLOBE_TURN) {
        o->earth=center;
        o->manual=true;
    }
    if (action==GLOBE_PICK || (fcm_region(s,"Use center",995,402,154,50)&FCM_PRESS)) {
        site_open(&o->editor,o->site);
        site_fill(&o->editor,center,SITE_WORLD,"ORBIT AIM","TAP OR DRAG TO MOVE");
        return;
    }
    if (o->manual && (fcm_region(s,"Auto spin",430,402,143,50)&FCM_PRESS)) o->manual=false;
    if (!o->manual && !o->spin.grabbed)
        o->earth.lon=remainder(o->earth.lon+.058*360/TURN*fcm_advance(s,0,0),360);
}

static void site_marker(FcmCanvas *c, Site site, float lon, float lat, int cx, int cy, int r)
{
    float a=(float)site.lon*DEG-lon, b=(float)site.lat*DEG;
    float north=sinf(b), forward=cosf(b)*cosf(a);
    if (north*sinf(lat)+forward*cosf(lat)>0) {
        float x=cx+r*cosf(b)*sinf(a), y=cy+r*(forward*sinf(lat)-north*cosf(lat));
        beacon(c,x,y,3,0xc699ff);
        fcm_circle(c,x,y,7,1.5f,WHITE,1);
    }
}

/* The satellite paths pass behind these labels at larger globe sizes. */
static void orbit_label(FcmCanvas *c, const FcmTheme *t, float x, int y, int size,
                        uint32_t ink, const char *label)
{
    fcm_label(c,x,y,size,4,1.6f,t->background,label);
    type(c,x,y,size,ink,label);
}

static void globe(FcmStage *s, Observatory *o, const FcmTheme *t, const Weather *weather)
{
    FcmCanvas *c = &s->canvas;
    int r=orbit_radius(s);
    float longitude=(float)o->earth.lon*DEG, tilt=(float)o->earth.lat*DEG;
    fcm_profile(s,"Orbit globe");
    for (int i = 0; i < 180; ++i) {
        float a = TAU*i/180, dx = cosf(a), dy = sinf(a);
        int len = i%15==0 ? 10 : i%5==0 ? 5 : 2;
        fcm_line(c,795+dx*193,265+dy*193,795+dx*(193+len),265+dy*(193+len),
                 1,t->muted,i%15 ? .38f : .85f);
    }
    float lon,lat;
    subsolar(o->tracking.at/60,&lon,&lat);
    Overlay light={0,false,cosf(lat)*sinf(lon-longitude),sinf(lat),cosf(lat)*cosf(lon-longitude)};
    earth(c,t,EARTH_X,EARTH_Y,r,longitude,tilt,weather,&light);
    Nearby cities[PLACE_ROWS];
    int count=o->manual ? place_cities(c,o->earth,EARTH_X,EARTH_Y,r,cities) : 0;
    tracking_globe(c,&o->tracking,t,o->earth,EARTH_X,EARTH_Y,r);
    fcm_box(c,995,91,154,45,8,t->panel,t->panel,1);
    type(c,1010,108,10,t->text,"FIND SATELLITE");
    if (o->site.active) site_marker(c,o->site,longitude,tilt,EARTH_X,EARTH_Y,r);
    globe_sight(c,t,EARTH_X,EARTH_Y,o->spin.centered);
    orbit_label(c,t,431,91,10,t->muted,o->manual?"EARTH / MANUAL":"EARTH / AUTO");
    orbit_label(c,t,431,113,11,o->spin.centered?t->highlight:t->accent,
                o->spin.centered?"ON TARGET":o->spin.coasting?"TOUCH TO STOP":"DRAG TO SPIN");
    orbit_label(c,t,431,134,10,t->text,o->spin.coasting?"OR USE CENTER":
                o->spin.grabbed && o->spin.moved?"LIFT AT CENTER":"TAP TO LOCATE");
    char buf[40];
    if (o->manual) {
        if (count) {
            double km=cities[0].km;
            snprintf(buf,sizeof buf,km<1?"NEAREST / %.0f M":"NEAREST / %.0f KM",km<1?1000*km:km);
            orbit_label(c,t,431,353,10,t->muted,buf);
            const char *name=place_name(cities[0].place);
            snprintf(buf,sizeof buf,strlen(name)>21?"%.18s...":"%s",name);
            orbit_label(c,t,431,375,10,t->accent,buf);
        }
        fcm_box(c,430,402,143,50,8,t->panel,t->panel,1);
        type(c,452,421,12,t->text,"AUTO SPIN");
    }
    snprintf(buf,sizeof buf,"%.3f %c",fabs(o->earth.lat),o->earth.lat<0?'S':'N');
    orbit_label(c,t,1147-fcm_text_width(buf,12,1.6f),350,12,t->text,buf);
    snprintf(buf,sizeof buf,"%.3f %c",fabs(o->earth.lon),o->earth.lon<0?'W':'E');
    orbit_label(c,t,1147-fcm_text_width(buf,12,1.6f),374,12,t->text,buf);
    fcm_box(c,995,402,154,50,8,t->accent,t->accent,1);
    type(c,1017,421,12,t->background,"USE CENTER");
}

/* Weather uses wall time, independently of replay and its speed. */
static const uint32_t station_ink[] = {0x98abc1,0x35edb7,0xe7f7ff,0xff7b50,0xd899ff};
static const char *const conditions[] = {"METAR","RAIN","SNOW/ICE","T-STORM","FOG/MIST"};

static void utc_label(char *buf, size_t capacity, const char *label, unsigned at)
{
    snprintf(buf,capacity,"%s%02u:%02u UTC",label,at/60%24,at%60);
}

static void activity(FcmStage *s, const FcmTheme *t, const Weather *w, int product)
{
    FcmCanvas *c = &s->canvas;
    char buf[40];
    bool xray = product==XRAY;
    type(c,888,90,10,t->accent,xray ? "GOES X-RAY / 0.1-0.8 NM >" : "PLANETARY KP / EST. >");
    const char *state = weather_status(w,product);
    if (weather_available(w,product)) {
        if (xray) {
            /* Flux level in the long GOES band, not a flare event or peak. */
            char band;
            unsigned flux=w->flux[359], unit=xray_unit(flux,&band);
            snprintf(buf,sizeof buf,"%c%u.%u",band,flux/unit,(flux/(unit/10))%10);
        } else snprintf(buf,sizeof buf,"%.2f",w->kp[359]/3.0);
        type(c,887,119,31,t->text,buf);
        utc_label(buf,sizeof buf,"",w->at[product]);
        type(c,1050,133,10,t->muted,buf);
        if (state) type(c,1050,114,10,t->highlight,state);
    } else type(c,888,129,13,t->highlight,state);

    /* One sample per minute. Leave data gaps blank. */
    int steps = xray ? 4 : 3;
    for (int i=0; i<=steps; ++i) hair(c,888,172+i*66/steps,258,t->muted,.23f);
    for (int i=0; i<=6; ++i)
        fcm_box(c,888+43*i,172,1,67,0,t->muted,t->muted,.21f);
    if (weather_available(w,product)) {
        float px = 0, py = 0;
        bool previous = false;
        for (int i=0; i<360; ++i) {
            if (xray ? !w->flux[i] : w->kp[i]==255) { previous=false; continue; }
            float height = xray ? (log10f((float)w->flux[i])-1)*.25f : w->kp[i]/27.f;
            float x = 888+i*(258.f/359), y = 238-66*limit(height,0,1);
            bool elevated = xray ? w->flux[i]>=10000 : w->kp[i]>=15;
            uint32_t ink = elevated ? t->highlight : t->accent;
            fcm_line(c,x,y,x,238,1,ink,.09f);
            if (previous) fcm_line(c,px,py,x,y,1.5f,ink,1);
            if (i==359) beacon(c,x,y,2.7f,ink);
            px = x;
            py = y;
            previous = true;
        }
    }
    type(c,888,250,9,t->muted,"-6H");
    type(c,963,250,9,t->muted,xray ? "A1-X1+ / LOG" : "KP  0 - 9");
    type(c,1090,250,9,t->muted,"LATEST");

    hair(c,888,280,258,t->muted,.36f);
    type(c,888,301,10,t->accent,"NOAA SCALES >");
    state = weather_status(w,SCALES);
    if (w->at[SCALES]) {
        utc_label(buf,sizeof buf,"",w->at[SCALES]);
        type(c,1050,301,10,t->muted,buf);
    }
    static const char *const impact[] = {"GEOMAGNETIC","RADIATION","RADIO BLACKOUT"};
    for (int i=0; i<3; ++i) {
        int y = 332+i*34;
        bool ok = weather_available(w,SCALES);
        int level = ok ? w->scales[i] : 0;
        uint32_t ink = !ok ? t->muted : level>=3 ? 0xff7158 : level ? t->highlight : t->accent;
        snprintf(buf,sizeof buf,"%c%c","GSR"[i],ok ? '0'+level : '-');
        type(c,888,y,14,ink,buf);
        type(c,927,y+2,10,t->text,impact[i]);
        for (int k=0; k<5; ++k)
            fcm_box(c,1080+k*14,y+3,10,9,2,k<level?ink:t->panel,k<level?ink:t->muted,k<level?1:.36f);
    }
    type(c,888,438,10,state ? t->highlight : t->muted,state ? state : "0 NONE   /   5 EXTREME");
}

static void legend(FcmCanvas *c, const FcmTheme *t, int layer)
{
    if (layer==SURFACE) {
        for (int i=1; i<CONDITIONS; ++i) {
            int x = 66 + (i-1)%2*162, y = 264 + (i-1)/2*24;
            disc(c,x,y+5,4,station_ink[i],1);
            type(c,x+15,y,10,t->text,conditions[i]);
        }
        return;
    }
    for (int i=0; i<310; ++i) {
        uint32_t rgb = heat(layer,i/309.f);
        fcm_box(c,62+i,268,1,8,0,rgb,rgb,1);
    }
    static const int stops[][5] = {{0,10,25,50,100},{0,5,10,20,30}};
    for (int i=0; i<5; ++i) {
        int n = stops[layer][i];
        char text[16];
        snprintf(text,sizeof text,"%d%s",n,layer==RADIO && i==4 ? "+" : "");
        float x = 62+309*(layer==AURORA ? sqrtf(n*.01f) : n/30.f);
        fcm_line(c,x,278,x,282,1,t->muted,1);
        type(c,x-fcm_text_width(text,10,1.6f)*.5f,290,10,t->muted,text);
    }
}

enum { WX_X=634, WX_Y=266 };
static const char weather_map_region[]="Weather map";

static int weather_radius(const FcmStage *s)
{
    return (int)roundf(177*limit(s->scale,.78f,1.075f));
}

static void aim_at(MapView *m, Site site)
{
    m->spin=(GlobeSpin){0};
    m->lat=(float)site.lat*DEG;
    m->lon=(float)site.lon*DEG;
    m->pinned=true;
}

static void move_map(FcmStage *s, MapView *m, int r, int ev)
{
    Site center={(double)(m->lat/DEG),(double)(m->lon/DEG),true};
    if (globe_spin(s,ev,&m->spin,&center,WX_X,WX_Y,r)!=GLOBE_IDLE) {
        m->pinned=false;
        m->lon=(float)center.lon*DEG;
        m->lat=(float)center.lat*DEG;
    }
    m->lon = remainderf(m->lon,TAU);
    m->lat = limit(m->lat,-TAU/4,TAU/4);
}

static const Station *stations(FcmCanvas *c, const MapView *m, const Weather *w, int r)
{
    const Station *nearest = NULL;
    /* On the visible hemisphere projected radius increases with distance.
     * The site limit of 250 km projects to <8 px even at maximum scale. */
    float best = 12*12;
    float sn = sinf(m->lat), cs = cosf(m->lat), mark_x = 0, mark_y = 0;
    /* Project reports, never extrapolate conditions between airports. */
    for (int pass=0; pass<2; ++pass) {
        for (int i=0; i<w->count; ++i) {
            const Station *p = &w->stations[i];
            if ((p->condition!=OTHER)!=pass || p->minute+90<w->now) continue;
            float a = p->lon*DEG-m->lon, b = p->lat*DEG;
            float north = sinf(b), forward = cosf(b)*cosf(a);
            float z = north*sn+forward*cs;
            if (z<=0) continue;
            float dx = r*cosf(b)*sinf(a), dy = r*(forward*sn-north*cs);
            float x = WX_X+dx, y = WX_Y+dy;
            uint32_t rgb = station_ink[p->condition];
            if (!pass) fcm_dot(c,(int)roundf(x),(int)roundf(y),rgb,z*.75f);
            else {
                disc(c,x,y,3.5f,rgb,.16f*z);
                disc(c,x,y,p->condition==THUNDER ? 2.6f : 1.4f,rgb,.48f+z*.52f);
            }
            float d = dx*dx+dy*dy;
            if (d < best) { best=d; nearest=p; mark_x=x; mark_y=y; }
        }
    }
    if (nearest && m->pinned && weather_distance(nearest,m->lon/DEG,m->lat/DEG)>250) return NULL;
    if (nearest) {
        disc(c,mark_x,mark_y,4,0x030b18,1);
        disc(c,mark_x,mark_y,2.5f,station_ink[nearest->condition],1);
    }
    return nearest;
}

static void readout(FcmCanvas *c, const FcmTheme *t, const Weather *w, const MapView *m,
                    const Station *p)
{
    hair(c,62,320,310,t->muted,.35f);
    char buf[64];
    snprintf(buf,sizeof buf,m->pinned ? "SITE   %.4f %c   %.4f %c" : "AIM    %.1f %c   %.1f %c",
             fabs((double)(m->lat/DEG)),m->lat<0?'S':'N',fabs((double)(m->lon/DEG)),m->lon<0?'W':'E');
    type(c,62,340,11,m->pinned?t->accent:t->muted,buf);
    if (!weather_available(w,m->layer)) {
        type(c,62,377,19,t->highlight,weather_status(w,m->layer));
        type(c,62,427,10,t->muted,"NO CURRENT OVERLAY");
    } else if (m->layer==SURFACE) {
        if (!p) {
            type(c,62,379,15,t->text,"NO NEARBY REPORT");
            type(c,62,428,10,t->muted,m->pinned ? "NONE WITHIN 250 KM" : "TAP A STATION TO INSPECT");
            return;
        }
        snprintf(buf,sizeof buf,"%s  %s",p->id,conditions[p->condition]);
        type(c,62,373,17,station_ink[p->condition],buf);
        if (m->pinned) {
            snprintf(buf,sizeof buf,"%.1f KM",(double)weather_distance(p,m->lon/DEG,m->lat/DEG));
            type(c,287,379,10,t->muted,buf);
        }
        char temp[16]="--", wind[16]="--";
        if (p->temp!=155) snprintf(temp,sizeof temp,"%d",p->temp);
        if (p->wind!=255) snprintf(wind,sizeof wind,"%d",p->wind);
        snprintf(buf,sizeof buf,"%s C   WIND %s KT",temp,wind);
        type(c,62,405,11,t->text,buf);
        utc_label(buf,sizeof buf,"REPORT  ",p->minute);
        type(c,62,432,10,t->muted,buf);
        if (p->gust!=255) {
            snprintf(buf,sizeof buf,"GUST %d KT",p->gust);
            type(c,264,432,10,t->highlight,buf);
        }
    } else {
        float value = weather_sample(w,m->layer,m->lon/DEG,m->lat/DEG);
        snprintf(buf,sizeof buf,"%.1f",(double)value);
        type(c,62,373,30,t->text,buf);
        type(c,212,391,11,t->accent,m->layer==AURORA ? "INDEX / 100" : "MHZ");
        type(c,62,432,10,t->muted,m->layer==AURORA ? "MODEL INTENSITY" : "HIGHEST FREQ. AT 1 DB LOSS");
    }
}

static void weather_view(FcmStage *s, MapView *m, const FcmTheme *t, Weather *w, Site site)
{
    FcmCanvas *c = &s->canvas;
    static const char *const layers[] = {"Aurora","HF radio","Surface"};
    static const char *const titles[] = {"AURORAL OVAL","HF ABSORPTION","SURFACE WX"};
    static const char *const sources[] = {"NOAA / OVATION","NOAA / D-RAP","NOAA / METAR"};
    for (int i=0; i<3; ++i) {
        int x = 57+109*i;
        if (fcm_region(s,layers[i],x,110,106,48)&FCM_PRESS) {
            m->layer=i;
            if (m->pinned) continue;
            if (i==AURORA) m->lat=64*DEG;
            if (i==SURFACE) m->lat=38*DEG;
            if (i==RADIO && w->now) subsolar(w->now,&m->lon,&m->lat);
        }
    }
    int layer = m->layer;
    int product = layer==RADIO ? XRAY : KP;
    w->request = (1u<<layer) | (1u<<product) | (1u<<SCALES);
    fcm_profile(s,"Layer details");
    const char *state = weather_status(w,layer);
    char buf[48];
    disc(c,66,95,3.5f,state ? t->highlight : t->accent,1);
    type(c,80,90,10,t->accent,sources[layer]);
    if (!state) snprintf(buf,sizeof buf,"%u MIN AGO",weather_age(w,layer));
    const char *label = state ? state : buf;
    type(c,373-fcm_text_width(label,10,1.6f),90,10,state ? t->highlight : t->muted,label);
    for (int i=0; i<3; ++i) {
        int x = 57+109*i;
        uint32_t bg = layer==i ? t->accent : t->panel;
        fcm_box(c,x,116,101,37,7,bg,bg,1);
        type(c,x+51-fcm_text_width(layers[i],10,1.6f)/2,130,10,
             layer==i ? t->background : t->text,layers[i]);
    }
    type(c,62,178,24,t->text,titles[layer]);
    const char *what = layer==AURORA ? "FORECAST  " : layer==RADIO ? "MODEL     " : "NEWEST    ";
    if (layer==AURORA && w->at[layer] && w->forecast==w->at[layer]) what = "NOWCAST   ";
    if (w->at[layer])
        utc_label(buf,sizeof buf,what,layer==AURORA ? w->forecast : w->at[layer]);
    else snprintf(buf,sizeof buf,"%s--:-- UTC",what);
    type(c,62,221,12,t->accent,buf);
    if (layer==AURORA && w->at[layer]) utc_label(buf,sizeof buf,"INPUT     ",w->at[layer]);
    else if (layer==RADIO && weather_available(w,RADIO))
        snprintf(buf,sizeof buf,"GLOBAL MAX   %.1f MHZ",w->max_radio/10.0);
    else snprintf(buf,sizeof buf,"%s",layer==SURFACE ? "STATION REPORTS / 90 MIN" :
                  layer==RADIO ? "D-REGION / MHZ" : "SOLAR WIND MODEL");
    type(c,62,244,10,t->muted,buf);
    legend(c,t,layer);

    int r = weather_radius(s);
    move_map(s,m,r,fcm_region(s,weather_map_region,407,65,450,406));
    float lon = 0, lat = 0;
    if (w->now) subsolar(w->now,&lon,&lat);
    Overlay map = {layer,weather_available(w,layer),cosf(lat)*sinf(lon-m->lon),
                   sinf(lat),cosf(lat)*cosf(lon-m->lon)};
    for (int i=0; i<120; ++i) {
        float dx = cosf(i*TAU/120), dy = sinf(i*TAU/120);
        int end = i%10 ? 197 : 203;
        fcm_line(c,WX_X+194*dx,WX_Y+194*dy,WX_X+end*dx,WX_Y+end*dy,1,t->muted,i%10?.45f:1);
    }
    earth(c,t,WX_X,WX_Y,r,m->lon,m->lat,w,w->now ? &map : NULL);
    if (w->now) {
        fcm_line(c,413,94,427,94,2,0xffb661,1);
        type(c,435,90,9,t->muted,"DAY/NIGHT");
    }
    const Station *p = layer==SURFACE && map.visible ? stations(c,m,w,r) : NULL;
    if (site.active && !m->pinned) site_marker(c,site,m->lon,m->lat,WX_X,WX_Y,r);
    if (m->spin.centered) fcm_circle(c,WX_X,WX_Y,19,2,t->highlight,1);
    fcm_circle(c,WX_X,WX_Y,10,1.25f,WHITE,.95f);
    for (int i=-1; i<=1; i+=2) {
        fcm_line(c,WX_X+6*i,WX_Y,WX_X+15*i,WX_Y,1.4f,WHITE,.92f);
        fcm_line(c,WX_X,WX_Y+6*i,WX_X,WX_Y+15*i,1.4f,WHITE,.92f);
    }
    fcm_profile(s,"Weather readout");
    readout(c,t,w,m,p);
    activity(s,t,w,product);
}

static const struct { const char *name; int x, width, page; } tabs[] = {
    {"Launch",92,115,LAUNCH_PAGE}, {"DSN",207,98,NETWORK_PAGE}, {"Sky",305,104,-1},
    {"Orbit",409,126,0}, {"Signal",535,126,1}, {"Scope",661,126,2}, {"Weather",787,126,3}
};
enum { TAB_COUNT=sizeof tabs/sizeof *tabs };

static float tab_position(int page)
{
    return page==LAUNCH_PAGE ? 149 : page==NETWORK_PAGE ? 256 : page<0 ? 357 : 472.f+126*page;
}

/* Studio sends back the last displayed controls with any edits. Apply them
 * to the outgoing view before navigation, then publish the incoming view's
 * own controls. UTC reports and scheduled times always use the wall clock. */
static void playback_input(FcmStage *s, Observatory *o)
{
    if (o->editor.open) return;
    if (o->page==0 && !(o->controls&NO_SPEED)) o->orbit_speed=s->speed;
    if (o->page<LAUNCH_PAGE || (o->controls&NO_PAUSE)) return;
    LaunchView *v=&o->launch;
    if (o->page==NETWORK_PAGE) {
        if (s->paused!=o->network.still) o->settled=false;
        o->network.still=s->paused;
    } else if (v->mode==REPLAY) {
        int speed=s->speed==1 ? 0 : s->speed==2 ? 1 : 2;
        if (s->paused!=v->stopped || v->speed!=speed) o->settled=false;
        if (v->stopped && !s->paused && v->cursor>=FLIGHT_SECONDS-1) v->cursor=0;
        v->stopped=s->paused;
        v->speed=speed;
    } else {
        if (v->globe.paused!=s->paused) o->settled=false;
        v->globe.paused=s->paused;
    }
}

static void playback_output(FcmStage *s, Observatory *o, Weather *w)
{
    unsigned flags=NO_PAUSE|NO_SPEED|NO_SCALE;
    if (!o->editor.open) {
        if (o->page==0) {
            bool globe=o->tracking.view==GLOBE && !o->tracking.chooser && !o->tracking.sky;
            flags=globe ? (o->manual?NO_SPEED:0) : NO_SPEED|NO_SCALE;
        } else if (o->page==1) flags=RADIO_RATE;
        else if (o->page==2 && o->scope.mode==DOPPLER) flags=NO_SPEED|NO_SCALE;
        else if (o->page==3 && !o->detail.view) flags=NO_PAUSE|NO_SPEED;
        else if (o->page==NETWORK_PAGE) {
            flags=NO_SPEED|NO_SCALE;
            s->paused=o->network.still;
        } else if (o->page==LAUNCH_PAGE) {
            const LaunchView *v=&o->launch;
            if (v->mode==REPLAY && weather_available(w,BOOSTER)) {
                flags=BOOSTER_RATE|NO_SCALE;
                s->paused=v->stopped;
                s->speed=(float)(1<<v->speed);
            } else if (!v->brief && (v->mode==PADS || v->mode==OBJECTS) && v->globe.rotate) {
                flags=NO_SPEED|NO_SCALE;
                s->paused=v->globe.paused;
            }
        }
    }
    if (flags&NO_PAUSE) s->paused=false;
    if (flags&NO_SPEED) s->speed=1;
    w->controls=o->controls=flags;
}

/* Resolve navigation before painting the background, including the frame
 * that switches between the full-screen sky and another page. */
static void navigate(FcmStage *s, Observatory *o, Weather *w)
{
    bool signal=o->page==1;
    bool orbit=!o->editor.open && (o->page==0 || (o->page==2 && o->scope.mode==DOPPLER));
    for (int i=0; i<TAB_COUNT; ++i) {
        if (fcm_region(s,tabs[i].name,tabs[i].x,4,tabs[i].width,56) & FCM_PRESS) {
            o->page = tabs[i].page;
            if (o->page==3) o->detail.view=MAP_LAYER;
            if (o->page==2 && o->tracking.sky) o->scope.mode=DOPPLER;
            if (o->page==2 && o->scope.mode==DOPPLER) o->scope.searched=0;
            o->tracking.chooser=o->tracking.sky=false;
            o->spin=o->map.spin=(GlobeSpin){0};
            o->launch.globe.spin=o->network.globe.spin=(GlobeSpin){0};
            o->editor=(SiteEditor){.ticket=o->editor.ticket};
        }
    }
    if (signal && o->page==1 && radio_compare(s,&o->signal,w)) {
        o->scope.mode=SOLAR;
        o->scope.window=2;
        o->scope.cursor=o->signal.compare*60.0;
        o->page=2;
    }
    if (o->page==1 && !signal) {
        s->paused=o->signal.paused;
        s->speed=o->signal.speed;
    } else if (o->page==0 || o->page==2) {
        if (!orbit) s->paused=o->tracking.paused;
        s->speed=o->orbit_speed;
    }
    if (!o->editor.open && o->page!=1 &&
        (fcm_region(s,"Location",354,479,110,52)&FCM_PRESS)) {
        o->tracking.sky=o->tracking.chooser=false;
        o->spin=o->map.spin=(GlobeSpin){0};
        o->launch.globe.spin=o->network.globe.spin=(GlobeSpin){0};
        site_open(&o->editor,o->site);
    }
    if (!o->editor.open && o->page==LAUNCH_PAGE && mission_track(s,&o->launch,w,&o->tracking)) {
        o->page=0;
        s->paused=false;
        o->scope.searched=0;
    }
    if (!o->editor.open && o->page==0) {
        tracking_input(s,&o->tracking,w,o->site);
        if (o->tracking.view==GLOBE && !o->tracking.chooser && !o->tracking.sky)
            orbit_input(s,o);
        else o->spin=(GlobeSpin){0};
        if (o->editor.open) w->request=0;
    }
    if (!o->editor.open && o->page==3) {
        WeatherDetail *v=&o->detail;
        if (v->view) weather_tabs(s,v,NULL,false);
        else {
            bool xray=o->map.layer==RADIO;
            if (fcm_region(s,xray?"GOES X-ray":"Planetary Kp",876,75,285,196)&FCM_PRESS)
                v->view=xray ? X_RAY_HISTORY : KP_HISTORY;
            if (fcm_region(s,"NOAA scales",876,278,285,184)&FCM_PRESS) {
                v->view=SCALE_GUIDE;
                int y=s->input.touch.y;
                v->category=y>=390 ? 2 : y>=355 ? 1 : 0;
            }
            if (v->view) {
                v->cursor=0;
                o->map.spin=(GlobeSpin){0};
            }
        }
    }
}

static void header(FcmStage *s, Observatory *o, const FcmTheme *t, const Weather *w)
{
    FcmCanvas *c = &s->canvas;
    if (o->page>=0 || o->editor.open) {
        fcm_box(c,-BLEED,0,VIEW_W+2*BLEED,62,0,t->panel,t->background,.68f);
        hair(c,43,61,1114,t->muted,.22f);
    }
    fcm_circle(c,65,31,12,1.7f,t->accent,1);
    fcm_line(c,46,39,84,23,1.6f,t->accent,1);
    disc(c,77,26,3,t->highlight,1);
    for (int i=0; i<TAB_COUNT; ++i) {
        const char *name=tabs[i].name;
        uint32_t color = tabs[i].page==o->page ? t->accent : t->muted;
        type(c,tabs[i].x+tabs[i].width/2-fcm_text_width(name,12,1.6f)/2,25,12,color,name);
    }
    fcm_profile(s,"Clock and indicator");
    float previous = o->tab.value;
    float target=tab_position(o->page);
    float x = fcm_spring(&o->tab,target,24,s->input.seconds);
    /* At high refresh rates the last step can round to zero just short
     * of a pixel boundary. Finish the animation before retaining the frame. */
    if (x==previous && fabsf(x-target)<.001f && fabsf(o->tab.velocity)<.02f) {
        o->tab = (FcmSpring){target,0};
        x = o->tab.value;
    }
    fcm_box(c,(int)roundf(x)-47,59,94,3,1,t->accent,t->accent,1);
    if (o->page<0 || o->page==2 || o->editor.open) return;
    if (o->page==0) {
        tracking_header(c,&o->tracking,t);
        return;
    }
    if (o->page==3) {
        char clock[48];
        if (w->now) utc_label(clock,sizeof clock,"",w->now);
        type(c,929,26,10,t->muted,w->now ? clock : "--:-- UTC");
        if (o->detail.view) {
            if (o->detail.view!=SCALE_GUIDE && fcm_button(s,"Latest",1041,14,108,35))
                o->detail.cursor=0;
        } else if (fcm_button(s,"Reset",1041,14,108,35)) {
            o->map=(MapView){.lon=-85*DEG,.lat=64*DEG};
            if (o->site.active) aim_at(&o->map,o->site);
        }
    }
}

static void footer(FcmStage *s, const FcmTheme *t, Observatory *o, unsigned now)
{
    FcmCanvas *c = &s->canvas;
    fcm_profile(s,"Footer");
    bool sky=o->page<0 && !o->editor.open;
    if (!sky) {
        fcm_box(c,-BLEED,473,VIEW_W+2*BLEED,67,0,t->background,t->panel,.6f);
        hair(c,43,473,1114,t->muted,.26f);
    }
    type(c,62,500,11,t->muted,"THEME");
    for (int i=0; i<FCM_THEME_COUNT; ++i) {
        int x = 150+i*45;
        const FcmTheme *p = fcm_theme((unsigned)i);
        if (fcm_region(s,p->name,x-22,476,45,62) & FCM_PRESS) s->theme = (unsigned)i;
        disc(c,x,505,8,p->accent,1);
        if (s->theme == (unsigned)i) fcm_circle(c,x,505,13,1.6f,p->accent,1);
    }
    fcm_profile(s,"Theme label");
    if (!o->editor.open && o->page==1) radio_footer(c,&o->signal,t);
    else if (!o->editor.open) {
        if (sky) sky_panel(c,t,354,485,110,40,8,t->panel);
        else fcm_box(c,354,485,110,40,8,t->panel,t->panel,1);
        type(c,367,500,11,o->site.active?t->accent:t->text,"Location");
    }
    if (!o->editor.open && o->page==0) {
        tracking_footer(c,&o->tracking,t);
    } else if (!o->editor.open && o->page>=LAUNCH_PAGE) {
        mission_footer(c,t,&o->launch,o->page==NETWORK_PAGE ? &o->network : NULL);
    } else if (!o->editor.open && o->page==2) {
        scope_footer(c,&o->scope,t);
    } else if (!o->editor.open && o->page==3 && o->detail.view) {
        weather_tabs(s,&o->detail,t,true);
    } else if (!o->editor.open && o->page==3) {
        MapView *m=&o->map;
        if (fcm_button(s,"North",475,485,90,40)) { m->lat=TAU/4; m->pinned=false; }
        if (fcm_button(s,"South",574,485,90,40)) { m->lat=-TAU/4; m->pinned=false; }
        if (fcm_button(s,"Day",673,485,75,40) && now) {
            subsolar(now,&m->lon,&m->lat);
            m->pinned=false;
        }
        fcm_profile(s,"Map hint");
        if (o->site.active) {
            if (fcm_button(s,"My site",758,485,178,40)) aim_at(m,o->site);
        } else type(c,774,500,10,t->muted,m->spin.coasting?"TOUCH TO STOP":"DRAG / TAP TO AIM");
    }
#if FCM_APP_USB_BUTTON
    fcm_profile(s,"Connection");
    bool usb = s->input.remote;
    if (sky) sky_panel(c,t,959,485,190,40,9,t->panel);
    else fcm_box(c,959,485,190,40,9,t->panel,t->panel,1);
    disc(c,979,505,4,usb ? t->accent : t->muted,1);
    fcm_label(c,993,500,11,1.45f,1,usb ? t->accent : t->text,
              usb ? "USB / DISCONNECT" : s->input.studio ? "STUDIO / LOCAL" : "USB / STUDIO");
#elif defined(OBSERVATORY_RELEASE)
    if (sky) sky_panel(c,t,959,485,190,40,9,t->panel);
    else fcm_box(c,959,485,190,40,9,t->panel,t->panel,1);
    fcm_box(c,981,498,19,13,2,t->accent,t->accent,1);
    fcm_box(c,983,500,15,9,1,t->panel,t->panel,1);
    hair(c,985,513,11,t->accent,1);
    type(c,1014,500,11,t->text,"Display");
    type(c,1090,501,9,t->muted,OBSERVATORY_RELEASE);
#endif
}

void site_globe(FcmCanvas *c, const FcmTheme *t, const Weather *w, Site center,
                int x, int y, int radius)
{
    float lon=(float)center.lon*DEG, lat=(float)center.lat*DEG;
    float sun_lon, sun_lat;
    subsolar(w->now,&sun_lon,&sun_lat);
    Overlay light={0,false,cosf(sun_lat)*sinf(sun_lon-lon),
                   sinf(sun_lat),cosf(sun_lat)*cosf(sun_lon-lon)};
    earth(c,t,x,y,radius,lon,lat,w,w->now ? &light : NULL);
}

static void location(FcmStage *s, Observatory *o, Weather *w)
{
    Site aim={(double)limit(o->map.lat/DEG,-90,90),(double)limit(o->map.lon/DEG,-180,180),true};
    if (o->map.pinned) aim=o->site;
    Site preview={0};
    if (site_editor(s,&o->editor,&o->site,aim,w,&preview)) {
        o->chart.catalog=false;
        o->chart.search=o->chart.guide=false;
        if (o->site.active) {
            aim_at(&o->map,o->site);
            o->earth=o->site;
            o->manual=true;
        } else {
            o->earth=initial_earth;
            o->manual=false;
            if (o->map.pinned) o->map=(MapView){.lon=-85*DEG,.lat=64*DEG,.layer=o->map.layer};
        }
    }
}

static bool reuse_view(FcmStage *s, Observatory *o)
{
    if (!s->input.touch.pressed) return fcm_reuse(s);
    if (o->editor.open) return false;
    if (o->page<0) return fcm_reuse_contact(s,SKY_CHART_REGION);
    if (o->page==1) return radio_reuse_contact(s);
    if (o->page==2 || (o->page==3 && o->detail.view)) return fcm_reuse_contact(s,SCOPE_TRACE);
    if (o->page>=LAUNCH_PAGE)
        return fcm_reuse_contact(s,"Flight time") || fcm_reuse_contact(s,"Plan time");
    if (o->page!=3 || !fcm_reuse_contact(s,weather_map_region)) return false;
    /* A stationary sample after a drag still damps the release velocity.
     * Use the same integration and precision as a fully rendered frame. */
    if (o->map.spin.moved) move_map(s,&o->map,weather_radius(s),FCM_HIT);
    return true;
}

static Instrument instrument(const Observatory *o, const Weather *w)
{
    if (o->editor.open) return o->editor.panel==SITE_BROWSE ? SITE_VIEW : STILL_VIEW;
    if (o->page<0) {
        if (o->chart.search || o->chart.guide) return STILL_VIEW;
        return o->chart.compare ? PLANE_VIEW : CHART_VIEW;
    }
    if (o->page==0) {
        if (o->tracking.sky) return PASS_VIEW;
        if (o->tracking.chooser) return STILL_VIEW;
        if (o->tracking.view==GLOBE) return EARTH_VIEW;
        if (o->tracking.view==PASSES) return PASSES_VIEW;
        return o->tracking.view==TRACK ? GROUND_VIEW : DETAILS_VIEW;
    }
    if (o->page==1) {
        if (!weather_available(w,o->signal.archive ? BURST : SPECTRUM)) return SIGNAL_WAIT;
        return o->signal.flat ? SPECTRUM_VIEW : WATERFALL_VIEW;
    }
    if (o->page==2) {
        if (o->scope.mode==DOPPLER) return o->tracking.chooser ? STILL_VIEW : DOPPLER_VIEW;
        if (o->scope.mode==SOLAR) return weather_available(w,XRAY) ? SOLAR_VIEW : SCOPE_WAIT;
        return weather_available(w,WIND) || weather_available(w,IMF) ? WIND_VIEW : SCOPE_WAIT;
    }
    if (o->page==3) {
        if (o->detail.view==MAP_LAYER) return WEATHER_VIEW;
        if (o->detail.view==SCALE_GUIDE) return SCALES_VIEW;
        if (!weather_available(w,o->detail.view==KP_HISTORY ? KP : XRAY)) return HISTORY_WAIT;
        return o->detail.view==KP_HISTORY ? KP_VIEW : XRAY_VIEW;
    }
    if (o->page==NETWORK_PAGE) return o->network.detail ? DISH_VIEW : NETWORK_VIEW;
    if (o->launch.mode==REPLAY) return weather_available(w,BOOSTER) ? FLIGHT_VIEW : FLIGHT_WAIT;
    /* Until LL2 answers, every schedule tab shows the same interactive Earth. */
    if (!weather_available(w,LAUNCHES)) return PAD_VIEW;
    if (o->launch.brief) return BRIEF_VIEW;
    if (o->launch.mode==PLAN)
        return w->missions.launches[o->launch.index].count ? PLAN_VIEW : PLAN_EMPTY;
    return o->launch.mode==OBJECTS ? FLEET_VIEW : PAD_VIEW;
}

static void initialize(Observatory *o, float speed)
{
    *o = (Observatory){.ready=true,.earth=initial_earth,.tab={472,0},.orbit_speed=speed,
                       .signal={.target=1,.gain={1,0},.speed=1},.launch={.speed=1},.detail={.window=2},
                       .scope={.window=2},.map={.lon=-85*DEG,.lat=64*DEG}};
    sky_reset(&o->chart);
}

#ifdef OBSERVATORY_RELEASE
bool observatory_save(const FcmStage *s, const void *state, double p[PREF_COUNT])
{
    const Observatory *o=state;
    if (!o->ready) return false;
    const SkyView *v=&o->chart;
    const Tracking *a=&o->tracking;
    bool built_in=a->satellite<SPACECRAFT;
    double values[PREF_COUNT]={
        [PREF_SCHEMA]=1, [THEME]=s->theme, [PAGE]=o->page, [HAS_SITE]=o->site.active,
        [LATITUDE]=o->site.active ? o->site.lat : 0, [LONGITUDE]=o->site.active ? o->site.lon : 0,
        [SATELLITE]=built_in ? a->satellite : ISS, [ORBIT_VIEW]=a->view, [MASK]=a->mask,
        [REFERENCE]=built_in ? a->frequency : 0, [LAYER]=o->map.layer,
        [HISTORY_WINDOW]=o->detail.window, [TRACE_MODE]=o->scope.mode, [TRACE_WINDOW]=o->scope.window,
        [FLAT]=o->signal.flat, [REPLAY_SPEED]=(double)o->signal.speed,
        [OBJECT]=v->selected, [RA]=(double)v->ra, [DEC]=(double)v->dec, [PANNED]=v->panned,
        [ZOOM]=v->zoom, [FILTER]=v->filter, [COMPARE]=v->compare, [CATALOG]=v->catalog
    };
    for (int i=0; i<SKY_PLANES; ++i) if (v->hidden[i]) values[PLANES]+=1<<i;
    memcpy(p,values,sizeof values);
    return true;
}

bool observatory_restore(FcmStage *s, void *state, const double p[PREF_COUNT])
{
    Observatory *o=state;
    if (o->ready || p[PREF_SCHEMA]!=1) return false;
    /* Validate before converting to array indices or changing live state. */
    for (int i=0; i<PREF_COUNT; ++i) {
        if (!isfinite(p[i])) return false;
        if (i!=LATITUDE && i!=LONGITUDE && i!=RA && i!=DEC &&
            (p[i]<(i==PAGE ? -1 : 0) || p[i]>INT32_MAX || p[i]!=trunc(p[i]))) return false;
    }
    if (p[THEME]>=FCM_THEME_COUNT || p[PAGE]>NETWORK_PAGE || p[HAS_SITE]>1 ||
        fabs(p[LATITUDE])>90 || fabs(p[LONGITUDE])>180 || p[SATELLITE]>=SPACECRAFT ||
        p[ORBIT_VIEW]>=VIEWS || p[MASK]>20 || (int)p[MASK]%10 || p[LAYER]>SURFACE ||
        p[HISTORY_WINDOW]>2 || p[TRACE_MODE]>=SCOPE_MODES || p[TRACE_WINDOW]>2 ||
        p[FLAT]>1 || (p[REPLAY_SPEED]!=1 && p[REPLAY_SPEED]!=2 && p[REPLAY_SPEED]!=4) ||
        p[OBJECT]>=sky_count || fabs(p[RA])>360 || fabs(p[DEC])>90 || p[PANNED]>1 ||
        p[ZOOM]>=SKY_ZOOMS || p[FILTER]>=SKY_FILTERS || p[PLANES]>=(1<<SKY_PLANES) ||
        p[COMPARE]>1 || p[CATALOG]>1) return false;
    Tracking selected={.satellite=(int)p[SATELLITE]};
    if (!tracking_reference_valid(&selected,(int)p[REFERENCE])) return false;
    initialize(o,1);
    s->theme=(unsigned)p[THEME];
    o->page=(int)p[PAGE];
    o->tab.value=tab_position(o->page);
    o->tracking.satellite=selected.satellite;
    o->tracking.view=(int)p[ORBIT_VIEW];
    o->tracking.mask=(int)p[MASK];
    o->tracking.frequency=(int)p[REFERENCE];
    o->map.layer=(int)p[LAYER];
    o->detail.window=(int)p[HISTORY_WINDOW];
    o->scope.mode=(int)p[TRACE_MODE];
    o->scope.window=(int)p[TRACE_WINDOW];
    o->signal.flat=p[FLAT]!=0;
    o->signal.speed=(float)p[REPLAY_SPEED];
    s->speed=o->page==1 ? o->signal.speed : 1;
    if (p[HAS_SITE]!=0) {
        o->site=o->earth=(Site){p[LATITUDE],p[LONGITUDE],true};
        aim_at(&o->map,o->site);
        o->manual=true;
    }
    SkyView *v=&o->chart;
    v->selected=(int)p[OBJECT];
    v->ra=(float)p[RA];
    v->dec=(float)p[DEC];
    v->panned=p[PANNED]!=0;
    v->zoom=(int)p[ZOOM];
    v->filter=(int)p[FILTER];
    v->compare=p[COMPARE]!=0;
    v->catalog=p[CATALOG]!=0;
    for (int i=0; i<SKY_PLANES; ++i) v->hidden[i]=((int)p[PLANES]>>i)&1;
    return true;
}
#endif

static void observatory(FcmStage *s, void *state, Weather *weather)
{
    Observatory *o = state;
    if (!o->ready) initialize(o,s->speed);
    playback_input(s,o);
    bool signal_still=o->page==1 && !o->signal.moving && o->signal.paused==s->paused &&
                      o->signal.speed==s->speed;
    bool orbit_still=o->page==0 && !o->spin.coasting && !o->spin.grabbed &&
                     (o->tracking.view!=GLOBE || o->tracking.chooser || o->tracking.sky ||
                      o->manual || s->paused);
    bool mission=o->page>=LAUNCH_PAGE && !o->editor.open;
    bool still=o->page==2 || o->page==3 || o->page<0 || o->editor.open || signal_still || orbit_still ||
               (mission && mission_still(&o->launch,o->page==NETWORK_PAGE ? &o->network : NULL));
    if (still && o->settled && o->theme==s->theme && o->scale==s->scale &&
        o->remote==s->input.remote && o->studio==s->input.studio &&
        !weather->place_reply &&
        (!mission || o->second==weather->second) &&
        (o->minute==weather->now || (o->page<0 && !o->site.active && !o->editor.open)) &&
        (o->page!=0 || o->editor.open || (o->tracking.paused==s->paused &&
         (s->paused || o->second==weather->second))) &&
        (o->page!=2 || o->editor.open || o->scope.mode!=DOPPLER ||
         (o->tracking.paused==s->paused && (!o->scope.ticking || o->second==weather->second))) &&
        (o->page<0 || (o->failed==weather->failed && o->generation==weather->generation)) &&
        reuse_view(s,o)) {
        weather->request = o->request;
        weather->place_prompt = o->editor.pending ? o->editor.ticket : 0;
        playback_output(s,o,weather);
        return;
    }
    const FcmTheme *t = fcm_theme(s->theme);
    weather->request=0;
    weather->place_prompt=0;
    bool editing=o->editor.open;
    navigate(s,o,weather);
    bool reduced=weather->reduce_motion || s->inspecting;
    if (motion_intro(s,&o->motion,t,reduced)) {
        playback_output(s,o,weather);
        return;
    }
    if (o->page<0 && !o->editor.open) {
        Horizon h;
        if (o->site.active) h=sky_horizon(o->site,weather->now);
        sky_view(s,&o->chart,t,o->site.active ? &h : NULL);
    } else if (!o->editor.open && o->page==0 && o->tracking.sky) {
        tracking_sky(s,&o->tracking,t);
    } else {
        fcm_profile(s,"Background");
        fcm_box(&s->canvas,-BLEED,0,VIEW_W+2*BLEED,VIEW_H,0,t->background,t->background,1);
    }
    fcm_profile(s,"Header");
    header(s,o,t,weather);
    if (o->page>=0 && o->page!=2 && !(o->page==3 && o->detail.view) && !o->editor.open &&
        (o->page!=0 || o->tracking.view==GLOBE) && !o->tracking.sky) {
        fcm_profile(s,"Backdrop");
        backdrop(&s->canvas,t);
    }
    if (o->page==0 && !o->editor.open) {
        tracking_draw(s,&o->tracking,t,weather,land);
        if (o->tracking.view==GLOBE && !o->tracking.chooser && !o->tracking.sky)
            globe(s,o,t,weather);
    } else if (o->page==3 && !o->editor.open) {
        if (o->detail.view) weather_detail(s,&o->detail,weather,t);
        else weather_view(s,&o->map,t,weather,o->site);
    } else if (o->page==2 && !o->editor.open) {
        scope_view(s,&o->scope,&o->tracking,weather,o->site,t);
    } else if (o->page==1) radio_view(s,&o->signal,weather,t);
    else if (!o->editor.open && o->page==LAUNCH_PAGE) launch_view(s,&o->launch,t,weather,o->site);
    else if (!o->editor.open && o->page==NETWORK_PAGE) network_view(s,&o->network,t,weather,o->site);
    footer(s,t,o,weather->now);
    if (o->editor.open) {
        location(s,o,weather);
        if (!o->editor.open) {
            s->paused=o->tracking.paused;
            s->speed=o->orbit_speed;
        }
    }
    playback_output(s,o,weather);
    bool revealing=motion_reveal(s,&o->motion,t,instrument(o,weather),reduced);
    o->settled = !revealing && still && editing==o->editor.open &&
                  !o->editor.spin.coasting && !o->map.spin.coasting && !o->spin.coasting &&
                  !s->inspecting && (!s->input.touch.pressed || o->page!=0) &&
                  o->tab.value==tab_position(o->page) && fabsf(o->tab.velocity)<.00001f;
    if (o->settled) {
        o->theme=s->theme;
        o->scale=s->scale;
        o->remote=s->input.remote;
        o->studio=s->input.studio;
        o->minute=weather->now;
        o->second=weather->second;
        o->failed=weather->failed;
        o->generation=weather->generation;
        o->request=weather->request;
    }
}

const FcmApplication fcm_app = {
    APP_ABI, 13, sizeof(FcmStage), sizeof(Observatory), "Observatory", observatory
};
