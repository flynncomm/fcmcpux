/* Observer geometry and coordinate entry. No OS clock, location access or I/O. */
#include "observer.h"
#include "controls.h"
#include "gazetteer.h"
#include "weather.h"
#include <stdio.h>

#define RAD 0.017453292519943295

static double dot(SkyVector a, SkyVector b)
{
    return (double)a.x*(double)b.x+(double)a.y*(double)b.y+(double)a.z*(double)b.z;
}

/* Inverse IAU 1976 precession: bring mean-of-date directions back into
 * the same J2000 frame as the chart, including the local tangent axes. */
SkyVector sky_j2000(SkyVector p, double t)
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
        .axes={sky_j2000(b.east,t),sky_j2000(b.north,t),sky_j2000(b.sight,t)},
        .meridian=sky_j2000(sky_basis(lst,0).sight,t), .pole=sky_j2000((SkyVector){0,0,1},t),
        .sun=sky_j2000(sun,t), .site=site, .utc=utc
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

void site_fill(SiteEditor *edit, Site site, int zoom, const char *label, const char *detail)
{
    edit->center=site;
    edit->zoom=zoom;
    edit->panel=SITE_BROWSE;
    snprintf(edit->label,sizeof edit->label,"%s",label);
    snprintf(edit->detail,sizeof edit->detail,"%s",detail);
    snprintf(edit->number[0],sizeof edit->number[0],"%.6f",site.lat);
    snprintf(edit->number[1],sizeof edit->number[1],"%.6f",site.lon);
    edit->field=0;
    edit->replace=true;
    edit->pending=false;
}

void site_open(SiteEditor *edit, Site site)
{
    *edit=(SiteEditor){.open=true,.ticket=edit->ticket};
    if (site.active) site_fill(edit,site,SITE_WORLD,"CURRENT SITE","TAP OR DRAG TO MOVE");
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
    if (edit->panel==SITE_ZIP) {
        size_t n=strlen(edit->zip);
        if (c=='C') edit->zip[0]=0;
        else if (c=='D' && n) edit->zip[n-1]=0;
        else if (c>='0' && c<='9' && n<5) {
            edit->zip[n]=c;
            edit->zip[n+1]=0;
        }
        return;
    }
    edit->label[0]=edit->detail[0]=0;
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

static bool action(FcmStage *s, ObsIcon icon, const char *label, bool enabled)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    bool press=enabled && (fcm_region(s,label,993,405,157,50)&FCM_PRESS);
    uint32_t bg=enabled?t->accent:t->panel;
    fcm_box(c,993,405,157,50,9,bg,bg,1);
    obs_caption(c,1071,430,157,14,enabled?t->background:t->muted,icon,label);
    return press;
}

static void keypad(FcmStage *s, SiteEditor *edit)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    bool zip=edit->panel==SITE_ZIP;
    static const char keys[]="789456123-0.";
    static const char *const names[]={"7","8","9","4","5","6","1","2","3","+/-","0","."};
    for (int i=0; i<12; ++i) {
        if (zip && (i==9 || i==11)) continue;
        int x=750+100*(i%3), y=81+78*(i/3);
        int ev=fcm_region(s,names[i],x,y,93,71);
        if (ev&FCM_PRESS) key(edit,keys[i]);
        uint32_t bg=ev&FCM_HIT ? t->secondary : t->panel;
        fcm_box(c,x,y,93,71,9,bg,bg,1);
        float h=obs_caption_height(21);
        text(c,x+46-fcm_text_width(names[i],h,1)/2,y+35.5f-h/2,h,i==9?t->accent:t->text,names[i]);
    }
    if (obs_action(s,ICON_BACKSPACE,"Delete",1050,81,100,71)) key(edit,'D');
    if (obs_action(s,ICON_CLOSE,"Clear",1050,159,100,71)) key(edit,'C');
    if (zip) {
        Site result=place_zip(edit->zip);
        bool missing=strlen(edit->zip)==5 && !result.active;
        text(c,752,409,10,missing?t->highlight:t->muted,missing?"NO MATCH / US ZIP AREA":"US ZIP / AREA POINT");
        char value[16]="-----";
        memcpy(value,edit->zip,strlen(edit->zip));
        text(c,752,431,18,t->accent,value);
        if (obs_action(s,ICON_PREV,"Back",1050,237,100,71)) edit->panel=SITE_BROWSE;
        if (action(s,ICON_PIN,"Show ZIP",result.active)) {
            snprintf(value,sizeof value,"ZIP %s",edit->zip);
            site_fill(edit,result,SITE_CLOSE,value,"APPROXIMATE AREA POINT");
            edit->filter=ALL_PLACES;
        }
        return;
    }
    if (obs_action(s,ICON_NONE,edit->field?"Lat":"Lon",1050,237,100,71)) {
        edit->field^=1;
        edit->replace=true;
    }
    if (obs_action(s,ICON_CHECK,"Done",1050,315,100,71)) edit->panel=SITE_BROWSE;
    text(c,750,416,10,t->muted,"SIGNED DECIMAL DEGREES");
    text(c,750,435,10,t->accent,"NEGATIVE SOUTH / WEST");
}

bool site_editor(FcmStage *s, SiteEditor *edit, Site *site, Site aim, Weather *w, Site *preview)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    if (!edit->center.active) edit->center=aim;
    if (edit->pending && w->place_reply==-edit->ticket) edit->pending=false;
    if (edit->pending && w->place_reply==edit->ticket &&
        fabs(w->place_lat)<=90 && fabs(w->place_lon)<=180) {
        site_fill(edit,(Site){w->place_lat,w->place_lon,true},SITE_CITY,"PREVIEW","ADDRESS / PASTE");
        edit->filter=ALL_PLACES;
    }

    bool cancel=obs_action(s,ICON_CLOSE,"Cancel",1041,14,108,35);
    text(c,60,87,19,t->text,"OBSERVER LOCATION");
    text(c,60,121,10,t->muted,"TAP A COORDINATE TO EDIT");
    static const char *const fields[]={"Latitude","Longitude"};
    for (int i=0; i<2; ++i) {
        if (fcm_region(s,fields[i],58,142+67*i,294,63)&FCM_PRESS) {
            edit->panel=SITE_COORDS;
            edit->field=i;
            edit->replace=true;
            edit->pending=false;
        }
    }
    if (obs_action(s,ICON_FIND,"Address / paste",60,346,290,50)) {
        edit->ticket=edit->ticket%INT32_MAX+1;
        edit->pending=true;
    }
    bool clear=site->active && obs_action(s,ICON_CLOSE,"Clear site",60,405,134,50);
    if (obs_action(s,ICON_TARGET,"Weather aim",site->active?202:60,405,site->active?148:290,50)) {
        site_fill(edit,aim,SITE_WORLD,"WEATHER AIM","TAP OR DRAG TO MOVE");
        edit->filter=ALL_PLACES;
    }
    int panel=edit->panel;
    if (panel==SITE_BROWSE) site_map(s,edit,w,true);
    else keypad(s,edit);
    bool valid[2]={coordinate(edit->number[0],90,&preview->lat),
                   coordinate(edit->number[1],180,&preview->lon)};
    preview->active=valid[0] && valid[1];
    if (panel!=SITE_BROWSE) {
        if (preview->active) edit->center=*preview;
        site_map(s,edit,w,false);
    }
    for (int i=0; i<2; ++i) {
        int y=144+67*i;
        const char *p=edit->number[i];
        bool selected=edit->panel==SITE_COORDS && edit->field==i;
        uint32_t ink=!valid[i] && *p && strcmp(p,"-") ? t->highlight :
                     selected ? t->accent : t->muted;
        fcm_box(c,60,y,290,59,8,t->panel,t->panel,1);
        if (selected) fcm_box(c,60,y+6,4,47,2,ink,ink,1);
        text(c,73,y+24,10,ink,fields[i]);
        const char *value=*p ? p : "--";
        text(c,325-fcm_text_width(value,16,1),y+21,16,t->text,value);
        text(c,333,y+24,10,t->accent,">");
    }
    bool empty=!edit->number[0][0] && !edit->number[1][0] && edit->panel!=SITE_COORDS;
    const char *label=empty?"TAP OR DRAG THE GLOBE":!valid[0]?"LATITUDE   -90 TO +90":
                      !valid[1]?"LONGITUDE  -180 TO +180":*edit->label?edit->label:"COORDINATE PREVIEW";
    text(c,60,287,strlen(label)>26?10:12,preview->active||empty?t->accent:t->highlight,label);
    text(c,60,312,10,t->muted,empty?"OR SELECT A CITY TO ZOOM":
         *edit->detail?edit->detail:"APPLY TO SKY AND WEATHER");
    bool apply=panel!=SITE_ZIP && action(s,ICON_CHECK,"Apply",preview->active && edit->panel!=SITE_ZIP);
    if (apply || clear || cancel) {
        if (apply) *site=*preview;
        if (clear) *site=(Site){0};
        *edit=(SiteEditor){.ticket=edit->ticket};
    }
    w->place_prompt=edit->pending ? edit->ticket : 0;
#ifdef OBSERVATORY_RELEASE
    const char *hint="APPLY SAVES ON THIS DEVICE";
#else
    const char *hint="OFFLINE MAP / SESSION ONLY";
#endif
    if (s->input.studio) hint=edit->pending ? "ADDRESS ENTRY IN STUDIO BROWSER" :
                                      "OFFLINE MAP / RECORDINGS INCLUDE LOCATION";
    text(c,475,500,10,t->muted,hint);
    return apply || clear;
}
