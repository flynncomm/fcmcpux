/* Interactive J2000 chart and common-center plane comparison. */
#include "sky.h"
#include "controls.h"
#include "weather.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RAD 0.017453292519943295f
#define GOLD 0xffbf59
#define ROSE 0xff739e
#define CYAN 0x53e5ff
#define MINT 0x83ffbe
#define VIOLET 0xc699ff
/* The unobstructed chart sets the aim, zoom and label positions.
 * The same projection continues past it to all four display edges. */
enum { LEFT=384, TOP=116, WIDTH=772, HEIGHT=304, CX=LEFT+WIDTH/2, CY=TOP+HEIGHT/2 };
enum { CHART_TOUCH_Y=62, FOOTER_Y=473, CARD_X=43, CARD_Y=65, CARD_W=330, CARD_H=402 };
static const uint32_t colors[] = {CYAN,GOLD,ROSE,MINT};
static const char *const planes[] = {"Milky Way","Ecliptic","Solar equator"};
static const char *const compass[] = {"N","NNE","NE","ENE","E","ESE","SE","SSE",
                                      "S","SSW","SW","WSW","W","WNW","NW","NNW"};
static const char *const filters[] = {"All","Stars","Nebulae","Clusters","Galaxies","Disks"};
static const float fields[] = {166,90,45,20,8,3,1,.25f};
enum { LAST_ZOOM=sizeof fields/sizeof *fields-1 };
_Static_assert(SKY_ZOOMS==LAST_ZOOM+1, "saved zoom levels");

static void label(FcmCanvas *c, float x, float y, float h, uint32_t ink, const char *text)
{
    fcm_label(c,x,y,h,fmaxf(1.4f,h*.115f),1,ink,text);
}

static void fit(FcmCanvas *c, int x, int y, int w, float h, uint32_t ink, const char *text)
{
    while (h>9 && fcm_text_width(text,h,1)>w) h-=1;
    label(c,x,y,h,ink,text);
}

static void center(FcmCanvas *c, int x, int y, float h, uint32_t ink, const char *text)
{
    label(c,x-fcm_text_width(text,h,1)*.5f,y,h,ink,text);
}

static void dot(FcmCanvas *c, float x, float y, float r, uint32_t ink, float a)
{
    fcm_circle(c,x,y,r,2*r,ink,a);
}

static void star(FcmCanvas *c, float x, float y, float r, uint32_t ink)
{
    for (int i=5; i>1; --i) dot(c,x,y,r*i,ink,.34f/i);
    float l=r*3.5f;
    fcm_line(c,x-l,y,x+l,y,1,ink,.72f);
    fcm_line(c,x,y-l,x,y+l,1,ink,.72f);
    dot(c,x,y,r,ink,1);
    dot(c,x,y,r*.55f,0xffffff,1);
}

/* Ellipse in an arbitrary projected basis. */
static void ring(FcmCanvas *c, float x, float y, SkyPoint u, SkyPoint v, float r,
                 float width, uint32_t ink, float opacity, int segments)
{
    float px=x+r*u.x, py=y+r*u.y;
    for (int j=1; j<=segments; ++j) {
        float a=j*(360*RAD)/segments, dx=r*cosf(a), dy=r*sinf(a);
        float qx=x+dx*u.x+dy*v.x, qy=y+dx*u.y+dy*v.y;
        fcm_line(c,px,py,qx,qy,width,ink,opacity);
        px=qx;
        py=qy;
    }
}

static void disk(FcmCanvas *c, const SkyObject *o, float x, float y, SkyPoint axis, float r)
{
    bool tilted=sky_matches(o,DISKS);
    uint32_t ink=tilted ? MINT : CYAN;
    float ratio=tilted ? cosf(o->incl*RAD) : o->minor/o->major;
    if (isfinite(ratio) && ratio>.012f) {
        SkyPoint v={-axis.y*ratio,axis.x*ratio};
        ring(c,x,y,axis,v,r,5,ink,.12f,64);
        ring(c,x,y,axis,v,r,1.5f,ink,.95f,64);
        if (tilted) {
            for (int i=1; i<6; ++i) ring(c,x,y,axis,v,r*i/6,1,ink,.35f,48);
            for (int i=-4; i<=4; ++i) {
                float dx=i*.2f, dy=sqrtf(1-dx*dx);
                float a=x+r*dx*axis.x, b=y+r*dx*axis.y;
                fcm_line(c,a-r*dy*v.x,b-r*dy*v.y,a+r*dy*v.x,b+r*dy*v.y,1,ink,.48f);
            }
        }
    }
    fcm_line(c,x-r*axis.x,y-r*axis.y,x+r*axis.x,y+r*axis.y,1.6f,ink,1);
    star(c,x,y,2.4f,ink);
}

static const char *description(const SkyObject *o)
{
    static const char *const types[][2] = {
        {"G","Galaxy"},{"GPair","Galaxy pair"},{"GTrpl","Galaxy triplet"},{"GGroup","Galaxy group"},
        {"*","Star"},{"**","Double star"},{"*Ass","Star association"},{"GCl","Globular cluster"},
        {"OCl","Open cluster"},{"Cl+N","Cluster + nebula"},{"PN","Planetary nebula"},
        {"HII","HII region"},{"Neb","Nebula"},{"EmN","Emission nebula"},{"RfN","Reflection nebula"},
        {"DrkN","Dark nebula"},{"SNR","Supernova remnant"},{"Nova","Nova"},{"Other","Other"}
    };
    for (size_t i=0; i<sizeof types/sizeof *types; ++i)
        if (!strcmp(sky_kind(o),types[i][0])) return types[i][1];
    return sky_kind(o);
}

static void designation(const SkyObject *o, char *s, size_t size)
{
    if (o->messier) snprintf(s,size,"M%d",o->messier);
    else snprintf(s,size,"%s",sky_id(o));
}

static float dot3(SkyVector a, SkyVector b)
{
    return a.x*b.x+a.y*b.y+a.z*b.z;
}

static const char *bearing(float az)
{
    return isfinite(az) ? compass[(int)roundf(az/22.5f)%16] : "--";
}

static void dial(FcmCanvas *c, const FcmTheme *t, SkyLook target, SkyLook sun)
{
    const int x=126, y=245;
    uint32_t ink=target.alt>=0 ? MINT : VIOLET;
    dot(c,x,y,27,t->panel,.75f);
    fcm_circle(c,x,y,54,1,t->muted,.6f);
    fcm_circle(c,x,y,32,1,t->muted,.25f);
    for (int i=0; i<72; ++i) {
        float dx=sinf(i*5*RAD), dy=-cosf(i*5*RAD), r=i%9?50:42;
        fcm_line(c,x+dx*r,y+dy*r,x+dx*54,y+dy*54,i%9?1:2,t->muted,.8f);
        if (i%18==0) center(c,(int)(x+dx*65), (int)(y+dy*65)-5,10,t->text,compass[i/9*2]);
    }
    if (isfinite(sun.az)) {
        float dx=sinf(sun.az*RAD), dy=-cosf(sun.az*RAD);
        fcm_circle(c,x+dx*54,y+dy*54,4,sun.alt<0?1.4f:8,GOLD,1);
    }
    if (isfinite(target.az)) {
        float dx=sinf(target.az*RAD), dy=-cosf(target.az*RAD);
        fcm_line(c,x-dx*23,y-dy*23,x+dx*46,y+dy*46,8,ink,.12f);
        fcm_line(c,x-dx*23,y-dy*23,x+dx*46,y+dy*46,2,ink,1);
        for (int i=-1; i<=1; i+=2)
            fcm_line(c,x+dx*46,y+dy*46,x+dx*31+i*dy*7,y+dy*31-i*dx*7,2,ink,1);
    }
    star(c,x,y,3,ink);
}

/* The next 24 hours, starting at the left edge. Use the same sidereal
 * rotation for the curve and event times. Gold shading follows the Sun. */
static void path(FcmCanvas *c, const FcmTheme *t, const Horizon *h, SkyVector ray, SkyLook look)
{
    char buf[64];
    if (look.rise<0) label(c,60,343,12,look.alt>=0?MINT:VIOLET,
                           look.alt>=0 ? "ALWAYS ABOVE" : "ALWAYS BELOW");
    const int events[]={look.rise,look.set,look.transit};
    static const char *const names[]={"RISE","SET","PEAK"};
    static const int columns[]={60,166,263};
    for (int i=0; i<3; ++i) {
        if (events[i]<0) continue;
        unsigned at=h->utc+(unsigned)events[i];
        snprintf(buf,sizeof buf,"%s %02u:%02u",names[i],at/60%24,at%60);
        label(c,columns[i],344,10,t->text,buf);
        if (at/1440!=h->utc/1440)
            label(c,columns[i]+fcm_text_width(buf,10,1)+3,341,9,t->accent,"+");
    }
    float lat=(float)h->site.lat*RAD;
    float a=sinf(lat)*dot3(ray,h->pole), b=cosf(lat)*dot3(ray,h->meridian);
    float d=cosf(lat)*dot3(ray,h->axes.east);
    float last=0;
    for (int i=0; i<=144; ++i) {
        float u=i*(360.98565f*RAD/144);
        float z=a+b*cosf(u)+d*sinf(u);
        float y=398-31*asinf(fminf(1,fmaxf(-1,z)))/(90*RAD);
        int x=61+2*i;
        float lon,decl;
        subsolar(h->utc+(unsigned)i*10,&lon,&decl);
        float day=sinf(lat)*sinf(decl)+cosf(lat)*cosf(decl)*cosf((float)h->site.lon*RAD-lon);
        fcm_line(c,x,368,x,427,2,day>0?GOLD:t->secondary,day>0?.13f:.08f);
        if (i) fcm_line(c,x-2,last,x,y,1.9f,z>=0?MINT:VIOLET,1);
        else star(c,x,y,2,z>=0?MINT:VIOLET);
        last=y;
    }
    fcm_line(c,60,398,351,398,1,t->muted,.55f);
    for (int x=133; x<349; x+=72) fcm_line(c,x,394,x,402,1,t->muted,.8f);
    label(c,60,445,10,t->muted,"NOW / 24H     GOLD = DAYLIGHT");
}

static void local_card(FcmCanvas *c, const SkyView *v, const SkyObject *o,
                       const FcmTheme *t, const Horizon *h)
{
    char buf[64];
    char time[16]="--:-- UTC";
    if (h->utc) snprintf(time,sizeof time,"%02u:%02u UTC",h->utc/60%24,h->utc%60);
    snprintf(buf,sizeof buf,"%.4f %c  %.4f %c   %s",fabs(h->site.lat),h->site.lat<0?'S':'N',
             fabs(h->site.lon),h->site.lon<0?'W':'E',time);
    fit(c,60,146,305,10,t->accent,buf);
    if (!h->utc) {
        label(c,60,214,13,t->muted,"UTC CLOCK UNAVAILABLE");
        return;
    }
    SkyVector ray=sky_basis(o->ra,o->dec).sight;
    SkyLook look=sky_look(h,ray), sun=sky_look(h,h->sun);
    dial(c,t,look,sun);
    uint32_t ink=look.alt>=0 ? MINT : VIOLET;
    label(c,209,183,11,ink,look.alt>=0?"ABOVE HORIZON":"BELOW HORIZON");
    snprintf(buf,sizeof buf,"ALT %+.1f DEG",(double)look.alt);
    label(c,209,212,13,t->text,buf);
    if (isfinite(look.az)) snprintf(buf,sizeof buf,"AZ %.1f  %s",fmod(round((double)look.az*10)/10,360),bearing(look.az));
    else snprintf(buf,sizeof buf,"AZ --");
    label(c,209,241,13,t->text,buf);
    snprintf(buf,sizeof buf,"SUN %+.1f DEG",(double)sun.alt);
    label(c,209,275,11,GOLD,buf);
    label(c,209,299,10,t->muted,sun.alt>=0?"DAYLIGHT":sun.alt>=-6?"CIVIL TWILIGHT":
          sun.alt>=-12?"NAUTICAL TWILIGHT":sun.alt>=-18?"ASTRO TWILIGHT":"NIGHT");
    fcm_line(c,60,327,354,327,1,t->muted,.38f);
    if (!v->compare) path(c,t,h,ray,look);
    else {
        label(c,60,345,11,VIOLET,"ANGLES TO LOCAL HORIZON");
        for (int i=0; i<(sky_matches(o,DISKS)?4:3); ++i) {
            SkyVector pole=i<3?sky_pole(i):sky_disk(o,v->flip);
            int x=60+(i%2)*155, y=374+(i/2)*43;
            label(c,x,y,10,colors[i],i<3?planes[i]:"Disk");
            snprintf(buf,sizeof buf,"%.1f DEG",(double)sky_angle(pole,h->axes.sight));
            label(c,x,y+19,11,t->text,buf);
        }
    }
    label(c,333,445,11,t->accent,"?>");
}

static void data_card(FcmCanvas *c, const SkyView *v, const FcmTheme *t, const Horizon *h)
{
    const SkyObject *o=&sky_objects[v->selected];
    char a[64], b[64], buf[96];
    designation(o,a,sizeof a);
    if (o->messier) snprintf(buf,sizeof buf,"%s / %s   %s",a,sky_id(o),sky_constellation(o));
    else snprintf(buf,sizeof buf,"%s   %s",a,sky_constellation(o));
    fit(c,60,80,h?182:306,12,t->accent,buf);
    fit(c,60,h?112:106,304,h?21:24,t->text,*sky_name(o) ? sky_name(o) : a);
    if (h && !v->catalog) {
        local_card(c,v,o,t,h);
        return;
    }
    snprintf(buf,sizeof buf,"%s  %s",description(o),sky_subtype(o));
    fit(c,60,146,306,12,t->muted,buf);
    fcm_line(c,60,173,354,173,1,t->muted,.42f);
    snprintf(buf,sizeof buf,"RA %.3f   DEC %+.3f",(double)o->ra,(double)o->dec);
    fit(c,60,189,303,12,t->text,buf);
    if (isfinite(o->pc)) {
        double ly=(double)o->pc*3.26156378;
        if (ly>=1e6) snprintf(a,sizeof a,"%.2f MLY",ly/1e6);
        else if (ly>=1000) snprintf(a,sizeof a,"%.2f KLY",ly/1000);
        else snprintf(a,sizeof a,"%.1f LY",ly);
    } else snprintf(a,sizeof a,"DIST --");
    label(c,60,217,12,t->accent,a);
    if (o->band) snprintf(b,sizeof b,"%c MAG %.2f",o->band,(double)o->mag);
    else snprintf(b,sizeof b,"MAG --");
    label(c,222,217,11,t->text,b);
    if (o->source&HYG) {
        if (isfinite(o->bv)) snprintf(buf,sizeof buf,"COLOR B-V   %+.2f",(double)o->bv);
        else snprintf(buf,sizeof buf,"COLOR B-V   --");
    } else {
        if (isfinite(o->major)) snprintf(a,sizeof a,"%.2f",(double)o->major);
        else snprintf(a,sizeof a,"--");
        if (isfinite(o->minor)) snprintf(b,sizeof b,"%.2f",(double)o->minor);
        else snprintf(b,sizeof b,"--");
        snprintf(buf,sizeof buf,"SIZE  %.10s X %.10s ARCMIN",a,b);
    }
    fit(c,60,245,303,11,t->text,buf);
    if (isfinite(o->rv)) snprintf(a,sizeof a,"RV %+.1f KM/S",(double)o->rv);
    else snprintf(a,sizeof a,"RV --");
    if (isfinite(o->redshift)) snprintf(buf,sizeof buf,"%s   Z %+.5f",a,(double)o->redshift);
    else snprintf(buf,sizeof buf,"%s",a);
    fit(c,60,273,303,11,t->muted,buf);
    fcm_line(c,60,300,354,300,1,t->muted,.35f);
    /* A magnified tangent-plane diagram, independent of chart zoom or pan. */
    fcm_circle(c,128,370,53,1,t->muted,.5f);
    fcm_line(c,128,312,128,428,1,t->muted,.36f);
    fcm_line(c,70,370,186,370,1,t->muted,.36f);
    label(c,139,313,9,t->muted,"N");
    label(c,58,365,9,t->muted,"E");
    if (isfinite(o->pa)) {
        bool tilted=sky_matches(o,DISKS);
        disk(c,o,128,370,(SkyPoint){-sinf(o->pa*RAD),-cosf(o->pa*RAD)},51);
        label(c,208,321,10,tilted ? MINT : CYAN,tilted ? "DISK MODEL" : "SKY AXIS");
        snprintf(buf,sizeof buf,"PA  %.1f DEG",(double)o->pa);
        label(c,208,349,12,t->text,buf);
        if (tilted) snprintf(buf,sizeof buf,"INC %.1f DEG",(double)o->incl);
        else snprintf(buf,sizeof buf,"INC --");
        label(c,208,375,12,t->text,buf);
        if (isfinite(o->image_pa) && o->image_pa!=o->pa)
            snprintf(buf,sizeof buf,"SIZE PA %.1f",(double)o->image_pa);
        else snprintf(buf,sizeof buf,"%s",tilted ? "0 FACE ON" : "AXIS ONLY");
        fit(c,208,403,148,10,t->muted,buf);
    } else {
        SkyVector ray=sky_basis(o->ra,o->dec).sight;
        star(c,128,370,6,t->accent);
        label(c,208,321,10,t->accent,"PLANE OFFSET");
        for (int i=0; i<SKY_PLANES; ++i) {
            snprintf(buf,sizeof buf,"%s %4.1f DEG",i==0?"GAL":i==1?"ECL":"SUN",
                     (double)(90-sky_angle(ray,sky_pole(i))));
            label(c,208,350+25*i,11,colors[i],buf);
        }
    }
    const char *base=o->source&HYG ? "HYG 4.1" : o->source&OPEN_NGC ? "OPENNGC" : "CS4G";
    const char *extra=o->source&VDM ? " + VDM19" : o->source&HUBBLE ? " + HUBBLE" :
                      o->source&CLOUDS ? " + CLOUDS" : o->source&KRAUSE ? " + CS4G + K06" :
                      (o->source&(OPEN_NGC|CS4G))==(OPEN_NGC|CS4G) ? " + CS4G" : "";
    snprintf(buf,sizeof buf,"%s%s%s / J2000",base,extra,o->source&IR_AXIS ? " IR" : "");
    fit(c,60,445,264,10,t->muted,buf);
    label(c,333,445,11,t->accent,"?>");
}

static float scale(const SkyView *v)
{
    return (WIDTH*.5f)/tanf(fields[v->zoom]*RAD*.25f);
}

static bool project(SkyBasis view, SkyVector ray, float k, SkyPoint *p)
{
    if (!sky_project(view,ray,k,p)) return false;
    p->x+=CX;
    p->y+=CY;
    return true;
}

static bool on_screen(const FcmCanvas *c, SkyPoint p)
{
    int margin=extra_width(c);
    return p.x>=-margin && p.x<VIEW_W+margin && p.y>=0 && p.y<VIEW_H;
}

static bool in_chart(SkyPoint p)
{
    return p.x>=LEFT && p.x<LEFT+WIDTH && p.y>=TOP && p.y<TOP+HEIGHT;
}

static SkyVector span(SkyVector u, SkyVector v, float angle)
{
    float x=cosf(angle), y=sinf(angle);
    return (SkyVector){x*u.x+y*v.x,x*u.y+y*v.y,x*u.z+y*v.z};
}

static SkyBasis plane_basis(SkyVector pole)
{
    return sky_basis(atan2f(pole.y,pole.x)/RAD,atan2f(pole.z,hypotf(pole.x,pole.y))/RAD);
}

/* Sample only the portion of the RA/Dec graticule near the visible field.
 * Widen the RA window near the poles, where all meridians converge. */
static void grid(FcmCanvas *c, const SkyView *v, SkyBasis view, float k, float radius)
{
    static const float spacing[]={30,15,10,5,2,1,.25f,.05f};
    float step=spacing[v->zoom];
    float polar=fabsf(v->dec)+radius;
    float span_ra=polar>=90 ? 180 : fminf(180,radius/cosf(polar*RAD));
    float ra_step=step;
    while (span_ra>ra_step*14) ra_step*=2;
    for (int pass=0; pass<2; ++pass) {
        float center_angle=pass ? v->dec : v->ra;
        float extent=pass ? radius : span_ra;
        float delta=pass ? step : ra_step;
        int low=(int)ceilf((center_angle-extent)/delta);
        int high=(int)floorf((center_angle+extent)/delta);
        for (int i=low; i<=high; ++i) {
            float angle=delta*i;
            SkyPoint p={0};
            bool last=false;
            for (int j=-60; j<=60; ++j) {
                float ra=pass ? v->ra+j*span_ra/60 : angle;
                float dec=pass ? angle : v->dec+j*radius/60;
                SkyPoint q;
                bool ok=fabsf(dec)<=90 && project(view,sky_basis(ra,dec).sight,k,&q);
                if (last && ok) fcm_line(c,p.x,p.y,q.x,q.y,1,0x8aa5ce,.15f);
                if (ok) p=q;
                last=ok;
            }
        }
    }
}

static void guides(FcmCanvas *c, const SkyView *v, SkyBasis view, float k, float arc, const Horizon *h)
{
    for (int i=0; i<SKY_PLANES+(h!=NULL); ++i) {
        bool horizon=i==SKY_PLANES;
        if (!horizon && v->hidden[i]) continue;
        SkyBasis b=horizon?h->axes:plane_basis(sky_pole(i));
        uint32_t ink=horizon?VIOLET:colors[i];
        SkyPoint p={0};
        bool last=false;
        /* Sample the visible arc near the point closest to the view. Keep
         * the dash lengths and curvature smooth even at maximum zoom. */
        float a=atan2f(dot3(b.north,view.sight),dot3(b.east,view.sight));
        float step=fminf(RAD,8/k);
        int n=(int)ceilf((arc>=90*RAD ? 180*RAD : arc)/step);
        for (int j=-n; j<=n; ++j) {
            SkyPoint q;
            bool ok=project(view,span(b.east,b.north,a+j*step),k,&q);
            if (last && ok && (i!=SOLAR_EQUATOR || (unsigned)j%4<2)) {
                if (i==MILKY_WAY) {
                    fcm_line(c,p.x,p.y,q.x,q.y,38,CYAN,.028f);
                    fcm_line(c,p.x,p.y,q.x,q.y,19,CYAN,.05f);
                }
                fcm_line(c,p.x,p.y,q.x,q.y,6,ink,.12f);
                fcm_line(c,p.x,p.y,q.x,q.y,horizon?2:1.35f,ink,.95f);
            }
            if (ok) p=q;
            last=ok;
        }
    }
}

static void horizon_label(FcmCanvas *c, SkyPoint p, int gap, uint32_t ink, const char *name)
{
    if (!in_chart(p)) return;
    float margin=fcm_text_width(name,10,1)*.5f+2;
    int x=(int)fmaxf(LEFT+margin,fminf(LEFT+WIDTH-margin,p.x));
    int y=(int)p.y+gap;
    if (y>TOP+HEIGHT-13) y=(int)p.y-gap-10;
    center(c,x,y,10,ink,name);
}

/* Sign of the zenith dot product after inverse stereographic projection.
 * Dim complete spans so the ground follows the horizon at every zoom. */
static void ground(FcmCanvas *c, SkyBasis view, float k, const Horizon *h)
{
    SkyVector up=h->axes.sight;
    float a=dot3(up,view.sight), b=-2*dot3(up,view.east), d=-2*dot3(up,view.north);
    /* Work in physical scanlines. Clip a logical fill to the exact span
     * under the horizon, including half-unit boundaries at 2x. */
    FcmCanvas span_canvas=*c;
    float pixels=k*density(c);
    int cx=raster_x(c,CX), cy=raster_y(c,CY);
    for (int y=c->top; y<c->bottom; ++y) {
        float v=(y-cy)/pixels, base=a*(1-v*v)+d*v;
        int start=-1;
        for (int x=c->left; x<=c->right; ++x) {
            float u=(x-cx)/pixels;
            if (x<c->right && base+u*(b-a*u)<0) {
                if (start<0) start=x;
            } else if (start>=0) {
                span_canvas.left=start;
                span_canvas.right=x;
                span_canvas.top=y;
                span_canvas.bottom=y+1;
                fcm_box(&span_canvas,-BLEED,0,VIEW_W+2*BLEED,VIEW_H,0,0x221636,0x221636,.65f);
                start=-1;
            }
        }
    }
    c->calls=span_canvas.calls;
    if (fabs(h->site.lat)<90) for (int i=0; i<8; ++i) {
        SkyPoint p;
        SkyVector ray=span(h->axes.north,h->axes.east,45*RAD*i);
        if (project(view,ray,k,&p) && p.x>=LEFT+14 && p.x<=LEFT+WIDTH-14 &&
            p.y>=TOP+10 && p.y<TOP+HEIGHT-10) {
            int x=(int)p.x,y=(int)p.y;
            fcm_box(c,x-14,y-10,28,21,5,0x281c40,0x281c40,1);
            center(c,x,y-5,11,VIOLET,compass[i*2]);
        }
    }
    SkyPoint p;
    if (project(view,up,k,&p) && on_screen(c,p)) {
        fcm_circle(c,p.x,p.y,8,1.5f,VIOLET,1);
        dot(c,p.x,p.y,2,VIOLET,1);
        horizon_label(c,p,13,VIOLET,"ZENITH");
    }
    if (project(view,h->sun,k,&p) && on_screen(c,p)) {
        star(c,p.x,p.y,5,GOLD);
        horizon_label(c,p,17,GOLD,"SUN");
    }
}

static uint32_t star_color(const SkyObject *o)
{
    if (!isfinite(o->bv)) return 0xe2efff;
    return o->bv<.5f ? fcm_mix(0x79aeff,0xf7fcff,o->bv+.45f) :
                       fcm_mix(0xfff5dd,0xff8c52,(o->bv-.5f)*.72f);
}

static void pinpoint(FcmCanvas *c, SkyPoint p, uint32_t ink, float opacity)
{
    /* Keep the fractional projection for faint objects on the denser chart. */
    if (density(c)>1) dot(c,p.x,p.y,.55f,ink,opacity);
    else fcm_dot(c,(int)p.x,(int)p.y,ink,opacity);
}

static void marker(FcmCanvas *c, const SkyObject *o, SkyBasis view, SkyPoint p, const SkyView *v)
{
    bool prominent=o->messier || *sky_name(o);
    bool detail=v->zoom>=2;
    if (sky_matches(o,STARS)) {
        float r=isfinite(o->mag) ? fmaxf(.65f,2.3f-o->mag*.31f) : .8f;
        uint32_t ink=star_color(o);
        if (r>1.6f) star(c,p.x,p.y,r,ink);
        else if (r>1 || detail || prominent) dot(c,p.x,p.y,r,ink,.95f);
        else pinpoint(c,p,ink,.6f);
    } else if (sky_matches(o,GALAXIES)) {
        bool tilted=sky_matches(o,DISKS);
        uint32_t ink=tilted ? MINT : CYAN;
        if (isfinite(o->pa) && (v->filter==DISKS || v->filter==GALAXIES || prominent || detail)) {
            SkyPoint u=sky_axis(view,o);
            float r=prominent ? 5 : detail ? 4 : 2;
            if (v->filter==DISKS) r+=2;
            if (tilted && r>=4) {
                float ratio=cosf(o->incl*RAD);
                ring(c,p.x,p.y,u,(SkyPoint){-u.y*ratio,u.x*ratio},r,1,ink,.63f,12);
            }
            fcm_line(c,p.x-r*u.x,p.y-r*u.y,p.x+r*u.x,p.y+r*u.y,1,ink,prominent ? 1 : .64f);
        } else pinpoint(c,p,ink,v->filter==ALL_SKY ? .36f : .85f);
    } else {
        bool cluster=sky_matches(o,CLUSTERS);
        float r=prominent ? 4 : detail || v->filter!=ALL_SKY ? 2.8f : 1;
        if (cluster) fcm_circle(c,p.x,p.y,r,1,GOLD,.8f);
        if (sky_matches(o,NEBULAE)) {
            fcm_line(c,p.x-r,p.y,p.x+r,p.y,1,ROSE,.85f);
            fcm_line(c,p.x,p.y-r,p.x,p.y+r,1,ROSE,.85f);
        }
    }
}

static int pick(const FcmCanvas *c, const SkyView *v, int x, int y)
{
    /* A label and its marker take priority over unresolved neighbors.
     * For example, several stars overlap the Pleiades in the wide view. */
    for (int j=0; j<v->caption_count; ++j) {
        SkyCaption r=v->captions[j];
        if (x>=r.x-13 && x<=r.x+r.w+4 && y>=r.y-5 && y<=r.y+15) return r.index;
    }
    SkyBasis view=sky_basis(v->ra,v->dec);
    float k=scale(v), best=15*15;
    int result=-1;
    for (int i=0; i<sky_count; ++i) {
        const SkyObject *o=&sky_objects[i];
        SkyPoint p;
        if (!sky_matches(o,v->filter) || !project(view,sky_basis(o->ra,o->dec).sight,k,&p) ||
            !on_screen(c,p)) continue;
        float d=(p.x-x)*(p.x-x)+(p.y-y)*(p.y-y);
        if (d>4 && (o->messier || *sky_name(o) || o->mag<3)) d*=.42f;
        if (d<best) { best=d; result=i; }
    }
    return result;
}

/* White dashes show catalog dimensions at chart scale. The mint disk and
 * cyan axis are enlarged symbols, so keep them independent of this outline. */
static void extent(FcmCanvas *c, const SkyObject *o, SkyBasis view, float k)
{
    if (!isfinite(o->minor) || !isfinite(o->major) ||
        (!isfinite(o->image_pa) && o->major!=o->minor) || o->major*k*RAD/120<15) return;
    SkyBasis b=sky_basis(o->ra,o->dec);
    float pa=isfinite(o->image_pa) ? o->image_pa*RAD : 0;
    SkyVector major=span(b.north,b.east,pa), minor=span(b.north,b.east,pa+90*RAD);
    float a=tanf(o->major*RAD/120), d=tanf(o->minor*RAD/120);
    SkyPoint p={0};
    bool last=false;
    for (int i=0; i<=160; ++i) {
        float angle=360*RAD*i/160, x=a*cosf(angle), y=d*sinf(angle);
        float m=1/sqrtf(1+x*x+y*y);
        SkyVector ray={m*(b.sight.x+x*major.x+y*minor.x),m*(b.sight.y+x*major.y+y*minor.y),
                       m*(b.sight.z+x*major.z+y*minor.z)};
        SkyPoint q;
        bool ok=project(view,ray,k,&q);
        if (ok && last && i%4<2) fcm_line(c,p.x,p.y,q.x,q.y,1.35f,0xf8fbff,.9f);
        if (ok) p=q;
        last=ok;
    }
}

static void starfield(FcmStage *s, SkyView *v, const FcmTheme *t, const Horizon *h, float pass_scale)
{
    FcmCanvas *c=&s->canvas;
    fcm_profile(s,"Background");
    fcm_box(c,-BLEED,0,VIEW_W+2*BLEED,VIEW_H,0,0x020813,0x0a1729,1);
    float k=pass_scale>0 ? pass_scale : scale(v);
    SkyBasis view=sky_basis(v->ra,v->dec);
    bool chart=!v->compare && !v->search && !v->guide;
    SkyPoint target={0};
    const SkyObject *o=&sky_objects[v->selected];
    bool visible=pass_scale==0 && chart && project(view,sky_basis(o->ra,o->dec).sight,k,&target) && in_chart(target);
    /* Declination separation is a lower bound on angular separation.
     * Include the whole screen and the outer glow of the Galactic equator. */
    float reach=hypotf(fmaxf(CX,VIEW_W-CX)+extra_width(c),fmaxf(CY,VIEW_H-CY))+20;
    float arc=2*atanf(reach/k);
    float radius=arc/RAD;
    if (chart) {
        fcm_profile(s,"Reference circles");
        grid(c,v,view,k,radius);
        guides(c,v,view,k,arc,h);
        if (pass_scale==0) extent(c,o,view,k);
    }
    fcm_profile(s,"Catalog objects");
    v->caption_count=0;
    int last_label=-1;
    /* Draw the brightest objects and the guided tour last. */
    for (int i=sky_count-1; i>=0; --i) {
        const SkyObject *p=&sky_objects[i];
        SkyPoint q;
        if (fabsf(p->dec-v->dec)>radius || (visible && i==v->selected) || !sky_matches(p,v->filter) ||
            !project(view,sky_basis(p->ra,p->dec).sight,k,&q) || !on_screen(c,q)) continue;
        if (last_label<0 && in_chart(q)) last_label=i;
        marker(c,p,view,q,v);
    }
    if (!chart) return;
    if (h) {
        fcm_profile(s,"Local horizon");
        ground(c,view,k,h);
    }
    fcm_profile(s,"Chart labels");
    for (int i=0; i<=last_label && v->caption_count<10; ++i) {
        const SkyObject *p=&sky_objects[i];
        if (fabsf(p->dec-v->dec)>radius) continue;
        if (i==v->selected || (!p->messier && !*sky_name(p) && v->zoom<2) || !sky_matches(p,v->filter)) continue;
        SkyPoint q;
        if (!project(view,sky_basis(p->ra,p->dec).sight,k,&q) || !in_chart(q)) continue;
        char tag[32];
        designation(p,tag,sizeof tag);
        const char *name=p->source&HYG && *sky_name(p) ? sky_name(p) : tag;
        int x=(int)q.x+8, y=(int)q.y-5, w=(int)fcm_text_width(name,10,1);
        if (x+w>LEFT+WIDTH-6 || y<TOP+9 || y>TOP+HEIGHT-20 ||
            (!visible && y<TOP+38 && x<LEFT+271) ||
            (y>TOP+HEIGHT-42 && (x<LEFT+240 || (h && x+w>LEFT+WIDTH-228))) ||
            (visible && fabsf(q.y-target.y)<58 && x+w>target.x-105 && x<target.x+105)) continue;
        bool fits=true;
        for (int j=0; j<v->caption_count; ++j) {
            SkyCaption r=v->captions[j];
            if (fabsf((float)(y-r.y))<36 && x<r.x+r.w+48 && x+w+48>r.x) fits=false;
        }
        if (!fits) continue;
        v->captions[v->caption_count++]=(SkyCaption){x,y,w,i};
        fcm_box(c,x-2,y-3,w+6,17,2,t->background,t->background,.75f);
        label(c,x,y,10,t->text,name);
    }
    if (pass_scale>0) return;
    if (visible) {
        float x=target.x, y=target.y;
        if (isfinite(o->pa)) disk(c,o,x,y,sky_axis(view,o),30);
        else star(c,x,y,4,o->source&HYG ? star_color(o) : MINT);
        for (int i=0; i<4; ++i)
            fcm_arc(c,x,y,36,(i*90-13)*RAD,26*RAD,1.8f,t->text,.95f);
        char tag[32];
        designation(o,tag,sizeof tag);
        int w=(int)fcm_text_width(tag,11,1)+16;
        int tx=(int)fmaxf(LEFT+4,fminf(LEFT+WIDTH-w-4,x-w*.5f));
        int ty=(int)y+(y<TOP+72 ? 40 : -61);
        fcm_box(c,tx,ty,w,22,5,MINT,MINT,1);
        label(c,tx+8,ty+5,11,0x05212c,tag);
    } else {
        fcm_box(c,LEFT+10,TOP+9,257,25,5,t->panel,t->panel,.92f);
        label(c,LEFT+20,TOP+16,10,t->text,"OFF CHART / TAP CENTER");
    }
    if (!visible || target.x>LEFT+292 || target.y<TOP+HEIGHT-74) {
        char text[48];
        if (v->panned || v->zoom)
            snprintf(text,sizeof text,"RA %.3f  DEC %+.3f",(double)fmodf(v->ra+360,360),(double)v->dec);
        else snprintf(text,sizeof text,"DRAG / TAP TO SELECT");
        fcm_box(c,LEFT+6,TOP+HEIGHT-28,234,23,5,t->background,t->background,.87f);
        label(c,LEFT+14,TOP+HEIGHT-21,10,t->muted,text);
    }
    if (h && (!visible || target.x<LEFT+WIDTH-259 || target.y<TOP+HEIGHT-74)) {
        fcm_box(c,LEFT+WIDTH-218,TOP+HEIGHT-28,212,23,5,t->background,t->background,.87f);
        label(c,LEFT+WIDTH-208,TOP+HEIGHT-21,10,VIOLET,"HORIZON / DIM BELOW");
    }
}

void sky_pass_field(FcmStage *s, const FcmTheme *t, const Horizon *local,
                    float ra, float dec, float k)
{
    SkyView v={.ra=ra,.dec=dec};
    starfield(s,&v,t,local,k);
}

static SkyPoint ortho(SkyBasis view, SkyVector p)
{
    return (SkyPoint){-dot3(view.east,p),-dot3(view.north,p)};
}

/* Illustrative radii, translated to one origin. Render the far halves
 * first, leaving every intersection visible through the translucent grids. */
static void plane(FcmCanvas *c, SkyBasis view, SkyVector normal, float r, uint32_t ink, bool front)
{
    SkyBasis b=plane_basis(normal);
    float a=atan2f(dot3(view.sight,b.north),dot3(view.sight,b.east));
    SkyPoint u=ortho(view,span(b.east,b.north,a-90*RAD));
    SkyPoint v=ortho(view,span(b.east,b.north,a));
    float x=673, y=CY;
    for (int i=1; i<=5; ++i) {
        float size=r*i/5, px=x+u.x*size, py=y+u.y*size;
        for (int j=1; j<=72; ++j) {
            float angle=j*2.5f*RAD*(front?-1:1);
            float dx=cosf(angle)*size, dy=sinf(angle)*size;
            float qx=x+dx*u.x+dy*v.x, qy=y+dx*u.y+dy*v.y;
            if (i==5) {
                fcm_line(c,px,py,qx,qy,6,ink,front?.12f:.06f);
                if (j%6==0) fcm_line(c,x,y,qx,qy,1,ink,front?.28f:.14f);
            }
            fcm_line(c,px,py,qx,qy,i==5?1.9f:1,ink,(front?1:.5f)*(i==5?1:.35f));
            px=qx;
            py=qy;
        }
    }
    if (front) {
        SkyPoint pole=ortho(view,normal);
        fcm_line(c,x-pole.x*r,y-pole.y*r,x+pole.x*r,y+pole.y*r,1.2f,ink,.6f);
        for (int side=-1; side<=1; side+=2) dot(c,x+side*pole.x*r,y+side*pole.y*r,2.5f,ink,1);
    }
}

static void compare(FcmCanvas *c, SkyView *v, const FcmTheme *t, const Horizon *h)
{
    const SkyObject *o=&sky_objects[v->selected];
    bool tilted=sky_matches(o,DISKS);
    SkyBasis view=sky_basis(v->yaw,v->pitch);
    SkyVector poles[4]={sky_pole(0),sky_pole(1),sky_pole(2),{0}};
    if (tilted) poles[3]=sky_disk(o,v->flip);
    for (int i=0; i<2; ++i) {
        if (h) plane(c,view,h->axes.sight,139,VIOLET,i!=0);
        for (int p=0; p<(tilted?4:3); ++p) {
            if (p<3 && v->hidden[p]) continue;
            plane(c,view,poles[p],p==3?125:146,colors[p],i!=0);
        }
    }
    star(c,673,CY,3,0xf4fdff);
    label(c,402,132,10,t->muted,"COMMON CENTER");
    if (h) label(c,402,158,10,VIOLET,"HORIZON");
    label(c,402,397,10,t->text,"DRAG TO ROTATE");
    char buf[64], name[32];
    designation(o,name,sizeof name);
    bool two=tilted && o->incl>0 && o->incl<90;
    if (two) snprintf(buf,sizeof buf,"%s / TILT %c",name,v->flip?'B':'A');
    else if (tilted) snprintf(buf,sizeof buf,"%s / DISK",name);
    else snprintf(buf,sizeof buf,"REFERENCE ANGLES");
    fit(c,877,143,259,15,tilted?MINT:t->accent,buf);
    label(c,877,174,10,t->muted,tilted ? "ANGLE TO DISK" : "BETWEEN PLANES");
    static const char *const pairs[]={"GAL / ECL","ECL / SUN","SUN / GAL"};
    for (int i=0; i<3; ++i) {
        float angle=sky_angle(poles[i],poles[tilted ? 3 : (i+1)%3]);
        label(c,877,210+38*i,11,colors[i],tilted ? planes[i] : pairs[i]);
        snprintf(buf,sizeof buf,"%4.1f DEG",(double)angle);
        label(c,1054,210+38*i,11,t->text,buf);
    }
    fcm_line(c,877,322,1135,322,1,t->muted,.35f);
    label(c,877,345,10,t->text,two ? "NEAR SIDE NOT IN TABLE" :
          tilted ? (o->incl==0 ? "FACE ON" : "EDGE ON") : "NO DISK ORIENTATION");
    label(c,877,373,10,t->muted,two ? "A / B SHOW BOTH TILTS" :
          tilted ? "TILTS COINCIDE" : "TRY THE DISKS FILTER");
    label(c,877,397,10,t->muted,"ORIENTATION ONLY");
}

void sky_reset(SkyView *v)
{
    *v=(SkyView){.ra=48,.dec=27,.yaw=303,.pitch=19};
}

static void select_object(SkyView *v, int index)
{
    const SkyObject *o=&sky_objects[index];
    v->selected=index;
    v->ra=o->ra;
    v->dec=o->dec;
    v->panned=false;
    v->flip=false;
}

static void step_object(SkyView *v, int delta)
{
    int i=v->selected;
    for (int j=0; j<sky_count; ++j) {
        i=(i+delta+sky_count)%sky_count;
        if (sky_matches(&sky_objects[i],v->filter)) { select_object(v,i); break; }
    }
}

static void gesture(FcmStage *s, SkyView *v)
{
    /* The first matching region owns the contact. Leave the exposed margins
     * available for panning, but never pick through a control or the card. */
    if (!v->compare) fcm_region(s,"Object card",CARD_X,CARD_Y,CARD_W,CARD_H);
    int ev=v->compare ? fcm_region(s,"Plane model",LEFT,TOP,WIDTH,HEIGHT) :
                        fcm_region(s,SKY_CHART_REGION,-BLEED,CHART_TOUCH_Y,VIEW_W+2*BLEED,FOOTER_Y-CHART_TOUCH_Y);
    int x=s->input.touch.x, y=s->input.touch.y;
    if (ev&FCM_PRESS) {
        v->press_x=x;
        v->press_y=y;
        v->moved=false;
    } else if (ev&(FCM_HIT|FCM_RELEASE)) {
        if (fabsf((float)(x-v->press_x))>4 || fabsf((float)(y-v->press_y))>4) v->moved=true;
        if (v->moved) {
            float dx=(float)x-s->previous.x, dy=(float)y-s->previous.y;
            if (v->compare) {
                v->yaw=remainderf(v->yaw+dx*.45f,360);
                v->pitch=fmaxf(-90,fminf(90,v->pitch+dy*.45f));
            } else {
                float d=2/(RAD*scale(v));
                v->panned=true;
                v->ra=remainderf(v->ra+dx*d/fmaxf(.08f,cosf(v->dec*RAD)),360);
                v->dec=fmaxf(-90,fminf(90,v->dec+dy*d));
            }
        } else if ((ev&FCM_RELEASE) && !v->compare) {
            int index=pick(&s->canvas,v,v->press_x,v->press_y);
            if (index>=0) select_object(v,index);
        }
    }
}

/* Resolve the controls before projecting the sky, then paint them over
 * that same frame. Reuse the hit rectangles and labels recorded by Studio. */
typedef struct {
    FcmStage *stage;
    struct { const FcmRegion *region; ObsIcon icon; } items[FCM_STAGE_REGIONS];
    const FcmRegion *held;
    int count;
} Buttons;

static bool button_at(Buttons *b, int line, ObsIcon icon, const char *name, int x, int y, int w, int h)
{
    FcmStage *s=b->stage;
    int i=s->count;
    int ev=fcm_region_at(s,name,x,y,w,h,__FILE__,line);
    if (s->count>i) {
        b->items[b->count].region=&s->regions[i];
        b->items[b->count++].icon=icon;
        if (ev&FCM_HIT) b->held=&s->regions[i];
    }
    return (ev&FCM_PRESS)!=0;
}
#define button(b,...) button_at(b,__LINE__,__VA_ARGS__)

void sky_panel(FcmCanvas *c, const FcmTheme *t, int x, int y, int w, int h, int r, uint32_t fill)
{
    fcm_box(c,x,y,w,h,r,t->muted,t->secondary,.28f);
    fcm_box(c,x+1,y+1,w-2,h-2,r-1,fill,fill,fill==t->accent?.88f:.68f);
}

static void draw_buttons(const Buttons *b, const FcmTheme *t)
{
    FcmCanvas *c=&b->stage->canvas;
    for (int i=0; i<b->count; ++i) {
        const FcmRegion *r=b->items[i].region;
        bool held=r==b->held;
        sky_panel(c,t,r->x,r->y,r->w,r->h,8,held?t->accent:t->panel);
        obs_caption(c,r->x+r->w*.5f,r->y+r->h*.5f,r->w,12,held?t->background:t->text,b->items[i].icon,r->id);
    }
}

static void search(Buttons *buttons, SkyView *v, const FcmTheme *t, const Horizon *h)
{
    FcmStage *s=buttons->stage;
    FcmCanvas *c=&s->canvas;
    static const char keys[][11]={"1234567890","QWERTYUIOP","ASDFGHJKL","ZXCVBNM"};
    int n=(int)strlen(v->query);
    int keyboard=fcm_region(s,"Search keyboard",537,139,610,312);
    if (button(buttons,ICON_BACKSPACE,"Delete",930,81,104,42) && n) { v->query[n-1]=0; v->offset=0; }
    if (button(buttons,ICON_CLOSE,"Clear",1041,81,100,42)) { v->query[0]=0; v->offset=0; }
    for (int row=0; row<4; ++row) {
        int length=(int)strlen(keys[row]), start=537+(10-length)*61/2;
        for (int i=0; i<length; ++i) {
            int x=start+i*61, y=139+row*78;
            char key[]={keys[row][i],0};
            FcmStageTouch p=s->input.touch;
            bool hit=(keyboard&FCM_HIT) && p.x>=x && p.x<x+61 && p.y>=y && p.y<y+78;
            if (hit && (keyboard&FCM_PRESS) && n<(int)sizeof v->query-1) {
                v->query[n]=key[0];
                v->query[n+1]=0;
                v->offset=0;
            }
            uint32_t bg=hit?t->secondary:t->panel;
            fcm_box(c,x+3,y+3,55,72,7,bg,bg,.78f);
            obs_caption(c,x+30,y+39,55,16,row?t->text:t->accent,ICON_NONE,key);
        }
    }
    fit(c,546,92,372,18,t->accent,*v->query?v->query:"NAME OR ID");
    int results[SKY_RESULTS];
    int count=sky_find(v->query,v->offset,results);
    char buf[96];
    int offset=v->offset;
    if (button(buttons,ICON_PREV,"Back",307,81,90,42) && v->offset>0) v->offset-=SKY_RESULTS;
    if (button(buttons,ICON_NEXT,"More",407,81,90,42) && v->offset+SKY_RESULTS<count) v->offset+=SKY_RESULTS;
    if (offset!=v->offset) count=sky_find(v->query,v->offset,results);
    int end=v->offset+SKY_RESULTS;
    if (count>SKY_RESULTS)
        snprintf(buf,sizeof buf,"%d-%d OF %d",v->offset+1,end<count?end:count,count);
    else snprintf(buf,sizeof buf,"%d %s",count,count==1?"MATCH":"MATCHES");
    fit(c,65,96,230,12,t->muted,buf);
    int hit=-1;
    if (fcm_region(s,"Search results",59,139,441,312)&FCM_PRESS)
        hit=(s->input.touch.y-139)/52;
    for (int i=0; i<SKY_RESULTS && i+v->offset<count; ++i) {
        const SkyObject *o=&sky_objects[results[i]];
        char id[32];
        designation(o,id,sizeof id);
        snprintf(buf,sizeof buf,"%s%s%s / %s",id,o->messier?" ":"",o->messier?sky_id(o):"",
                 *sky_name(o)?sky_name(o):description(o));
        int y=139+i*52;
        fcm_box(c,59,y+3,441,46,7,t->panel,t->panel,.78f);
        /* Reserve a separate column for local coordinates even on long names. */
        if (h && fcm_text_width(buf,9,1)>294) {
            size_t len=strlen(buf);
            while (len && fcm_text_width(buf,9,1)>269) buf[--len]=0;
            strcat(buf,"...");
        }
        fit(c,72,y+19,h?294:400,13,t->text,buf);
        if (h) {
            SkyLook look=sky_look(h,sky_basis(o->ra,o->dec).sight);
            snprintf(buf,sizeof buf,"%+.1f %s",(double)look.alt,bearing(look.az));
            fit(c,377,y+20,93,11,look.alt>=0?MINT:VIOLET,buf);
        }
        label(c,476,y+20,11,t->accent,">");
        if (i==hit) {
            select_object(v,results[i]);
            v->search=false;
            if (!sky_matches(o,v->filter)) v->filter=ALL_SKY;
            if (!sky_matches(o,DISKS)) v->compare=false;
        }
    }
    if (!count) label(c,65,185,13,t->muted,"TRY M31 / NGC224 / SIRIUS");
    label(c,480,499,11,t->muted,h?"ALTITUDE AND BEARING / TAP A RESULT":
          "SEARCH ALL CLASSES / TAP A RESULT");
}

static void guide(FcmCanvas *c, const FcmTheme *t, bool local)
{
    label(c,62,88,20,t->text,"READING THE SKY");
    label(c,62,132,12,t->accent,"J2000 / NORTH UP AND EAST LEFT AT CENTER");
    static const char *const legend[]={
        "Milky Way / Galactic equator",
        "Ecliptic / Earth orbital plane",
        "Solar equator / Sun rotation plane",
        "Disk model / catalog PA + inclination",
        "Sky axis / projected direction only",
        "Dashed outline / chart-scale dimensions"
    };
    static const uint32_t inks[]={CYAN,GOLD,ROSE,MINT,CYAN,0xffffff};
    for (int i=0; i<6; ++i) {
        int y=171+i*34;
        if (i==3) ring(c,80,y+5,(SkyPoint){1,0},(SkyPoint){0,.4f},15,1.4f,MINT,1,24);
        for (int j=0; j<3; ++j) {
            int x=64+j*11;
            fcm_line(c,x,y+5,x+(i==2 || i==5 ? 6 : 11),y+5,1.6f,inks[i],1);
        }
        label(c,113,y,11,inks[i],legend[i]);
    }
    label(c,62,390,11,t->text,"GOLD RINGS / CLUSTERS    PINK + / NEBULAE");
    label(c,62,426,11,t->muted,"MARKERS ARE ENLARGED FOR SELECTION");
    fcm_line(c,589,85,589,446,1,t->muted,.4f);
    if (local) {
        label(c,625,88,20,t->text,"YOUR LOCAL SKY");
        label(c,625,132,12,VIOLET,"VIOLET LINE / GEOMETRIC HORIZON");
        label(c,625,171,11,t->text,"ALT   Degrees above or below the horizon");
        label(c,625,201,11,t->text,"AZ    Clockwise from true north / 90 east");
        label(c,625,231,11,GOLD,"SUN   Gold dot on compass / hollow at night");
        label(c,625,272,11,t->text,"Next rise / set / peak in UTC");
        label(c,625,302,11,t->text,"+ means next UTC day / ticks every 6 hours");
        label(c,625,332,11,t->text,"Peak is the highest point of the daily arc");
        label(c,625,375,10,t->muted,"IGNORES TERRAIN / REFRACTION / CLOUDS");
        label(c,625,410,10,t->accent,"CATALOG SHOWS MEASUREMENTS AND SOURCES");
        label(c,480,499,10,t->muted,"LOCATION / CHANGE OR CLEAR THE OBSERVER");
        return;
    }
    label(c,625,88,20,t->text,"CATALOG NOTES");
    label(c,625,132,12,t->accent,"OFFLINE / MISSING VALUES SHOWN AS --");
    static const char *const notes[]={
        "RA / DEC   Equatorial coordinates in degrees",
        "PA         Position angle from north to east",
        "INC        0 face on / 90 edge on",
        "RV / Z     Radial velocity / redshift",
        "LY         Light years / K 1000 / M 1 million",
        "MAG        Apparent magnitude in V or B"
    };
    for (int i=0; i<6; ++i) label(c,625,171+i*30,11,t->text,notes[i]);
    label(c,625,363,10,t->muted,"HYG / DAVID NASH     OPENNGC / MATTIA VERGA");
    label(c,625,389,10,t->muted,"NASA-IPAC / CS4G    HUBBLE    VDM19    CLOUDS    K06");
    label(c,625,416,10,t->accent,"ADAPTED DATA / CC BY-SA 4.0 / SEE SKY.MD");
    label(c,480,499,10,t->muted,"CREATIVECOMMONS.ORG/LICENSES/BY-SA/4.0/");
}

static void controls(Buttons *buttons, SkyView *v, bool local)
{
    FcmStage *s=buttons->stage;
    if ((unsigned)v->selected>=(unsigned)sky_count) sky_reset(v);
    if (!v->search && !v->guide && (fcm_region(s,"Catalog guide",52,427,316,45)&FCM_PRESS))
        v->guide=true;
    if (v->guide) {
        if (button(buttons,ICON_CLOSE,"Close",1041,14,108,35)) v->guide=false;
    } else {
        if (button(buttons,v->search?ICON_CLOSE:ICON_FIND,v->search?"Close":"Find",923,14,106,35))
            v->search=!v->search;
        if (button(buttons,ICON_RESET,"Reset",1041,14,108,35)) sky_reset(v);
    }
    if (v->guide || v->search) return;
    if (local && button(buttons,v->catalog?ICON_PIN:ICON_LIST,v->catalog?"Local sky":"Catalog",245,68,116,36))
        v->catalog=!v->catalog;
    if (fcm_region(s,v->compare?"Show star chart":"Compare planes",949,72,206,37)&FCM_PRESS)
        v->compare=!v->compare;
    for (int i=0; i<SKY_PLANES; ++i) {
        int x=LEFT+188*i;
        if (fcm_region(s,planes[i],x,64,183,51)&FCM_PRESS) v->hidden[i]=!v->hidden[i];
    }
    for (int i=0; i<SKY_FILTERS; ++i) {
        int x=LEFT+i*129;
        if (fcm_region(s,filters[i],x,421,128,51)&FCM_PRESS) {
            v->filter=i;
            if (!sky_matches(&sky_objects[v->selected],i)) {
                v->selected=sky_count-1;
                step_object(v,1);
            }
        }
    }
    if (button(buttons,ICON_PREV,"Prev",472,485,82,40)) step_object(v,-1);
    if (button(buttons,ICON_NEXT,"Next",562,485,82,40)) step_object(v,1);
    const SkyObject *o=&sky_objects[v->selected];
    if (v->compare) {
        if (button(buttons,ICON_GLOBE,"Earth view",652,485,145,40)) { v->yaw=o->ra; v->pitch=o->dec; }
        if (o->incl>0 && o->incl<90 && button(buttons,ICON_SPIN,"Flip tilt",805,485,134,40)) v->flip=!v->flip;
    } else {
        if (button(buttons,ICON_TARGET,"Center",652,485,98,40)) select_object(v,v->selected);
        if (button(buttons,ICON_MINUS,"-",758,485,48,40) && v->zoom>0) --v->zoom;
        if (button(buttons,ICON_PLUS,"+",891,485,48,40) && v->zoom<LAST_ZOOM) {
            if (!v->panned) select_object(v,v->selected);
            ++v->zoom;
        }
    }
    gesture(s,v);
}

static void overlay(FcmStage *s, SkyView *v, const FcmTheme *t, const Horizon *local, const Horizon *h)
{
    FcmCanvas *c=&s->canvas;
    for (int i=0; i<SKY_PLANES; ++i) {
        int x=LEFT+188*i;
        uint32_t ink=v->hidden[i] ? t->muted : colors[i];
        sky_panel(c,t,x,72,181,37,7,t->panel);
        fcm_circle(c,x+18,90,5,v->hidden[i]?1.5f:10,ink,1);
        float height=obs_caption_height(11);
        label(c,x+33,90-height/2,height,ink,planes[i]);
    }
    sky_panel(c,t,949,72,206,37,8,t->panel);
    obs_caption(c,1052,90,206,12,t->text,v->compare?ICON_STARS:ICON_LAYERS,
                v->compare?"Star chart":"Compare planes");
    for (int i=0; i<SKY_FILTERS; ++i) {
        int x=LEFT+i*129;
        sky_panel(c,t,x,429,123,36,7,v->filter==i ? t->accent : t->panel);
        obs_caption(c,x+61,447,123,11,v->filter==i ? t->background : t->text,ICON_NONE,filters[i]);
    }
    if (v->compare) {
        fcm_profile(s,"Disk comparison");
        sky_panel(c,t,LEFT,TOP,WIDTH,HEIGHT,10,t->background);
        compare(c,v,t,h);
    } else {
        char buf[24];
        snprintf(buf,sizeof buf,"%g DEG",(double)fields[v->zoom]);
        center(c,848,500,10,t->text,buf);
    }
    fcm_profile(s,"Object details");
    sky_panel(c,t,CARD_X,CARD_Y,CARD_W,CARD_H,10,t->background);
    data_card(c,v,t,local);
}

void sky_view(FcmStage *s, SkyView *v, const FcmTheme *t, const Horizon *local)
{
    Buttons buttons={.stage=s};
    controls(&buttons,v,local!=NULL);
    const Horizon *h=local && local->utc && !v->catalog ? local : NULL;
    starfield(s,v,t,h,0);
    fcm_profile(s,"Sky controls");
    FcmCanvas *c=&s->canvas;
    sky_panel(c,t,CARD_X,OBS_HEADER_TOP,VIEW_W-2*CARD_X,OBS_HEADER_HEIGHT,10,t->background);
    sky_panel(c,t,CARD_X,FOOTER_Y,VIEW_W-2*CARD_X,VIEW_H-FOOTER_Y-5,10,t->background);
    if (v->guide || v->search) {
        sky_panel(c,t,CARD_X,CARD_Y,VIEW_W-2*CARD_X,CARD_H,10,t->background);
        if (v->guide) guide(c,t,local && !v->catalog);
        else search(&buttons,v,t,local && local->utc ? local : NULL);
    } else overlay(s,v,t,local,h);
    fcm_profile(s,"Sky buttons");
    draw_buttons(&buttons,t);
}
