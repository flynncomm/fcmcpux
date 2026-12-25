/* Observer geometry and coordinate entry. No OS clock, location access or I/O. */
#include "observer.h"
#include "weather.h"
#include <stdio.h>

#define RAD 0.017453292519943295

static double dot(SkyVector a, SkyVector b)
{
    return (double)a.x*(double)b.x+(double)a.y*(double)b.y+(double)a.z*(double)b.z;
}

/* Inverse IAU 1976 precession: bring mean-of-date directions back into
 * the same J2000 frame as the chart, including the local tangent axes. */
static SkyVector j2000(SkyVector p, double t)
{
    double a=(2306.2181+(.30188+.017998*t)*t)*t*RAD/3600;
    double b=(2004.3109-(.42665+.041833*t)*t)*t*RAD/3600;
    double c=(2306.2181+(1.09468+.018203*t)*t)*t*RAD/3600;
    double px=(double)p.x, py=(double)p.y, pz=(double)p.z;
    double u=cos(c)*px+sin(c)*py, v=cos(c)*py-sin(c)*px;
    double x=cos(b)*u+sin(b)*pz, z=cos(b)*pz-sin(b)*u;
    return (SkyVector){(float)(cos(a)*x+sin(a)*v),(float)(cos(a)*v-sin(a)*x),(float)z};
}

Horizon sky_horizon(Site site, unsigned utc)
{
    double days=utc/1440.0-10957.5, t=days/36525;
    double gst=remainder(280.46061837+360.98564736629*days+(.000387933-t/38710000)*t*t,360);
    float lst=(float)remainder(gst+site.lon,360);
    SkyBasis b=sky_basis(lst,(float)site.lat);
    float lon,lat;
    subsolar(utc,&lon,&lat);
    SkyVector sun=sky_basis((float)(gst+(double)lon/RAD),(float)((double)lat/RAD)).sight;
    return (Horizon){
        .axes={j2000(b.east,t),j2000(b.north,t),j2000(b.sight,t)},
        .meridian=j2000(sky_basis(lst,0).sight,t), .pole=j2000((SkyVector){0,0,1},t),
        .sun=j2000(sun,t), .site=site, .utc=utc
    };
}

static int next_event(double radians)
{
    return (int)round(fmod(radians/RAD+360,360)*(1440/360.98564736629));
}

SkyLook sky_look(const Horizon *h, SkyVector ray)
{
    double e=dot(h->axes.east,ray), n=dot(h->axes.north,ray), u=dot(h->axes.sight,ray);
    double r=hypot(e,n);
    SkyLook look={.alt=(float)(atan2(u,r)/RAD),.az=NAN,.rise=-1,.transit=-1,.set=-1};
    if (r>1e-6 && fabs(h->site.lat)<90) {
        look.az=(float)fmod(atan2(e,n)/RAD+360,360);
        if (look.az==360) look.az=0; /* Rounded up at the north crossing. */
    }
    /* sin(alt) = offset + amplitude * cos(hour angle). A tangent to
     * the horizon has no crossing; a celestial pole has no unique transit. */
    double x=dot(h->meridian,ray), radius=hypot(x,e), lat=h->site.lat*RAD;
    double offset=sin(lat)*dot(h->pole,ray), amplitude=cos(lat)*radius;
    if (radius>1e-6 && fabs(h->site.lat)<90) {
        double hour=atan2(-e,x);
        look.transit=next_event(-hour);
        /* Allow for roundoff in the single-precision catalog basis at tangency. */
        if (fabs(offset)<amplitude*(1-2e-7)) {
            double crossing=acos(-offset/amplitude);
            look.rise=next_event(-crossing-hour);
            look.set=next_event(crossing-hour);
        }
    }
    return look;
}

static void fill(SiteEditor *edit, Site site)
{
    snprintf(edit->number[0],sizeof edit->number[0],"%.6f",site.lat);
    snprintf(edit->number[1],sizeof edit->number[1],"%.6f",site.lon);
    edit->field=0;
    edit->replace=true;
    edit->pending=false;
}

void site_open(SiteEditor *edit, Site site)
{
    *edit=(SiteEditor){.open=true,.ticket=edit->ticket};
    if (site.active) fill(edit,site);
}

/* The keypad produces signed decimal degrees only, independent of locale. */
static bool coordinate(const char *p, int limit, double *value)
{
    bool negative=*p=='-';
    if (negative) ++p;
    if (*p<'0' || *p>'9') return false;
    double n=0, divisor=1;
    while (*p>='0' && *p<='9') n=n*10+(*p++-'0');
    if (*p=='.') {
        ++p;
        while (*p>='0' && *p<='9') {
            n=n*10+(*p++-'0');
            divisor*=10;
        }
    }
    if (*p || n>limit*divisor) return false;
    *value=(negative?-n:n)/divisor;
    return true;
}

static void key(SiteEditor *edit, char c)
{
    char *p=edit->number[edit->field];
    size_t n=strlen(p);
    edit->pending=false;
    if (c=='-') {
        if (*p=='-') memmove(p,p+1,n);
        else { memmove(p+1,p,n+1); *p='-'; }
    } else if (c=='D') {
        if (n) p[n-1]=0;
    } else if (c=='C') {
        *p=0;
    } else {
        if (edit->replace) *p=0;
        char *digits=p+(*p=='-');
        char *point=strchr(digits,'.');
        if (c=='.' && !*digits) strcpy(digits,"0");
        if (c=='.' ? !point : point ? strlen(point)<=6 : strlen(digits)<3) {
            n=strlen(p);
            p[n]=c;
            p[n+1]=0;
        }
    }
    edit->replace=false;
}

static void text(FcmCanvas *c, float x, float y, float size, uint32_t ink, const char *str)
{
    fcm_label(c,x,y,size,fmaxf(1.4f,size*.11f),1,ink,str);
}

bool site_editor(FcmStage *s, SiteEditor *edit, Site *site, Site aim, Weather *w, Site *preview)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    if (edit->pending && w->place_reply==-edit->ticket) edit->pending=false;
    if (edit->pending && w->place_reply==edit->ticket &&
        fabs(w->place_lat)<=90 && fabs(w->place_lon)<=180)
        fill(edit,(Site){w->place_lat,w->place_lon,true});

    bool cancel=fcm_button(s,"Cancel",1041,14,108,35);
    text(c,60,89,22,t->text,"OBSERVER LOCATION");
    text(c,60,128,11,t->muted,"DECIMAL DEGREES / NEGATIVE S AND W");
    static const char *const fields[]={"Latitude","Longitude"};
    for (int i=0; i<2; ++i) {
        if (fcm_region(s,fields[i],58,152+73*i,318,67)&FCM_PRESS) {
            edit->field=i;
            edit->replace=true;
            edit->pending=false;
        }
    }
    if (fcm_button(s,"Address / paste",60,348,309,49)) {
        edit->ticket=edit->ticket%INT32_MAX+1;
        edit->pending=true;
    }
    bool clear=site->active && fcm_button(s,"Clear site",60,410,148,45);
    if (fcm_button(s,"Use map aim",455,410,211,45)) fill(edit,aim);
    static const char keys[]="789456123-0.";
    static const char *const names[]={"7","8","9","4","5","6","1","2","3","+/-","0","."};
    for (int i=0; i<12; ++i) {
        int x=754+99*(i%3), y=91+93*(i/3);
        int ev=fcm_region(s,names[i],x,y,93,84);
        if (ev&FCM_PRESS) key(edit,keys[i]);
        uint32_t bg=ev&FCM_HIT ? t->secondary : t->panel;
        fcm_box(c,x,y,93,84,9,bg,bg,1);
        text(c,x+46-fcm_text_width(names[i],21,1)/2,y+31,21,i==9?t->accent:t->text,names[i]);
    }
    if (fcm_button(s,"Delete",1052,91,99,84)) key(edit,'D');
    if (fcm_button(s,"Clear",1052,184,99,84)) key(edit,'C');
    if (fcm_button(s,edit->field?"Lat":"Lon",1052,277,99,84)) {
        edit->field^=1;
        edit->replace=true;
        edit->pending=false;
    }
    bool valid[2]={coordinate(edit->number[0],90,&preview->lat),
                   coordinate(edit->number[1],180,&preview->lon)};
    preview->active=valid[0] && valid[1];
    for (int i=0; i<2; ++i) {
        int y=156+73*i;
        const char *p=edit->number[i];
        uint32_t ink=!valid[i] && *p && strcmp(p,"-") ? t->highlight :
                     edit->field==i ? t->accent : t->muted;
        fcm_box(c,60,y,309,59,8,t->panel,t->panel,1);
        if (edit->field==i) fcm_box(c,60,y+6,4,47,2,ink,ink,1);
        text(c,76,y+24,10,ink,fields[i]);
        const char *value=*p ? p : "--";
        text(c,350-fcm_text_width(value,17,1),y+21,17,t->text,value);
    }
    text(c,60,309,11,preview->active?t->accent:t->muted,
         !valid[0] ? "LATITUDE   -90 TO +90" : !valid[1] ? "LONGITUDE  -180 TO +180" :
         "APPLY TO SKY AND WEATHER");
    text(c,preview->active?514:499,98,11,t->muted,preview->active?"PREVIEW":"WEATHER AIM");
    bool apply=preview->active && (fcm_region(s,"Apply",1052,370,99,84)&FCM_PRESS);
    uint32_t bg=preview->active?t->accent:t->panel;
    fcm_box(c,1052,370,99,84,9,bg,bg,1);
    text(c,1074,406,12,preview->active?t->background:t->muted,"Apply");
    if (apply || clear || cancel) {
        if (apply) *site=*preview;
        if (clear) *site=(Site){0};
        *edit=(SiteEditor){.ticket=edit->ticket};
    }
    w->place_prompt=edit->pending ? edit->ticket : 0;
    const char *hint="COORDINATES WORK OFFLINE / SESSION ONLY";
    if (s->input.studio) hint=edit->pending ? "ADDRESS ENTRY IN STUDIO BROWSER" :
                                      "OFFLINE KEYPAD / RECORDINGS INCLUDE LOCATION";
    text(c,475,500,10,t->muted,hint);
    return apply || clear;
}
