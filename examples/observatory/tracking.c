/* Shared satellite selection and observation time for all Orbit views. */
#include "tracking.h"
#include <stdio.h>
#include <time.h>

enum { LEFT=389, TOP=108, WIDTH=766, HEIGHT=316, CX=LEFT+WIDTH/2, CY=TOP+HEIGHT/2 };
static const char *const views[VIEWS]={"Track","Globe","Passes","Details"};
/* Nominal receive frequencies, never a claim of an active transmission.
 * Keep the first four generic references available on every spacecraft. */
static const double mhz[]={145.8,437,1575.42,2200};
typedef struct { double mhz; const char *name; } Downlink;
static const Downlink iss[]={{145.825,"ARISS PACKET"},{437.825,"ARISS PACKET"},
                             {437.8,"ARISS REPEATER"},{437.55,"ARISS SSTV"}};
static const Downlink gps[]={{1227.6,"GPS L2"},{1176.45,"GPS L5"}};
static const Downlink goes[]={{1694.1,"HRIT / EMWIN"},{1686.6,"GOES GRB"}};
enum { REFERENCES=sizeof mhz/sizeof *mhz };

static const Downlink *channel(const Tracking *v, int i)
{
    if (i<REFERENCES) return NULL;
    i-=REFERENCES;
#define AT(a) ((size_t)i<sizeof(a)/sizeof *(a) ? &(a)[i] : NULL)
    switch (v->satellite) {
    case ISS: return AT(iss);
    case GPS78: return AT(gps);
    case GOES18: case GOES19: return AT(goes);
    default: return NULL;
    }
#undef AT
}
static const uint32_t violet=0xc699ff;

void tracking_cycle_mask(Tracking *v)
{
    v->mask=(v->mask+10)%30;
    v->pass_time=0;
}

void tracking_cycle_frequency(Tracking *v)
{
    ++v->frequency;
    if (!tracking_reference_valid(v,v->frequency)) v->frequency=0;
}

bool tracking_reference_valid(const Tracking *v, int frequency)
{
    return frequency>=0 && (frequency<REFERENCES || channel(v,frequency));
}

double tracking_mhz(const Tracking *v)
{
    const Downlink *d=channel(v,v->frequency);
    return d ? d->mhz : mhz[v->frequency];
}

const char *tracking_reference(const Tracking *v)
{
    const Downlink *d=channel(v,v->frequency);
    if (d) return d->name;
    if (v->satellite==ISS && v->frequency==0) return "ARISS VOICE";
    if (v->satellite==GPS78 && v->frequency==2) return "GPS L1";
    return "REFERENCE";
}

double tracking_doppler(const Tracking *v, double rate)
{
    return -rate*tracking_mhz(v)*1e6/299792.458;
}

static void text(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *str)
{
    fcm_label(c,x,y,size,fmaxf(1.35f,size*.118f),1,ink,str);
}

static void middle(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *str)
{
    text(c,x-fcm_text_width(str,size,1)/2,y,size,ink,str);
}

static void button(FcmCanvas *c, const FcmTheme *t, int x, int y, int w, int h,
                   const char *label, bool selected)
{
    uint32_t fill=selected ? t->accent : t->panel;
    fcm_box(c,x,y,w,h,7,fill,fill,1);
    middle(c,x+w*.5f,y+(h-11)*.5f,11,selected ? t->background : t->text,label);
}

static void stamp(char buf[32], double utc, bool date)
{
    /* Calendar arithmetic on UTC seconds, including across midnight. */
    time_t raw=(time_t)round(utc);
    struct tm *tm=gmtime(&raw);
    if (tm) strftime(buf,32,date ? "%m-%d %H:%M:%S" : "%H:%M:%S",tm);
    else strcpy(buf,"--:--:--");
}

static bool landsat(const Tracking *v)
{
    return v->satellite==LANDSAT8 || v->satellite==LANDSAT9;
}

static Elements best(const Weather *w, int n)
{
    Elements e=spacecraft[n].seed;
    if (w->elements[n].epoch>=e.epoch) e=w->elements[n];
    return e;
}

void tracking_object(Tracking *v, const OrbitalObject *object)
{
    *v=(Tracking){.satellite=SPACECRAFT,.launched=*object,.view=TRACK,.zoom=1,
                  .mask=v->mask,.frequency=v->frequency<REFERENCES?v->frequency:0};
}

const char *tracking_name(const Tracking *v)
{
    return v->satellite==SPACECRAFT ? v->launched.name : spacecraft[v->satellite].name;
}

const char *tracking_source(const Tracking *v, const Weather *w)
{
    int n=v->satellite;
    if (n==SPACECRAFT) return w->failed&(1u<<FLEET) ? "OFFLINE" : "CELESTRAK";
    if (w->failed&(1u<<(GP+n))) return "OFFLINE";
    return w->elements[n].epoch==v->model.elements.epoch ? "CELESTRAK" : "BUNDLED";
}

static void select_satellite(Tracking *v, int n)
{
    if (n!=v->satellite) {
        if (n==GPS78) v->frequency=2;
        else if (n==GOES18 || n==GOES19) v->frequency=REFERENCES;
        else if (n==ISS || v->frequency>=REFERENCES) v->frequency=0;
        v->scene=(Scene){0};
        v->crossing=0;
        if (v->chooser) {
            v->zoom=1;
            v->center=(Ground){0};
        }
    }
    v->satellite=n;
    v->chooser=v->sky=false;
}

/* Cylindrical map. Unwrap every segment independently, including both
 * visible copies of a line crossing the seam at world zoom. */
static SkyPoint project(const Tracking *v, Ground p)
{
    return (SkyPoint){CX+(float)(remainder(p.lon-v->center.lon,360)*WIDTH*v->zoom/360),
                      CY-(float)((p.lat-v->center.lat)*HEIGHT*v->zoom/180)};
}

static void constrain(Tracking *v)
{
    double edge=90-90.0/v->zoom;
    v->center.lat=fmin(edge,fmax(-edge,v->center.lat));
    v->center.lon=remainder(v->center.lon,360);
}

static void map_input(FcmStage *s, Tracking *v)
{
    if (fcm_region(s,"World",950,64,94,42)&FCM_PRESS) {
        v->zoom=1;
        v->center=(Ground){0};
    }
    if ((fcm_region(s,"-",1046,64,52,42)&FCM_PRESS) && v->zoom>1) v->zoom/=2;
    if ((fcm_region(s,"+",1100,64,55,42)&FCM_PRESS) && v->zoom<32) {
        if (v->zoom==1) v->center=v->scene.path ? v->scene.center : v->current.ground;
        v->zoom*=2;
    }
    int ev=fcm_region(s,"Ground track",LEFT,TOP,WIDTH,HEIGHT);
    int x=s->input.touch.x, y=s->input.touch.y;
    if (ev&FCM_PRESS) {
        v->press_x=x;
        v->press_y=y;
        v->origin=v->center;
        v->moved=false;
    } else if (ev&(FCM_HIT|FCM_RELEASE)) {
        int dx=x-v->press_x, dy=y-v->press_y;
        if (hypot(dx,dy)>5) v->moved=true;
        if (v->moved) {
            v->center.lon=v->origin.lon-dx*360.0/(WIDTH*v->zoom);
            v->center.lat=v->origin.lat+dy*180.0/(HEIGHT*v->zoom);
        } else if (ev&FCM_RELEASE) {
            float distance=17;
            int hit=-1;
            for (int i=0; i<SPACECRAFT; ++i) if (v->marked[i]) {
                SkyPoint p=project(v,v->markers[i]);
                float d=hypotf(x-p.x,y-p.y);
                if (d<distance) { distance=d; hit=i; }
            }
            if (hit>=0) select_satellite(v,hit);
            else {
                Ground p={v->center.lon+(x-CX)*360.0/(WIDTH*v->zoom),
                          v->center.lat-(y-CY)*180.0/(HEIGHT*v->zoom)};
                v->center=p;
                if (landsat(v)) {
                    v->scene=wrs_nearest(p);
                    v->center=v->scene.center;
                    v->zoom=16;
                    v->crossing=0;
                }
            }
        }
    }
    constrain(v);
}

void tracking_picker(FcmStage *s, Tracking *v)
{
    if (fcm_region(s,"Satellite",44,68,325,91)&FCM_PRESS) v->chooser=!v->chooser;
    if (!v->chooser) return;
    for (int i=0; i<SPACECRAFT; ++i) {
        if (fcm_region(s,spacecraft[i].name,LEFT+i%3*259,112+i/3*115,247,102)&FCM_PRESS)
            select_satellite(v,i);
    }
}

static void controls(FcmStage *s, Tracking *v)
{
    for (int i=0; i<VIEWS; ++i) {
        if (fcm_region(s,views[i],475+117*i,479,111,52)&FCM_PRESS) {
            v->view=i;
            v->chooser=v->sky=false;
        }
    }
    tracking_picker(s,v);
    if (fcm_region(s,"Run",1034,5,120,53)&FCM_PRESS) s->paused=!s->paused;
    if (v->chooser) return;
    if (v->view==TRACK) map_input(s,v);
    if (v->view==PASSES && (fcm_region(s,"Elevation mask",934,71,219,46)&FCM_PRESS))
        tracking_cycle_mask(v);
    if (v->site.active && v->view==DETAILS && (fcm_region(s,"Reference MHz",LEFT,377,370,50)&FCM_PRESS))
        tracking_cycle_frequency(v);
    if (v->view==TRACK || v->view==DETAILS) {
        int ev=fcm_region(s,"Scrub UTC",LEFT,427,WIDTH,44);
        if ((ev&(FCM_HIT|FCM_RELEASE)) && v->period>0) {
            double f=fmin(1,fmax(-1,(s->input.touch.x-CX)/290.0));
            v->at=round(v->anchor+v->period*f);
            v->crossing=0;
            s->paused=v->paused=true;
        }
    }
}

static bool trajectory(Tracking *v)
{
    if (fabs(v->at-v->track_time)<(v->period>80000 ? 60 : v->period/SAMPLES)) return true;
    for (int i=-SAMPLES; i<=SAMPLES; ++i) {
        Position p;
        if (!orbit_position(&v->model,v->at+i*v->period/SAMPLES,(Site){0},&p)) return false;
        v->track[SAMPLES+i]=p.ground;
    }
    v->track_time=v->at;
    return true;
}

static void predict(Tracking *v)
{
    if (!v->site.active) return;
    if (v->predicted && v->pass_time>0 && v->at>=v->pass_time && v->at<v->pass_time+60 &&
        (!v->schedule.count || v->at<=v->schedule.passes[0].set)) return;
    v->predicted=orbit_predict(&v->model,v->at,v->site,v->mask,&v->schedule);
    v->pass_time=v->at;
}

static void select_pass(FcmStage *s, Tracking *v)
{
    static const char *const ids[]={"Pass 1","Pass 2","Pass 3","Pass 4"};
    if (!v->site.active || !v->predicted || v->chooser || !v->valid) return;
    int pick=-1;
    bool preview=(fcm_region(s,"Show in Sky",48,405,316,53)&FCM_PRESS)!=0;
    if (preview && v->schedule.count) pick=0;
    if (v->view==PASSES) {
        for (int i=0; i<v->schedule.count; ++i)
            if (fcm_region(s,ids[i],LEFT,166+i*69,WIDTH,65)&FCM_PRESS) pick=i;
    }
    if (pick>=0 || preview) {
        if (pick>=0) {
            Pass pass=v->schedule.passes[pick];
            v->schedule.passes[0]=pass;
            v->schedule.count=1;
            v->at=pass.peak;
        }
        s->paused=v->paused=true;
        v->anchor=v->at;
        v->sky=true;
        v->pass_time=0;
        v->valid=orbit_position(&v->model,v->at,v->site,&v->current);
    }
}

void tracking_prepare(Tracking *v, Weather *w, Site site, bool paused)
{
    if (!v->zoom) v->zoom=1;
    int n=v->satellite;
    Elements e;
    if (n==SPACECRAFT) {
        for (int i=0; i<w->missions.satellites; ++i) {
            const OrbitalObject *a=&w->missions.objects[i];
            if (a->catalog==v->launched.catalog && !strcmp(a->designator,v->launched.designator) &&
                a->elements.epoch>=v->launched.elements.epoch) v->launched=*a;
        }
        e=v->launched.elements;
        if (w->now) w->request|=1u<<FLEET;
    } else {
        e=best(w,n);
        if (w->now) w->request|=1u<<(GP+n);
    }
    if (memcmp(&v->model.elements,&e,sizeof e)) {
        if (!orbit_init(&v->model,e)) { v->model=(Orbit){0}; v->valid=false; return; }
        v->period=86400/e.motion;
        v->pass_time=v->track_time=v->crossing=0;
        if (site.active && landsat(v) && !v->scene.path)
            v->scene=wrs_nearest((Ground){site.lon,site.lat});
    }
    if (site.active!=v->site.active || site.lat!=v->site.lat || site.lon!=v->site.lon) {
        v->site=site;
        v->pass_time=0;
        v->predicted=false;
        v->schedule=(Schedule){0};
        if (site.active) {
            v->center=(Ground){site.lon,site.lat};
            if (landsat(v)) v->scene=wrs_nearest(v->center);
            constrain(v);
            v->crossing=0;
        }
    }
    v->now=w->now ? w->now*60.0+w->second : 0;
    v->archive=!w->now || fabs(v->now-e.epoch)>14*86400;
    double base=v->archive ? floor(e.epoch) : v->now;
    if (!paused || !v->paused || v->at==0 || fabs(v->anchor-e.epoch)>16*86400)
        v->at=v->anchor=base;
    v->paused=paused;
    v->at=fmin(e.epoch+16*86400,fmax(e.epoch-16*86400,v->at));
    if (v->at>v->crossing) v->crossing=0;
    v->valid=orbit_position(&v->model,v->at,site,&v->current);
}

void tracking_input(FcmStage *s, Tracking *v, Weather *w, Site site)
{
    if (!v->zoom) v->zoom=1;
    if (v->sky) {
        if (!s->paused || (fcm_region(s,"Run",1034,5,120,53)&FCM_PRESS)) v->sky=s->paused=false;
        else if (fcm_region(s,"Back to Orbit",475,479,190,52)&FCM_PRESS) v->sky=false;
        else {
            int ev=v->schedule.count ? fcm_region(s,"Pass time",LEFT,423,WIDTH,48) : 0;
            if (ev&(FCM_HIT|FCM_RELEASE)) {
                Pass pass=v->schedule.passes[0];
                double f=fmin(1,fmax(0,(s->input.touch.x-LEFT-20)/(WIDTH-40.0)));
                v->at=pass.rise+f*(pass.set-pass.rise);
                v->anchor=v->at;
                v->valid=orbit_position(&v->model,v->at,v->site,&v->current);
            }
            return;
        }
    } else controls(s,v);
    tracking_prepare(v,w,site,s->paused);
    if (!v->valid) return;
    if (v->view==TRACK || v->view==GLOBE || v->view==DETAILS)
        v->valid=trajectory(v);
    if (v->view==TRACK && !v->chooser) {
        for (int i=0; i<SPACECRAFT; ++i) {
            Orbit m;
            Position p;
            Elements other=best(w,i);
            v->marked[i]=fabs(v->at-other.epoch)<=16*86400 && orbit_init(&m,other) &&
                         orbit_position(&m,v->at,(Site){0},&p);
            if (v->marked[i]) v->markers[i]=p.ground;
        }
        if (landsat(v) && v->scene.path && (fcm_region(s,"WRS crossing",LEFT,65,548,41)&FCM_PRESS))
            v->crossing=wrs_crossing(&v->model,v->at,v->scene.center);
    }
    if (!s->input.touch.pressed || v->view==PASSES || v->pass_time==0) predict(v);
    else if (fabs(v->at-v->pass_time)>60) v->predicted=false;
    select_pass(s,v);
}

void tracking_header(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    char buf[32];
    stamp(buf,v->at,false);
    text(c,928,17,12,t->text,buf);
    stamp(buf,v->at,true);
    strcpy(buf+5," UTC");
    text(c,928,38,9,v->archive || v->paused ? t->highlight : t->accent,
         v->archive ? "ARCHIVE UTC" : buf);
    button(c,t,1040,13,109,37,v->paused ? (v->archive?"Epoch":"Now") : "Hold",v->paused);
}

void tracking_footer(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    if (v->sky) {
        button(c,t,475,485,190,40,"Back to Orbit",true);
        return;
    }
    for (int i=0; i<VIEWS; ++i)
        button(c,t,475+117*i,485,111,40,views[i],v->view==i);
}

static void card(FcmCanvas *c, const Tracking *v, const FcmTheme *t, const Weather *w)
{
    int n=v->satellite;
    const Position *p=&v->current;
    char buf[64], clock[32];
    double age=(v->now-v->model.elements.epoch)/3600;
    bool stale=fabs(age)>72 || v->archive;
    fcm_box(c,44,71,325,87,10,t->panel,t->panel,1);
    snprintf(buf,sizeof buf,"%s   /   NORAD %u",n==SPACECRAFT?"LAUNCH":n>=GOES18?"GEO":n==GPS78?"MEO":"LEO",
             n==SPACECRAFT?v->launched.catalog:norad[n]);
    text(c,62,86,10,t->accent,buf);
    int size=23;
    while (size>10 && fcm_text_width(tracking_name(v),size,1)>264) --size;
    text(c,62,112+(23-size)/2,size,t->text,tracking_name(v));
    if (!v->sky) text(c,336,114,16,t->accent,v->chooser?"<":">");
    if (!v->valid) {
        text(c,62,185,12,t->highlight,"PROPAGATION UNAVAILABLE");
        return;
    }
    if (v->now==0) strcpy(buf,"EPOCH PREVIEW / NO CLOCK");
    else {
        const char *source=tracking_source(v,w);
        snprintf(buf,sizeof buf,"%s / %.1f H %s / %s",stale?"STALE GP":"SGP4",fabs(age),
                 age<0?"AHEAD":"OLD",source);
    }
    text(c,57,171,10,stale?t->highlight:t->muted,buf);
    text(c,57,200,10,t->accent,"ALTITUDE KM");
    text(c,224,200,10,t->accent,"SPEED KM/S");
    snprintf(buf,sizeof buf,"%.1f",p->height);
    text(c,57,220,20,t->text,buf);
    snprintf(buf,sizeof buf,"%.3f",p->speed);
    text(c,224,220,20,t->text,buf);
    snprintf(buf,sizeof buf,"%.2f %c   %.2f %c",fabs(p->ground.lat),p->ground.lat<0?'S':'N',
             fabs(p->ground.lon),p->ground.lon<0?'W':'E');
    text(c,57,258,12,t->text,buf);
    snprintf(buf,sizeof buf,"%s   /   %s",p->ascending?"ASCENDING":"DESCENDING",p->sunlit?"SUNLIT":"ECLIPSE");
    text(c,57,282,10,p->sunlit?t->highlight:t->muted,buf);
    fcm_line(c,57,306,353,306,1,t->muted,.4f);
    if (!v->site.active) {
        snprintf(buf,sizeof buf,"PERIOD   %.2f MIN",v->period/60);
        text(c,57,324,12,t->text,buf);
        snprintf(buf,sizeof buf,"INCLINATION   %.3f DEG",v->model.elements.inclination);
        text(c,57,351,12,t->text,buf);
        text(c,57,401,11,t->accent,"SET LOCATION FOR PASSES");
        text(c,57,427,10,t->muted,"AND SKY PREDICTIONS");
        return;
    }
    snprintf(buf,sizeof buf,"AZ %05.1f   EL %+.1f DEG",p->az,p->el);
    text(c,57,321,12,p->el>=v->mask?t->accent:t->text,buf);
    snprintf(buf,sizeof buf,"%.0f KM   %+.3f KM/S",p->range,p->rate);
    text(c,57,348,12,t->text,buf);
    const Pass *pass=v->schedule.passes;
    if (!v->predicted) strcpy(buf,"PASS DATA UNAVAILABLE");
    else if (v->schedule.continuous) strcpy(buf,"ABOVE MASK / NEXT 24 H");
    else if (!v->schedule.count) strcpy(buf,"NO PASS IN NEXT 24 H");
    else {
        bool up=v->at>=pass->rise;
        stamp(clock,up?pass->set:pass->rise,true);
        snprintf(buf,sizeof buf,"%s %s UTC",up?"LOS":"AOS",clock);
    }
    text(c,57,378,10,t->accent,buf);
    if (v->predicted && !v->sky && !v->chooser)
        button(c,t,48,409,316,46,v->schedule.count?"Show pass in Sky":"Show in Sky",false);
}

void tracking_choices(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    text(c,LEFT,82,12,t->accent,"SELECT SPACECRAFT / CELESTRAK GP");
    for (int i=0; i<SPACECRAFT; ++i) {
        int x=LEFT+i%3*259, y=112+i/3*115;
        uint32_t fill=i==v->satellite ? fcm_mix(t->panel,t->accent,.22f) : t->panel;
        fcm_box(c,x,y,247,102,9,fill,fill,1);
        text(c,x+16,y+15,10,t->muted,spacecraft[i].mission);
        text(c,x+16,y+39,16,t->text,spacecraft[i].name);
        char buf[28];
        snprintf(buf,sizeof buf,"%s / %u",i>=GOES18?"GEO":i==GPS78?"MEO":"LEO",norad[i]);
        text(c,x+16,y+75,10,t->accent,buf);
    }
}

static void basemap(FcmCanvas *c, const Tracking *v, const FcmTheme *t, const unsigned char *land)
{
    /* Cache the projection's separable terms for this view. Direct RGB565
     * spans keep the 2x map independent of the number of canvas strokes. */
    float lon,lat;
    subsolar(v->at/60,&lon,&lat);
    float light[WIDTH*MAX_SCALE];
    int col[WIDTH*MAX_SCALE];
    int left=raster_x(c,LEFT), top=raster_y(c,TOP);
    int width=raster_x(c,LEFT+WIDTH)-left, height=raster_y(c,TOP+HEIGHT)-top;
    enum { LEVELS=32 };
    uint16_t colors[2][LEVELS+1];
    for (int i=0; i<2; ++i) {
        uint32_t base=i ? t->accent : t->secondary;
        for (int j=0; j<LEVELS; ++j) {
            float sun=j/(float)(LEVELS-1);
            float level=i ? .19f+sun*.44f : .048f+sun*.18f;
            colors[i][j]=fcm_rgb565(fcm_mix(t->background,base,level));
        }
        colors[i][LEVELS]=fcm_rgb565(fcm_mix(t->background,t->text,i?.48f:.34f));
    }
    for (int x=0; x<width; ++x) {
        double a=v->center.lon+((x+.5)/width-.5)*360/v->zoom;
        col[x]=(int)floor(256+a*512/360)&511;
        light[x]=(float)(cos((double)lat)*cos(a*deg2rad-(double)lon));
    }
    for (int y=0; y<height; ++y) {
        double b=v->center.lat+(.5-(y+.5)/height)*180/v->zoom;
        int row=(int)floor(128-b*256/180);
        const unsigned char *bits=land+row*64;
        float a=(float)cos(b*deg2rad), d=(float)(sin((double)lat)*sin(b*deg2rad));
        uint16_t *out=c->frame.pixels+(top+y)*c->frame.stride+left;
        for (int x=0; x<width; ++x) {
            float sun=light[x]*a+d;
            int i=col[x];
            int level=(int)((sun+1)*(sun>0?15:9));
            if (fabsf(sun)<.008f/v->zoom) level=LEVELS;
            out[x]=colors[(bits[i/8]>>(i&7))&1][level];
        }
    }
    int step=v->zoom<=2 ? 30 : v->zoom<=8 ? 10 : 2;
    for (int m=-180; m<180; m+=step) {
        SkyPoint p=project(v,(Ground){m,m});
        if (p.x>=LEFT && p.x<LEFT+WIDTH) fcm_line(c,p.x,TOP,p.x,TOP+HEIGHT,1,t->text,.13f);
        if (p.y>=TOP && p.y<TOP+HEIGHT) fcm_line(c,LEFT,p.y,LEFT+WIDTH,p.y,1,t->text,m?.13f:.38f);
    }
}

typedef struct {
    FcmCanvas *canvas;
    const Tracking *view;
    Site center;
    int x, y, radius;
} Projection;

static bool locate(const Projection *map, Ground p, SkyPoint *out)
{
    if (!map->radius) { *out=project(map->view,p); return true; }
    double a=(p.lon-map->center.lon)*deg2rad, b=p.lat*deg2rad, tilt=map->center.lat*deg2rad;
    double north=sin(b), f=cos(b)*cos(a);
    *out=(SkyPoint){map->x+(float)(map->radius*cos(b)*sin(a)),
                    map->y+(float)(map->radius*(f*sin(tilt)-north*cos(tilt)))};
    return north*sin(tilt)+f*cos(tilt)>0;
}

static void segment(const Projection *map, Ground a, Ground b, uint32_t ink, float width, float alpha)
{
    SkyPoint p,q;
    if (!locate(map,a,&p) || !locate(map,b,&q)) return;
    float span=(float)(WIDTH*map->view->zoom);
    if (!map->radius && fabsf(p.x-q.x)>span/2) {
        float shift=p.x>q.x ? span : -span;
        fcm_line(map->canvas,p.x-shift,p.y,q.x,q.y,width,ink,alpha);
        q.x+=shift;
    }
    fcm_line(map->canvas,p.x,p.y,q.x,q.y,width,ink,alpha);
}

static Ground footprint(Ground p, double radius, double bearing)
{
    double a=p.lat*deg2rad;
    double z=sin(a)*cos(radius)+cos(a)*sin(radius)*cos(bearing);
    double dl=atan2(sin(bearing)*sin(radius)*cos(a),cos(radius)-sin(a)*z);
    return (Ground){p.lon+dl/deg2rad,asin(fmax(-1,fmin(1,z)))/deg2rad};
}

static void path(const Projection *map, const FcmTheme *t)
{
    const Tracking *v=map->view;
    FcmCanvas *c=map->canvas;
    Ground g=v->current.ground;
    double el=v->mask*deg2rad, radius=acos(6371*cos(el)/(6371+v->current.height))-el;
    Ground prev=footprint(g,radius,0);
    for (int i=1; i<=180; ++i) {
        Ground next=footprint(g,radius,i*twopi/180);
        segment(map,prev,next,violet,1.3f,.84f);
        prev=next;
    }
    for (int i=SAMPLES+1; i<=2*SAMPLES; ++i) {
        Ground a=i==SAMPLES+1 ? g : v->track[i-1];
        segment(map,a,v->track[i],t->background,4,.8f);
    }
    for (int i=1; i<=2*SAMPLES; ++i) {
        bool future=i>SAMPLES;
        if (!future && i%2==0) continue;
        Ground a=i==SAMPLES+1 ? g : v->track[i-1];
        Ground b=i==SAMPLES ? g : v->track[i];
        segment(map,a,b,future?t->highlight:t->text,future?1.9f:1.45f,future?1:.9f);
    }
    SkyPoint p;
    if (!locate(map,g,&p)) return;
    fcm_circle(c,p.x,p.y,11,2,t->background,1);
    fcm_circle(c,p.x,p.y,9,1.5f,t->highlight,1);
    fcm_circle(c,p.x,p.y,5,10,t->background,1);
    fcm_circle(c,p.x,p.y,3.5f,7,t->highlight,1);
    if (map->radius || p.x<LEFT || p.x>=LEFT+WIDTH || p.y<TOP || p.y>=TOP+HEIGHT) return;
    const char *name=tracking_name(v);
    int w=(int)fcm_text_width(name,10,1)+16;
    int x=(int)fmaxf(LEFT+2,fminf(p.x-w/2,LEFT+WIDTH-w-2)), y=(int)p.y+(p.y<TOP+40?15:-36);
    fcm_box(c,x,y,w,21,5,t->highlight,t->highlight,1);
    text(c,x+8,y+5,10,t->background,name);
}

void tracking_globe(FcmCanvas *c, const Tracking *v, const FcmTheme *t, Site center,
                    int x, int y, int radius)
{
    if (v->valid) path(&(Projection){c,v,center,x,y,radius},t);
}

static void grid(const Projection *map, const FcmTheme *t)
{
    const Tracking *v=map->view;
    Scene pick=v->scene;
    if (!pick.path) return;
    if (v->zoom>=8) {
        Scene middle_scene=wrs_nearest(v->center);
        for (int i=-10; i<=10; ++i) {
            for (int j=-12; j<=12; ++j) {
                Scene p=wrs_scene(1+(middle_scene.path+232+i)%233,middle_scene.row+j);
                if (!p.path) continue;
                for (int k=0; k<4; ++k)
                    segment(map,p.corners[k],p.corners[(k+1)%4],t->accent,1,.28f);
            }
        }
    }
    for (int k=0; k<4; ++k)
        segment(map,pick.corners[k],pick.corners[(k+1)%4],t->accent,2.4f,1);
    SkyPoint p=project(v,pick.center);
    fcm_circle(map->canvas,p.x,p.y,4,1.6f,t->accent,1);
}

static void world(FcmStage *s, const Tracking *v, const FcmTheme *t, const unsigned char *land)
{
    FcmCanvas *c=&s->canvas;
    if (landsat(v)) {
        char buf[64],clock[32];
        if (!v->scene.path) strcpy(buf,"WRS-2 / TAP A PLACE TO SELECT A SCENE");
        else {
            if (v->crossing>0) stamp(clock,v->crossing,true);
            else strcpy(clock,v->crossing==0?"TAP HERE FOR OVERFLIGHT":"NO CROSSING");
            snprintf(buf,sizeof buf,"WRS-2 %03d/%03d  %s%s",v->scene.path,v->scene.row,
                     v->crossing>0?"NEAR UTC ":"",clock);
        }
        text(c,LEFT,80,11,t->accent,buf);
    } else {
        text(c,LEFT,80,10,t->text,"- - PAST");
        text(c,490,80,10,t->highlight,"NEXT ORBIT");
        text(c,617,80,10,violet,"FOOTPRINT");
        text(c,746,80,10,t->accent,"TAP A SATELLITE");
    }
    button(c,t,951,68,90,34,"World",false);
    button(c,t,1048,68,48,34,"-",false);
    button(c,t,1103,68,51,34,"+",false);
    fcm_clip(c,LEFT,TOP,WIDTH,HEIGHT);
    fcm_profile(s,"Earth map");
    basemap(c,v,t,land);
    Projection map={.canvas=c,.view=v};
    if (landsat(v)) grid(&map,t);
    fcm_profile(s,"Ground path");
    for (int i=0; i<SPACECRAFT; ++i) if (i!=v->satellite && v->marked[i]) {
        SkyPoint p=project(v,v->markers[i]);
        fcm_circle(c,p.x,p.y,5,10,t->background,1);
        fcm_circle(c,p.x,p.y,3,6,t->accent,1);
    }
    if (v->site.active) {
        SkyPoint p=project(v,(Ground){v->site.lon,v->site.lat});
        fcm_circle(c,p.x,p.y,7,2,violet,1);
        fcm_line(c,p.x-10,p.y,p.x+10,p.y,1.5f,t->text,1);
        fcm_line(c,p.x,p.y-10,p.x,p.y+10,1.5f,t->text,1);
    }
    path(&map,t);
    fcm_clip(c,-BLEED,0,VIEW_W+2*BLEED,VIEW_H);
}

static void timeline(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    char buf[32];
    snprintf(buf,sizeof buf,"-%.0f M",v->period/60);
    text(c,LEFT,445,10,t->muted,buf);
    snprintf(buf,sizeof buf,"+%.0f M",v->period/60);
    text(c,LEFT+WIDTH-fcm_text_width(buf,10,1),445,10,t->muted,buf);
    fcm_line(c,CX-290,450,CX+290,450,1,t->muted,.7f);
    for (int i=-10; i<=10; ++i) {
        int h=i%5?3:7;
        fcm_line(c,CX+i*29,450-h,CX+i*29,450+h,1,t->muted,.9f);
    }
    float x=CX+290*(float)fmin(1,fmax(-1,(v->at-v->anchor)/v->period));
    fcm_circle(c,x,450,6,12,t->highlight,1);
}

static void passes(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    char buf[64];
    text(c,LEFT,84,14,t->accent,"PREDICTED PASSES / 24 H");
    snprintf(buf,sizeof buf,"MASK  %02d DEG  >",v->mask);
    button(c,t,934,72,219,42,buf,false);
    if (!v->site.active || !v->predicted || !v->schedule.count) {
        middle(c,CX,225,15,t->text,!v->site.active?"CHOOSE LOCATION BELOW":
               !v->predicted?"COULD NOT COMPUTE PASSES":v->schedule.continuous?
               "CONTINUOUS COVERAGE ABOVE MASK":"NO CROSSING ABOVE MASK");
        middle(c,CX,266,11,t->muted,"PREDICTIONS USE A CLEAR GEOMETRIC HORIZON");
        return;
    }
    static const int col[]={402,560,670,780,862,951};
    static const char *const labels[]={"AOS / UTC","PEAK","LOS","MAX EL","LENGTH","AT PEAK"};
    for (int i=0; i<6; ++i) text(c,col[i],137,10,t->muted,labels[i]);
    for (int i=0; i<v->schedule.count; ++i) {
        Pass p=v->schedule.passes[i];
        int y=166+i*69;
        char clock[32];
        fcm_box(c,LEFT,y,WIDTH,63,7,t->panel,t->panel,1);
        stamp(clock,p.rise,true);
        text(c,col[0],y+25,11,t->text,clock);
        stamp(clock,p.peak,false);
        text(c,col[1],y+25,11,t->accent,clock);
        stamp(clock,p.set,false);
        text(c,col[2],y+25,11,t->text,clock);
        snprintf(buf,sizeof buf,"%.1f",p.high.el);
        text(c,col[3],y+25,11,t->text,buf);
        int seconds=(int)round(p.set-p.rise);
        snprintf(buf,sizeof buf,"%d:%02d",seconds/60,seconds%60);
        text(c,col[4],y+25,11,t->text,buf);
        bool dark=p.high.solar_el<=-6;
        text(c,col[5],y+25,10,p.high.sunlit && dark?t->highlight:t->muted,
             !p.high.sunlit?"EARTH SHADOW":dark?"SUNLIT / DARK SKY":"SUNLIT / DAYLIGHT");
        text(c,1131,y+25,11,t->accent,">");
    }
    text(c,LEFT,451,10,t->muted,"TAP A PASS TO PREVIEW IN SKY / SIGNAL AND VISIBILITY ARE NOT GUARANTEED");
}

static void field(FcmCanvas *c, const FcmTheme *t, int x, int y, const char *name, const char *val)
{
    text(c,x,y,10,t->muted,name);
    text(c,x,y+23,13,t->text,val);
}

static void drift(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    double dx=0,dy=0;
    Ground origin=v->current.ground;
    for (int i=SAMPLES; i<=2*SAMPLES; ++i) {
        dx=fmax(dx,fabs(remainder(v->track[i].lon-origin.lon,360)));
        dy=fmax(dy,fabs(v->track[i].lat-origin.lat));
    }
    double k=98/fmax(.001,fmax(dx,dy));
    int x=970, y=248;
    fcm_box(c,789,118,365,262,9,t->panel,t->panel,1);
    fcm_line(c,x-150,y,x+150,y,1,t->muted,.5f);
    fcm_line(c,x,y-110,x,y+110,1,t->muted,.5f);
    SkyPoint a={(float)x,(float)y};
    for (int i=SAMPLES+1; i<=2*SAMPLES; ++i) {
        Ground p=v->track[i];
        SkyPoint b={x+(float)(k*remainder(p.lon-origin.lon,360)),y-(float)(k*(p.lat-origin.lat))};
        fcm_line(c,a.x,a.y,b.x,b.y,1.65f,t->accent,1);
        a=b;
    }
    fcm_circle(c,x,y,4,8,t->highlight,1);
    char buf[48];
    snprintf(buf,sizeof buf,"E/W +/-%0.3f   N/S +/-%0.3f DEG",dx,dy);
    middle(c,x,394,10,t->muted,buf);
}

static void details(FcmCanvas *c, const Tracking *v, const FcmTheme *t)
{
    const Elements *e=&v->model.elements;
    char buf[64],clock[32];
    stamp(clock,e->epoch,true);
    time_t raw=(time_t)e->epoch;
    const char *id=v->satellite==SPACECRAFT?v->launched.designator:spacecraft[v->satellite].designator;
    snprintf(buf,sizeof buf,"%s / GP EPOCH %04d-%s UTC",id,
             gmtime(&raw)->tm_year+1900,clock);
    text(c,LEFT,81,10,t->accent,buf);
    snprintf(buf,sizeof buf,"%.4f DEG / %.2f MIN",e->inclination,v->period/60);
    field(c,t,LEFT,125,"INCLINATION / PERIOD",buf);
    snprintf(buf,sizeof buf,"%.7f / %.4f DEG",e->eccentricity,e->node);
    field(c,t,LEFT,190,"ECCENTRICITY / RAAN",buf);
    const ElsetRec *rec=&v->model.initial;
    snprintf(buf,sizeof buf,"%.1f / %.1f KM",rec->altp*rec->radiusearthkm,rec->alta*rec->radiusearthkm);
    field(c,t,LEFT,255,"MEAN PERIGEE / APOGEE",buf);
    snprintf(buf,sizeof buf,"%.4f / %.4f DEG",e->perigee,e->anomaly);
    field(c,t,LEFT,320,"ARG PERIGEE / MEAN ANOMALY",buf);
    if (v->site.active) {
        char title[48];
        snprintf(title,sizeof title,"TAP %s / DOPPLER",tracking_reference(v));
        snprintf(buf,sizeof buf,"%.3f MHZ / %+ld HZ",tracking_mhz(v),lround(tracking_doppler(v,v->current.rate)));
        field(c,t,LEFT,382,title,buf);
    } else text(c,LEFT,396,10,t->muted,"SET LOCATION FOR DOPPLER");
    if (v->period>80000) {
        Position next;
        if (orbit_position(&v->model,v->at+86400,(Site){0},&next)) {
            double delta=remainder(next.ground.lon-v->current.ground.lon,360);
            snprintf(buf,sizeof buf,"24 H DRIFT  %.4f DEG %s",fabs(delta),delta<0?"WEST":"EAST");
            text(c,841,81,10,t->highlight,buf);
        }
        drift(c,v,t);
    } else {
        for (int i=0; i<2; ++i) {
            double when=orbit_event(&v->model,v->at,i==1);
            if (isfinite(when)) stamp(clock,when,true);
            else strcpy(clock,"NONE THIS ORBIT");
            field(c,t,789,125+i*65,!i?"NEXT EQUATOR CROSSING UTC":
                  v->current.sunlit?"ECLIPSE ENTRY UTC":"ECLIPSE EXIT UTC",clock);
        }
        snprintf(buf,sizeof buf,"%.8f REV/DAY",e->motion);
        field(c,t,789,255,"MEAN MOTION",buf);
        snprintf(buf,sizeof buf,"%+.8f",e->bstar);
        field(c,t,789,320,"BSTAR",buf);
        text(c,789,396,10,t->accent,"SGP4 / WGS-84 GROUND POSITION");
    }
}

void tracking_draw(FcmStage *s, Tracking *v, const FcmTheme *t, const Weather *w,
                   const unsigned char land[static 16384])
{
    FcmCanvas *c=&s->canvas;
    fcm_profile(s,"Orbital data");
    card(c,v,t,w);
    if (v->sky) return;
    if (v->chooser) { tracking_choices(c,v,t); return; }
    if (!v->valid || v->view==GLOBE) return;
    if (v->view==PASSES) { passes(c,v,t); return; }
    if (v->view==TRACK) world(s,v,t,land);
    else details(c,v,t);
    timeline(c,v,t);
}

void tracking_sky(FcmStage *s, const Tracking *v, const FcmTheme *t)
{
    const Pass *pass=v->schedule.count ? v->schedule.passes : NULL;
    SkyVector center=pass ? pass->high.ray : v->current.ray;
    Horizon horizon=sky_horizon(v->site,(unsigned)round(v->at/60));
    /* Fit the entire pass about culmination. A grazing pass and a zenith
     * transit can span very different arcs on the same chart. */
    float ra=atan2f(center.y,center.x)/(float)deg2rad;
    float dec=atan2f(center.z,hypotf(center.x,center.y))/(float)deg2rad;
    SkyBasis basis=sky_basis(ra,dec);
    float scale=500;
    struct { SkyPoint point; bool visible, sunlit; } samples[121]={0};
    for (int i=0; pass && i<=120; ++i) {
        double utc=pass->rise+(pass->set-pass->rise)*i/120;
        Position p;
        SkyPoint q;
        if (!orbit_position(&v->model,utc,v->site,&p) || !sky_project(basis,p.ray,1,&q)) continue;
        samples[i].point=q;
        samples[i].visible=true;
        samples[i].sunlit=p.sunlit;
        scale=fminf(scale,350/fmaxf(.01f,fabsf(q.x)));
        scale=fminf(scale,134/fmaxf(.01f,fabsf(q.y)));
    }
    sky_pass_field(s,t,&horizon,ra,dec,scale);
    FcmCanvas *c=&s->canvas;
    fcm_clip(c,LEFT,91,WIDTH,331);
    for (int layer=0; pass && layer<2; ++layer) {
        SkyPoint last={0};
        for (int i=0; i<=120; ++i) {
            if (!samples[i].visible) continue;
            SkyPoint q={770+samples[i].point.x*scale,268+samples[i].point.y*scale};
            uint32_t ink=samples[i].sunlit?t->highlight:0xff94c8;
            if (i && samples[i-1].visible)
                fcm_line(c,last.x,last.y,q.x,q.y,layer?2.6f:6,layer?ink:t->background,1);
            if (layer && i%30==0) {
                fcm_circle(c,q.x,q.y,4,8,t->text,1);
                if (i==0 || i==120) {
                    float x=fmaxf(LEFT+3,fminf(q.x-19,LEFT+WIDTH-43)), y=q.y-26;
                    fcm_box(c,(int)x,(int)y,40,18,4,t->panel,t->panel,1);
                    text(c,x+6,y+4,10,t->text,i?"LOS":"AOS");
                }
            }
            last=q;
        }
    }
    SkyPoint q;
    if (sky_project(basis,v->current.ray,scale,&q)) {
        fcm_circle(c,770+q.x,268+q.y,10,2,t->accent,1);
        fcm_circle(c,770+q.x,268+q.y,4,8,t->text,1);
    }
    fcm_clip(c,-BLEED,0,VIEW_W+2*BLEED,VIEW_H);
    fcm_box(c,43,66,328,401,10,t->background,t->background,.97f);
    fcm_box(c,LEFT,67,WIDTH,32,6,t->background,t->background,.9f);
    text(c,LEFT+10,77,11,t->text,"SKY / PREDICTED");
    text(c,601,77,11,t->highlight,"SUNLIT");
    text(c,704,77,11,0xff94c8,"SHADOW");
    char buf[32];
    stamp(buf,v->at,true);
    text(c,965,77,11,t->accent,buf);
    if (!pass) {
        middle(c,CX,447,11,t->muted,"CURRENT LINE OF SIGHT / DIM BELOW HORIZON");
        return;
    }
    stamp(buf,pass->rise,false);
    text(c,57,412,10,t->accent,"AOS");
    text(c,57,435,10,t->text,buf);
    stamp(buf,pass->peak,false);
    text(c,163,412,10,t->accent,"PEAK");
    text(c,163,435,10,t->text,buf);
    stamp(buf,pass->set,false);
    text(c,269,412,10,t->accent,"LOS");
    text(c,269,435,10,t->text,buf);
    fcm_line(c,LEFT+20,447,LEFT+WIDTH-20,447,2,t->muted,1);
    float f=(float)((v->at-pass->rise)/(pass->set-pass->rise));
    fcm_circle(c,LEFT+20+(WIDTH-40)*f,447,7,14,t->highlight,1);
}
