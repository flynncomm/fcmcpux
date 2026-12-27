#include "orbit.h"
#include "weather.h"

/* CelesTrak GP, 2026-12-27 UTC. Order must match the adapter in elements.h. */
const Spacecraft spacecraft[SPACECRAFT]={
    {"ISS / ZARYA","1998-067A","CREWED STATION",
     {1798295490.137088,15.50006571,.00066129,51.6323,67.7086,170.2665,189.8454,.00010363506}},
    {"LANDSAT 8","2013-008A","EARTH IMAGING",
     {1798292858.678208,14.57114002,.00011884,98.2097,68.1961,95.9126,264.2207,.000038071118}},
    {"LANDSAT 9","2021-088A","EARTH IMAGING",
     {1798295828.016384,14.57116186,.00012205,98.2078,68.2295,103.3813,256.7522,.000042745982}},
    {"HUBBLE","1990-037B","SPACE TELESCOPE",
     {1798295695.198848,15.32694381,.00023369,28.4711,203.4875,119.1709,240.9122,.00008466868}},
    {"NOAA 20","2017-073A","POLAR WEATHER",
     {1798292245.722912,14.19556321,.00019167,98.7405,298.2656,80.1787,279.9605,.000032584468}},
    {"NAVSTAR 78","2019-056A","GPS NAVIGATION",
     {1798272391.984416,2.00556832,.00673548,55.5297,323.4867,201.915,329.6031,0}},
    {"GOES 18","2022-021A","GEO WEATHER",
     {1798298869.980672,1.00271375,.00004976,.0857,95.6318,224.6617,229.8062,0}},
    {"GOES 19","2024-119A","GEO WEATHER",
     {1798278153.816384,1.00269556,.00010843,.0358,135.1221,177.9728,212.2606,0}},
    {"SES 1","2010-016A","COMMUNICATIONS",
     {1798296177.552768,1.0027092,.00026798,.0111,353.3091,281.8342,299.7066,0}}
};

bool orbit_init(Orbit *model, Elements e)
{
    if (!elements_valid(e)) return false;
    *model=(Orbit){.elements=e,.initial={
        .whichconst=wgs72, .jdsatepoch=2440587.5+floor(e.epoch/86400),
        .jdsatepochF=fmod(e.epoch,86400)/86400, .bstar=e.bstar,
        .inclo=e.inclination*deg2rad, .nodeo=e.node*deg2rad, .ecco=e.eccentricity,
        .argpo=e.perigee*deg2rad, .mo=e.anomaly*deg2rad, .no_kozai=e.motion*twopi/1440
    }};
    return sgp4init('i',&model->initial) && !model->initial.error && model->initial.altp>0;
}

bool orbit_teme(const Orbit *model, double utc, double r[3], double v[3])
{
    /* Always start deep-space integration at epoch. A backward scrub and
     * a forward pass search must give identical positions at the same UTC. */
    ElsetRec state=model->initial;
    double dt=utc-model->elements.epoch;
    return fabs(dt)<=35*86400 && sgp4(&state,dt/60,r,v) && !state.error &&
           isfinite(r[0]+r[1]+r[2]+v[0]+v[1]+v[2]);
}

/* TEME to Earth-fixed using GMST and UTC as UT1. WGS-84 geodetic position,
 * sea-level observer, geometric angles and line-of-sight velocity in km/s. */
bool orbit_position(const Orbit *model, double utc, Site site, Position *point)
{
    double r[3],v[3];
    if (!orbit_teme(model,utc,r,v)) return false;
    const double a=6378.137, e2=.00669437999014, omega=7.2921151467e-5;
    double jd=2440587.5+utc/86400, theta=gstime(jd), c=cos(theta), s=sin(theta);
    double x=c*r[0]+s*r[1], y=c*r[1]-s*r[0], z=r[2], h=hypot(x,y);
    double lat=atan2(z,h*(1-e2));
    for (int i=0; i<4; ++i) {
        double u=sin(lat);
        lat=atan2(z+a*e2*u/sqrt(1-e2*u*u),h);
    }
    double height=h*cos(lat)+z*sin(lat)-a*sqrt(1-e2*sin(lat)*sin(lat));
    if (!(height>0)) return false;
    float slon,slat;
    subsolar(utc/60,&slon,&slat);
    double sx=cos((double)slat)*cos((double)slon), sy=cos((double)slat)*sin((double)slon);
    double sz=sin((double)slat);
    double along=x*sx+y*sy+z*sz;
    *point=(Position){.ground={atan2(y,x)/deg2rad,lat/deg2rad},.height=height,
                      .ascending=v[2]>0,.speed=hypot(hypot(v[0],v[1]),v[2]),
                      .sunlit=along>=0 || h*h+z*z-along*along>a*a};
    if (!site.active) return true;
    double co=cos(site.lon*deg2rad), so=sin(site.lon*deg2rad);
    double cl=cos(site.lat*deg2rad), sl=sin(site.lat*deg2rad), n=a/sqrt(1-e2*sl*sl);
    double dx=x-n*cl*co, dy=y-n*cl*so, dz=z-n*(1-e2)*sl;
    double east=dy*co-dx*so, forward=dx*co+dy*so;
    double north=dz*cl-forward*sl, up=dz*sl+forward*cl;
    point->az=fmod(atan2(east,north)/deg2rad+360,360);
    point->el=atan2(up,hypot(north,east))/deg2rad;
    point->range=hypot(hypot(dx,dy),dz);
    point->rate=(dx*(c*v[0]+s*v[1]+omega*y)+dy*(c*v[1]-s*v[0]-omega*x)+dz*v[2])/point->range;
    point->solar_el=asin(fmin(1,fmax(-1,cl*(sx*co+sy*so)+sl*sz)))/deg2rad;
    SkyVector ray={(float)((c*dx-s*dy)/point->range),(float)((s*dx+c*dy)/point->range),
                   (float)(dz/point->range)};
    point->ray=sky_j2000(ray,(jd-2451545)/36525);
    return true;
}

static double threshold(const Orbit *m, Site site, double lo, double hi, double mask, bool rising)
{
    while (hi-lo>.1) {
        Position p;
        double t=(lo+hi)/2;
        if (!orbit_position(m,t,site,&p)) return nan("");
        if ((p.el>=mask)==rising) hi=t;
        else lo=t;
    }
    return (lo+hi)/2;
}

static bool maximum(const Orbit *m, Site site, Pass *pass)
{
    double a=pass->rise, b=pass->set;
    if (!isfinite(a+b)) return false;
    while (b-a>.1) {
        Position left,right;
        double step=(b-a)/3;
        if (!orbit_position(m,a+step,site,&left) || !orbit_position(m,b-step,site,&right)) return false;
        if (left.el>right.el) b-=step;
        else a+=step;
    }
    pass->peak=(a+b)/2;
    return orbit_position(m,pass->peak,site,&pass->high);
}

bool orbit_predict(const Orbit *m, double utc, Site site, double mask, Schedule *schedule)
{
    *schedule=(Schedule){0};
    Position p;
    if (!site.active || !orbit_position(m,utc,site,&p)) return false;
    double period=86400/m->elements.motion;
    double step=fmin(180,period/240), start=utc;
    bool above=p.el>=mask;
    /* Include a pass already underway. An uninterrupted full day above
     * the mask is coverage, with no invented rise or set. */
    if (above) {
        do {
            start-=step;
            if (!orbit_position(m,start,site,&p)) return false;
        } while (p.el>=mask && start>utc-86400);
        above=p.el>=mask;
    }
    Pass pass={0};
    for (double t=start+step; t<=utc+86400+period+step; t+=step) {
        if (!above && t>utc+86400+step) break;
        if (!orbit_position(m,t,site,&p)) return false;
        if (above==(p.el>=mask)) {
            if (above && pass.rise==0 && t>=utc+86400) {
                schedule->continuous=true;
                break;
            }
            continue;
        }
        above=!above;
        double event=threshold(m,site,t-step,t,mask,above);
        if (!isfinite(event)) return false;
        if (above) {
            if (event>utc+86400) break;
            pass.rise=event;
        } else if (event>=utc) {
            pass.set=event;
            if (pass.rise==0 || !maximum(m,site,&pass)) return false;
            schedule->passes[schedule->count++]=pass;
            if (schedule->count==PASS_COUNT) break;
        }
    }
    return true;
}

/* First change in illumination or next equator crossing. */
double orbit_event(const Orbit *m, double utc, bool eclipse)
{
    Position p;
    if (!orbit_position(m,utc,(Site){0},&p)) return nan("");
    bool before=eclipse ? p.sunlit : p.ground.lat>=0;
    double step=86400/m->elements.motion/360;
    for (int i=1; i<=360; ++i) {
        double b=utc+step*i, a=b-step;
        if (!orbit_position(m,b,(Site){0},&p)) return nan("");
        if ((eclipse ? p.sunlit : p.ground.lat>=0)==before) continue;
        while (b-a>.1) {
            double t=(a+b)/2;
            if (!orbit_position(m,t,(Site){0},&p)) return nan("");
            if ((eclipse ? p.sunlit : p.ground.lat>=0)==before) a=t;
            else b=t;
        }
        return (a+b)/2;
    }
    return nan("");
}

static const struct { int row; Ground corners[4]; } wrs[]={
#include "wrs.inc"
};
enum { ROWS=sizeof wrs/sizeof *wrs };

Scene wrs_scene(int path, int row)
{
    int i=row>=247 ? row-247+122 : row-1;
    if (path<1 || path>233 || i<0 || i>=ROWS || wrs[i].row!=row) return (Scene){0};
    Scene scene={.path=path,.row=row};
    for (int j=0; j<4; ++j) {
        Ground p=wrs[i].corners[j];
        p.lon-=(path-1)*360.0/233;
        scene.center.lon+=p.lon/4;
        scene.center.lat+=p.lat/4;
        scene.corners[j]=(Ground){remainder(p.lon,360),p.lat};
    }
    scene.center.lon=remainder(scene.center.lon,360);
    return scene;
}

static double separation(Ground a, Ground b)
{
    double u=sin((a.lon-b.lon)*deg2rad/2), v=sin((a.lat-b.lat)*deg2rad/2);
    return v*v+u*u*cos(a.lat*deg2rad)*cos(b.lat*deg2rad);
}

Scene wrs_nearest(Ground target)
{
    Scene closest={0};
    double best=1;
    for (int i=0; i<ROWS; ++i) {
        Scene first=wrs_scene(1,wrs[i].row);
        int index=(int)round((first.center.lon-target.lon)*(233.0/360));
        Scene scene=wrs_scene(1+(index%233+233)%233,wrs[i].row);
        double d=separation(scene.center,target);
        if (d<best) { best=d; closest=scene; }
    }
    return closest;
}

/* Search the Landsat repeat cycle for a descending pass within half a
 * nominal 185 km swath. Refine local minima; this is not an imaging plan. */
double wrs_crossing(const Orbit *m, double utc, Ground center)
{
    Position p;
    double prev=2, last=2;
    for (double t=utc; t<=utc+16.1*86400; t+=120) {
        if (!orbit_position(m,t,(Site){0},&p)) return nan("");
        double d=separation(p.ground,center);
        if (last<prev && last<d && last<.005) {
            double lo=fmax(utc,t-240), hi=t;
            while (hi-lo>.5) {
                double step=(hi-lo)/3;
                Position a,b;
                if (!orbit_position(m,lo+step,(Site){0},&a) ||
                    !orbit_position(m,hi-step,(Site){0},&b)) return nan("");
                if (separation(a.ground,center)<separation(b.ground,center)) hi-=step;
                else lo+=step;
            }
            double when=(lo+hi)/2;
            if (orbit_position(m,when,(Site){0},&p) && !p.ascending &&
                sqrt(separation(p.ground,center))<sin(92.5/(2*6371))) return when;
        }
        prev=last;
        last=d;
    }
    return nan("");
}
