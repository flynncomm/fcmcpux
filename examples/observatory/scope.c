/* UTC time series. Satellite passes are predictions; NOAA channels only
 * contain observations and explicitly labelled derived values. */
#include "scope.h"
#include "controls.h"
#include <stdio.h>
#include <time.h>

enum { X=449, Y=130, W=640, H=260, LEFT=44, CARD=325 };
static const ObsChoice modes[SCOPE_MODES]={
    {"Doppler",ICON_SIGNAL},{"Solar activity",ICON_SUN},{"Space weather",ICON_BOLT}
};
static const char *const windows[]={"1 H","3 H","6 H"};
static const int minutes[]={60,180,360};

typedef struct { double lo, hi; } Axis;
typedef struct {
    double a[HISTORY+1], b[HISTORY+1];
    Axis left, right;
    int count;
    double start, end, time, first, second;
} Plot;

static void label(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *str)
{
    fcm_label(c,x,y,size,fmaxf(1.35f,size*.116f),1,ink,str);
}

static void center(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *str)
{
    label(c,x-fcm_text_width(str,size,1)/2,y,size,ink,str);
}

static void stamp(char buf[32], double utc, bool date, bool seconds)
{
    time_t time=(time_t)round(utc);
    struct tm *tm=gmtime(&time);
    if (!tm) { strcpy(buf,"--:--"); return; }
    strftime(buf,32,date ? (seconds?"%m-%d %H:%M:%S":"%m-%d %H:%M") :
                          (seconds?"%H:%M:%S":"%H:%M"),tm);
}

static void card(FcmCanvas *c, const FcmTheme *t, const char *source, const char *title)
{
    fcm_box(c,LEFT,71,CARD,87,10,t->panel,t->panel,1);
    label(c,62,86,10,t->accent,source);
    int size=22;
    while (size>10 && fcm_text_width(title,size,1)>264) --size;
    label(c,62,112+(22-size)/2,size,t->text,title);
}

static void reading(FcmCanvas *c, const FcmTheme *t, const Plot *p, bool seconds,
                    const char *a, const char *first, const char *b, const char *second)
{
    char utc[32];
    stamp(utc,p->time,true,seconds);
    label(c,56,208,11,t->muted,"CURSOR UTC");
    label(c,195,207,12,t->text,utc);
    label(c,56,240,10,t->muted,a);
    label(c,56,259,22,t->accent,first);
    label(c,56,300,10,t->muted,b);
    label(c,56,319,22,t->highlight,second);
}

static void legend(FcmCanvas *c, const FcmTheme *t, const char *a, const char *b)
{
    fcm_line(c,390,90,411,90,3,t->accent,1);
    label(c,423,85,11,t->accent,a);
    fcm_line(c,637,90,658,90,3,t->highlight,1);
    label(c,670,85,11,t->highlight,b);
}

static void empty(FcmCanvas *c, const FcmTheme *t, const char *title, const char *detail)
{
    center(c,X+W/2,232,16,t->text,title);
    center(c,X+W/2,272,11,t->muted,detail);
}

/* Four divisions. Use the same signed scale either side of zero for
 * Doppler and Bz. Retain enough resolution to see small GEO excursions. */
static Axis scale(const double *values, int n, double minimum, bool signed_axis)
{
    double lo=HUGE_VAL, hi=-HUGE_VAL;
    for (int i=0; i<n; ++i) {
        lo=fmin(lo,values[i]);
        hi=fmax(hi,values[i]);
    }
    if (!isfinite(lo)) return (Axis){0};
    double span=signed_axis ? 2*fmax(fabs(lo),fabs(hi)) : hi-lo;
    double step=fmax(minimum,span*1.05)/4;
    double unit=pow(10,floor(log10(step)));
    step=ceil(step/unit)*unit;
    if (signed_axis) return (Axis){-2*step,2*step};
    /* Round the base without letting either extreme fall off the chart. */
    double start=fmax(0,floor(fmin(lo,(lo+hi)/2-2*step)/unit)*unit);
    if (start+4*step<hi) step+=unit;
    return (Axis){start,start+4*step};
}

static float height(Axis axis, double value)
{
    return (float)(2*(value-axis.lo)/(axis.hi-axis.lo)-1);
}

static void tick(char buf[32], Axis axis, int i, bool solar, bool right)
{
    double value=axis.hi-i*(axis.hi-axis.lo)/4;
    if (solar) {
        double flux=pow(10,value);
        if (right) {
            char band;
            unsigned unit=xray_unit((unsigned)round(flux),&band);
            snprintf(buf,32,"%c%.1f",band,flux/unit);
        } else snprintf(buf,32,"%.1E",flux*1e-9);
    } else if (axis.hi==axis.lo) strcpy(buf,"--");
    else {
        int places=axis.hi-axis.lo<4 ? 2 : axis.hi-axis.lo<40 ? 1 : 0;
        if (right && i==2) strcpy(buf,"0");
        else snprintf(buf,32,right?"%+.*f":"%.*f",places,value);
    }
}

static void trace(FcmCanvas *c, const double *values, Axis axis, int n, uint32_t ink)
{
    if (axis.hi==axis.lo) return;
    float samples[HISTORY+1];
    for (int i=0; i<n; ++i) {
        samples[i]=height(axis,values[i]);
        if (isfinite(values[i]) && (!i || !isfinite(values[i-1])) &&
            (i==n-1 || !isfinite(values[i+1])))
            fcm_circle(c,X+W*(float)i/(n-1),Y+H*.5f*(1-samples[i]),2,4,ink,1);
    }
    fcm_scope(c,X,Y,W+1,H+1,samples,(size_t)n,ink,1);
}

static void marker(FcmCanvas *c, const FcmTheme *t, float x, double value, Axis axis, uint32_t ink)
{
    if (!isfinite(value) || axis.hi<=axis.lo) return;
    float y=Y+H*.5f*(1-height(axis,value));
    fcm_circle(c,x,y,6,12,t->background,1);
    fcm_circle(c,x,y,5,2,ink,1);
    fcm_circle(c,x,y,1.6f,3.2f,ink,1);
}

static float plot_x(const Plot *p, double utc)
{
    return X+(float)(W*(utc-p->start)/(p->end-p->start));
}

static void chart(FcmStage *s, const FcmTheme *t, const Plot *p, int mode, const Weather *w)
{
    FcmCanvas *c=&s->canvas;
    bool kp=mode==SCOPE_MODES;
    fcm_profile(s,"Scope traces");
    char buf[32];
    fcm_box(c,X,Y,W+1,H+1,0,t->panel,t->panel,.28f);
    for (int i=0; i<=20; ++i) {
        float x=X+i*W/20.f, y=Y+i*H/20.f;
        fcm_line(c,x,Y,x,Y+H,1,t->muted,i%5?.14f:.38f);
        fcm_line(c,X,y,X+W,y,1,t->muted,i%5?.14f:i==10 && mode!=SOLAR?.7f:.38f);
        if (i%5) continue;
        if (kp) snprintf(buf,sizeof buf,"%.2f",9-i*9/20.);
        else tick(buf,p->left,i/5,mode==SOLAR,false);
        label(c,X-10-fcm_text_width(buf,10,1),y-5,10,t->accent,buf);
        if (!kp) {
            tick(buf,p->right,i/5,mode==SOLAR,true);
            label(c,X+W+10,y-5,10,mode==SOLAR?t->muted:t->highlight,buf);
        }
        stamp(buf,p->start+(p->end-p->start)*i/20,false,mode==DOPPLER);
        center(c,x,Y+H+16,10,t->muted,buf);
    }
    if (kp) {
        float y=Y+H*4.f/9;
        for (int x=X; x<X+W; x+=12) fcm_line(c,x,y,x+7,y,1.5f,t->highlight,.8f);
        label(c,X+W+10,y-5,10,t->highlight,"KP 5");
    }
    trace(c,p->a,p->left,p->count,t->accent);
    trace(c,p->b,p->right,p->count,t->highlight);
    if (mode==SOLAR && weather_available(w,FLARES)) {
        for (int i=0; i<w->flare_count; ++i) {
            double at=w->flares[i].minute*60.0;
            if (at<p->start || at>p->end) continue;
            float x=plot_x(p,at);
            fcm_line(c,x-4,Y-9,x,Y-3,2,t->text,1);
            fcm_line(c,x+4,Y-9,x,Y-3,2,t->text,1);
        }
    }
    float x=plot_x(p,p->time);
    fcm_line(c,x,Y,x,Y+H,1.25f,t->text,.8f);
    marker(c,t,x,p->first,p->left,t->accent);
    marker(c,t,x,p->second,p->right,t->highlight);
}

static double scrub(FcmStage *s, const Plot *p)
{
    int ev=fcm_region(s,SCOPE_TRACE,X-20,Y-16,W+40,H+48);
    if (!(ev&(FCM_HIT|FCM_RELEASE))) return 0;
    double fraction=fmin(1,fmax(0,(s->input.touch.x-X)/(double)W));
    return p->start+(p->end-p->start)*fraction;
}

static bool forecast(Scope *v, const Tracking *o, Site site)
{
    bool same=v->searched>0 && !memcmp(&o->model.elements,&v->elements,sizeof v->elements) &&
              v->site.lat==site.lat && v->site.lon==site.lon && v->mask==o->mask &&
              o->at>=v->searched;
    if (same && (!v->schedule.count || o->at<=v->schedule.passes[0].set) &&
        (v->schedule.count==PASS_COUNT || o->at<v->searched+60)) return true;
    /* A later pass may still be selected when an earlier one sets. Keep
     * the same pass and cursor as it moves up the list. */
    double peak=same && v->schedule.count ? v->schedule.passes[v->pass].peak : 0;
    bool continuous=same && v->schedule.continuous;
    v->searched=v->begin=0;
    v->pass=0;
    v->site=site;
    v->mask=o->mask;
    v->elements=o->model.elements;
    if (!orbit_predict(&o->model,o->at,site,v->mask,&v->schedule)) return false;
    v->searched=o->at;
    for (int i=0; i<v->schedule.count; ++i) {
        const Pass *p=&v->schedule.passes[i];
        if (peak>=p->rise && peak<=p->set) {
            v->pass=i;
            if (v->cursor<p->rise || v->cursor>p->set) v->cursor=0;
            return true;
        }
    }
    if (!continuous || !v->schedule.continuous || v->cursor<o->at) v->cursor=0;
    return true;
}

static bool sample_pass(Scope *v, const Orbit *model)
{
    const Pass *pass=&v->schedule.passes[v->pass];
    double begin=v->schedule.continuous ? v->searched : pass->rise;
    double end=v->schedule.continuous ? begin+86400 : pass->set;
    if (v->begin==begin && v->end==end) return true;
    if (!(end>begin)) return false;
    v->begin=0;
    for (int i=0; i<=HISTORY; ++i) {
        Position q;
        if (!orbit_position(model,begin+(end-begin)*i/HISTORY,v->site,&q)) return false;
        /* Threshold refinement can land just below the geometric horizon. */
        v->elevation[i]=fmax(0,q.el);
        v->rate[i]=q.rate;
    }
    /* Closest approach is a zero in range rate, not necessarily the
     * maximum elevation. Don't invent one for continuous coverage. */
    v->closest=0;
    if (!v->schedule.continuous && v->rate[0]<0 && v->rate[HISTORY]>0) {
        double a=begin, b=end;
        while (b-a>.0001) {
            Position q;
            double mid=(a+b)/2;
            if (!orbit_position(model,mid,v->site,&q)) return false;
            if (q.rate<0) a=mid; else b=mid;
        }
        v->closest=(a+b)/2;
    }
    v->begin=begin;
    v->end=end;
    return true;
}

static void doppler(FcmStage *s, Scope *v, Tracking *o, Weather *w, Site site, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    tracking_picker(s,o);
    card(c,t,"SGP4 / PREDICTED PASS",tracking_name(o));
    label(c,336,114,16,t->accent,o->chooser?"<":">");
    if (o->chooser) { tracking_choices(c,o,t); return; }
    if (fcm_region(s,"Elevation mask",44,405,153,58)&FCM_PRESS) tracking_cycle_mask(o);
    if (fcm_region(s,"Reference MHz",202,405,167,58)&FCM_PRESS) tracking_cycle_frequency(o);
    char buf[64], other[48];
    snprintf(buf,sizeof buf,"MASK %d DEG",o->mask);
    obs_button(c,t,44,411,153,44,ICON_NEXT,buf,false);
    snprintf(buf,sizeof buf,"%.3f MHZ",tracking_mhz(o));
    fcm_box(c,202,411,167,44,7,t->panel,t->panel,1);
    obs_caption(c,285,421.5f,167,9,t->accent,ICON_NONE,tracking_reference(o));
    obs_caption(c,285,440,167,11,t->text,ICON_NEXT,buf);
    tracking_prepare(o,w,site,s->paused);
    double age=(o->now-o->model.elements.epoch)/3600;
    const char *source=tracking_source(o,w);
    if (o->archive) snprintf(buf,sizeof buf,"ARCHIVE UTC / %s",source);
    else snprintf(buf,sizeof buf,"%s%s / %.1f H %s",fabs(age)>72?"STALE / ":"",source,
                  fabs(age),age<0?"AHEAD":"OLD");
    label(c,56,173,10,o->archive || fabs(age)>72 ? t->highlight : t->muted,buf);
    /* Without a site show a labelled public example. Never set Orbit's
     * observer or implicitly grant a location to the other tabs. */
    Site from=site.active ? site : (Site){34.1182,-118.3003,true};
    label(c,390,445,10,site.active?t->muted:t->highlight,
          site.active?"OBSERVER SITE":"EXAMPLE SITE / GRIFFITH OBSERVATORY");
    label(c,799,445,10,t->muted,o->paused?"ORBIT HELD / DRAG TO INSPECT":"DRAG TO INSPECT / PREDICTED UTC");
    legend(c,t,"ELEVATION / DEG","DOPPLER / HZ");
    if (!o->valid || !forecast(v,o,from)) {
        empty(c,t,"PREDICTION UNAVAILABLE","CHECK ORBITAL ELEMENTS IN ORBIT");
        return;
    }
    if (v->schedule.continuous) label(c,906,85,11,t->text,"CONTINUOUS / 24 H");
    else if (!v->schedule.count) {
        empty(c,t,"NO PASS ABOVE MASK IN 24 H","CHANGE THE MASK OR CHOOSE ANOTHER SATELLITE");
        return;
    } else {
        if (fcm_region(s,"Next pass",864,66,152,46)&FCM_PRESS) {
            v->pass=(v->pass+1)%v->schedule.count;
            v->cursor=0;
        }
        snprintf(buf,sizeof buf,"PASS %d/%d",v->pass+1,v->schedule.count);
        obs_button(c,t,864,70,152,39,ICON_NEXT,buf,false);
    }
    if (!sample_pass(v,&o->model)) {
        empty(c,t,"PASS UNAVAILABLE","CHOOSE ANOTHER SATELLITE");
        return;
    }
    double focus=v->closest>0 ? v->closest : v->schedule.passes[v->pass].peak;
    if (!v->schedule.continuous) {
        const char *name=v->closest>0?"Closest":"Peak";
        if (fcm_region(s,name,1024,66,130,46)&FCM_PRESS) v->cursor=focus;
        obs_button(c,t,1024,70,130,39,v->closest>0?ICON_TARGET:ICON_PEAK,name,v->cursor==focus);
    }
    Plot p={.start=v->begin,.end=v->end,.count=HISTORY+1};
    double selected=scrub(s,&p);
    if (selected>0) v->cursor=selected;
    bool underway=o->at>=v->begin && o->at<=v->end;
    p.time=v->cursor>0 ? v->cursor : underway ? o->at : focus;
    v->ticking=!o->paused && !o->archive && v->cursor==0 && o->at>=v->begin-60;
    Position q;
    if (!orbit_position(&o->model,p.time,from,&q)) {
        empty(c,t,"POSITION UNAVAILABLE","CHOOSE ANOTHER SATELLITE");
        return;
    }
    p.first=fmax(0,q.el);
    p.second=tracking_doppler(o,q.rate);
    snprintf(buf,sizeof buf,"%.2f DEG",p.first);
    if (fabs(p.second)<.005) strcpy(other,"0 HZ");
    else snprintf(other,sizeof other,fabs(p.second)<10?"%+.2f HZ":"%+.0f HZ",p.second);
    const char *motion=p.time==v->closest ? "DOPPLER / CLOSEST APPROACH" :
                       q.rate<0 ? "DOPPLER / APPROACHING" : "DOPPLER / RECEDING";
    reading(c,t,&p,true,"ELEVATION",buf,motion,other);
    snprintf(buf,sizeof buf,"RANGE %.0f KM",q.range);
    label(c,56,360,12,t->text,buf);
    snprintf(buf,sizeof buf,"RANGE RATE %+.4f KM/S",fabs(q.rate)<.00005?0:q.rate);
    label(c,56,384,11,t->muted,buf);
    for (int i=0; i<p.count; ++i) {
        p.a[i]=v->elevation[i];
        p.b[i]=tracking_doppler(o,v->rate[i]);
    }
    p.left=scale(p.a,p.count,.04,false);
    p.right=scale(p.b,p.count,.04,true);
    chart(s,t,&p,DOPPLER,w);
}

/* Minute bins are aligned by UTC, never by array index. The two primary
 * L1 instruments can lag by different amounts or go offline independently. */
static int index_at(const Weather *w, int kind, unsigned at)
{
    if (!weather_available(w,kind) || at>w->at[kind] || w->at[kind]-at>=HISTORY) return -1;
    return HISTORY-1-(int)(w->at[kind]-at);
}

void scope_reading(const Weather *w, int mode, unsigned minute, double *a, double *b)
{
    *a=*b=nan("");
    if (mode==SOLAR) {
        int j=index_at(w,XRAY,minute);
        if (j<0 || !w->flux[j]) return;
        *a=w->flux[j];
        if (j<14) return;
        double sum=0;
        for (int i=j-14; i<=j; ++i) {
            if (!w->flux[i]) return;
            sum+=w->flux[i];
        }
        *b=sum/15;
    } else {
        int i=index_at(w,WIND,minute), j=index_at(w,IMF,minute);
        if (i>=0 && w->wind[i]!=GAP) *a=w->wind[i]/10.0;
        if (j>=0 && w->bz[j]!=GAP) *b=(w->bz[j]-BZ_ZERO)/100.0;
    }
}

static void freshness(FcmCanvas *c, const FcmTheme *t, const Weather *w, int kind, int x, const char *name)
{
    const char *state=weather_status(w,kind);
    char buf[56];
    if (!w->now) snprintf(buf,sizeof buf,"%s / NO CLOCK",name);
    else if (!weather_available(w,kind)) snprintf(buf,sizeof buf,"%s / %s",name,state);
    else snprintf(buf,sizeof buf,"%s / %s%u MIN AGO",name,state?"CACHED / ":"",weather_age(w,kind));
    label(c,x,445,10,state?t->highlight:t->muted,buf);
}

static void select_window(FcmStage *s, const FcmTheme *t, Scope *v)
{
    for (int i=0; i<3; ++i)
        if (fcm_region(s,windows[i],951+i*69,66,65,46)&FCM_PRESS) v->window=i;
    for (int i=0; i<3; ++i)
        obs_button(&s->canvas,t,951+i*69,70,65,39,ICON_NONE,windows[i],i==v->window);
}

static void solar_values(FcmCanvas *c, const FcmTheme *t, const Weather *w, Plot *p, int first, int limit)
{
    char a[48]="--", b[32]="--", buf[64], utc[32];
    if (isfinite(p->first)) {
        char band;
        unsigned flux=(unsigned)p->first, unit=xray_unit(flux,&band);
        snprintf(a,sizeof a,"%c%u.%u  %.2E",band,flux/unit,(flux/(unit/10))%10,p->first*1e-9);
    }
    if (isfinite(p->second)) snprintf(b,sizeof b,"%.2E",p->second*1e-9);
    reading(c,t,p,false,"X-RAY LEVEL / W/M2",a,"15 MIN MEAN / W/M2",b);
    label(c,56,360,10,t->muted,"REPORTED FLARE PEAK / UTC");
    if (!weather_available(w,FLARES)) strcpy(buf,weather_status(w,FLARES));
    else if (first==limit) strcpy(buf,"NONE IN VIEW");
    else {
        int pick=limit-1;
        while (pick>first && w->flares[pick].minute*60.0>p->time) --pick;
        const Flare *event=&w->flares[pick];
        stamp(utc,event->minute*60.0,true,false);
        snprintf(buf,sizeof buf,"%c%u.%u   %s",event->band,event->tenths/10,event->tenths%10,utc);
    }
    label(c,56,381,12,t->text,buf);
    /* Scale the log axis to the observed decades. Both curves use W/m².
     * The right labels express the same levels in the GOES class system. */
    double lo=9,hi=0;
    for (int i=0; i<p->count; ++i) {
        p->a[i]=log10(p->a[i]);
        p->b[i]=log10(p->b[i]);
        lo=fmin(lo,fmin(p->a[i],p->b[i]));
        hi=fmax(hi,fmax(p->a[i],p->b[i]));
    }
    double span=fmin(9,fmax(1,ceil((hi-lo)*1.1)));
    double bottom=fmax(0,floor(((lo+hi-span)*.5)*4)/4);
    if (bottom+span<hi) bottom=hi-span;
    bottom=fmin(bottom,9-span);
    p->left=p->right=(Axis){bottom,bottom+span};
    p->first=log10(p->first);
    p->second=log10(p->second);
}

static void space_values(FcmCanvas *c, const FcmTheme *t, Plot *p)
{
    char a[32]="--",b[32]="--";
    if (isfinite(p->first)) snprintf(a,sizeof a,"%.1f KM/S",p->first);
    if (isfinite(p->second)) snprintf(b,sizeof b,"%+.2f NT",p->second);
    reading(c,t,p,false,"SOLAR WIND SPEED",a,"MAGNETIC FIELD / BZ GSM",b);
    label(c,56,360,12,t->text,!isfinite(p->second)?"NO BZ SAMPLE":
          p->second<0?"SOUTHWARD FIELD":p->second>0?"NORTHWARD FIELD":"BZ AT ZERO");
    label(c,56,384,10,t->muted,"SOUTHWARD BZ CAN FAVOR AURORA");
    p->left=scale(p->a,p->count,4,false);
    p->right=scale(p->b,p->count,.4,true);
}

static void observations(FcmStage *s, Scope *v, Weather *w, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    bool solar=v->mode==SOLAR;
    int left=solar?XRAY:WIND, right=solar?FLARES:IMF;
    w->request=(1u<<left)|(1u<<right);
    card(c,t,solar?"NOAA / GOES X-RAY":"NOAA / L1 PRIMARY",solar?"SOLAR ACTIVITY":"SOLAR WIND");
    label(c,56,173,10,t->muted,solar?"0.1-0.8 NM / LOG SCALE":"UPSTREAM OBSERVATIONS");
    legend(c,t,solar?"FLUX / W/M2":"SPEED / KM/S",solar?"15 MIN MEAN":"BZ GSM / NT");
    select_window(s,t,v);
    freshness(c,t,w,left,390,solar?"GOES X-RAY":"PLASMA");
    freshness(c,t,w,right,770,solar?"FLARE LIST":"MAGNETOMETER");
    unsigned end=weather_available(w,left) ? w->at[left] : 0;
    if (!solar && weather_available(w,right) && w->at[right]>end) end=w->at[right];
    if (end<HISTORY) {
        bool loading=!(w->failed&(1u<<left)) && !w->at[left];
        empty(c,t,!w->now?"UTC CLOCK UNAVAILABLE":loading?"LOADING NOAA DATA":"NO RECENT OBSERVATIONS",
              "CHECK SOURCE STATUS BELOW THE CHART");
        return;
    }
    Plot p={.count=minutes[v->window],.end=end*60.0};
    p.start=p.end-(p.count-1)*60;
    int high=-1,low=-1,latest=-1;
    for (int i=0; i<p.count; ++i) {
        scope_reading(w,v->mode,(unsigned)(p.start/60+i),&p.a[i],&p.b[i]);
        if (isfinite(p.a[i]) && (high<0 || p.a[i]>=p.a[high])) high=i;
        if (isfinite(p.b[i]) && (low<0 || p.b[i]<=p.b[low])) low=i;
        if (isfinite(p.a[i]) && (solar || isfinite(p.b[i]))) latest=i;
    }
    double selected=scrub(s,&p);
    if (selected>0) v->cursor=round(selected/60)*60;
    if (v->cursor<p.start || v->cursor>p.end) v->cursor=0;
    if (high>=0) {
        const char *name=solar?"Peak flux":"Max speed";
        double at=p.start+high*60;
        if (fcm_region(s,name,44,405,153,58)&FCM_PRESS) v->cursor=at;
        obs_button(c,t,44,411,153,44,ICON_PEAK,name,v->cursor==at);
    }
    int first=0,limit=0;
    if (solar && weather_available(w,FLARES)) {
        while (limit<w->flare_count && w->flares[limit].minute*60.0<=p.end) ++limit;
        while (first<limit && w->flares[first].minute*60.0<p.start) ++first;
        if (first<limit) {
            if (fcm_region(s,"Reported flare",202,405,167,58)&FCM_PRESS) {
                int pick=limit-1;
                while (pick>=first && v->cursor>0 && w->flares[pick].minute*60.0>=v->cursor) --pick;
                if (pick<first) pick=limit-1;
                v->cursor=w->flares[pick].minute*60.0;
            }
            char buf[32];
            snprintf(buf,sizeof buf,"FLARES %d",limit-first);
            obs_button(c,t,202,411,167,44,ICON_NEXT,buf,false);
        }
    } else if (!solar && low>=0) {
        double at=p.start+low*60;
        if (fcm_region(s,"Min Bz",202,405,167,58)&FCM_PRESS) v->cursor=at;
        obs_button(c,t,202,411,167,44,ICON_DOWN,"Min Bz",v->cursor==at);
    }
    /* Prefer the latest common observation when both instruments are
     * reporting. Never drag one channel forward to fill another's gap. */
    int i=v->cursor>0 ? (int)round((v->cursor-p.start)/60) :
          latest>=p.count-6 ? latest : p.count-1;
    p.time=p.start+i*60;
    p.first=p.a[i];
    p.second=p.b[i];
    if (solar) solar_values(c,t,w,&p,first,limit);
    else space_values(c,t,&p);
    chart(s,t,&p,v->mode,w);
}

void scope_view(FcmStage *s, Scope *v, Tracking *orbit, Weather *w, Site site, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    for (int i=0; i<SCOPE_MODES; ++i) {
        if (fcm_region(s,modes[i].name,475+i*159,479,153,52)&FCM_PRESS) {
            orbit->chooser=false;
            v->mode=i;
            v->cursor=v->searched=0;
        }
    }
    bool held=v->mode==DOPPLER && s->paused;
    const char *name=v->mode!=DOPPLER ? "Latest" : held ? "Now" : "Auto";
    if (fcm_region(s,name,1034,5,120,53)&FCM_PRESS) {
        v->cursor=0;
        if (held) {
            s->paused=held=false;
            name="Auto";
        }
    }
    v->ticking=false;
    if (v->mode==DOPPLER) doppler(s,v,orbit,w,site,t);
    else observations(s,v,w,t);
    char buf[32];
    snprintf(buf,sizeof buf,"%02u:%02u UTC",w->now/60%24,w->now%60);
    label(c,929,26,10,t->muted,w->now?buf:"--:-- UTC");
    obs_button(c,t,1040,13,109,37,ICON_CLOCK,name,!held && v->cursor==0);
}

void scope_footer(FcmCanvas *c, const Scope *v, const FcmTheme *t)
{
    for (int i=0; i<SCOPE_MODES; ++i)
        obs_button(c,t,475+i*159,485,153,40,modes[i].icon,modes[i].name,v->mode==i);
}

static void kp_history(FcmStage *s, Scope *v, Weather *w, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    w->request=1u<<KP;
    card(c,t,"NOAA / ESTIMATED INDEX","PLANETARY KP");
    label(c,56,173,10,t->muted,"GLOBAL / ONE MINUTE SAMPLES");
    legend(c,t,"KP / 0 TO 9","G1 THRESHOLD");
    select_window(s,t,v);
    freshness(c,t,w,KP,390,"PLANETARY KP");
    if (!weather_available(w,KP) || w->at[KP]<HISTORY) {
        empty(c,t,"NO CURRENT KP HISTORY","CHECK SOURCE STATUS BELOW THE CHART");
        return;
    }
    Plot p={.count=minutes[v->window],.end=w->at[KP]*60.,.left={0,9},.second=nan("")};
    p.start=p.end-(p.count-1)*60;
    int high=-1, valid=0;
    for (int i=0; i<p.count; ++i) {
        unsigned k=w->kp[HISTORY-p.count+i];
        p.a[i]=k==255 ? nan("") : k/3.;
        if (k==255) continue;
        ++valid;
        if (high<0 || p.a[i]>=p.a[high]) high=i;
    }
    double selected=scrub(s,&p);
    if (selected>0) v->cursor=round(selected/60)*60;
    if (v->cursor<p.start || v->cursor>p.end) v->cursor=0;
    if (high<0) return;
    double peak=p.start+high*60;
    if (fcm_region(s,"Peak Kp",44,405,153,58)&FCM_PRESS) v->cursor=peak;
    obs_button(c,t,44,411,153,44,ICON_PEAK,"Peak Kp",v->cursor==peak);
    p.time=v->cursor>0 ? v->cursor : p.end;
    p.first=p.a[(int)round((p.time-p.start)/60)];
    char value[24]="GAP", maximum[32], clock[32];
    if (isfinite(p.first)) snprintf(value,sizeof value,"%.2f",p.first);
    stamp(clock,peak,false,false);
    snprintf(maximum,sizeof maximum,"%.2f / %.5s",p.a[high],clock);
    reading(c,t,&p,false,"SELECTED KP",value,"WINDOW PEAK / UTC",maximum);
    snprintf(value,sizeof value,"%d / %d READINGS",valid,p.count);
    label(c,56,365,11,t->muted,value);
    label(c,760,445,10,t->muted,"DRAG TO INSPECT / GAPS ARE MISSING DATA");
    chart(s,t,&p,SCOPE_MODES,w);
}

static void scale_guide(FcmStage *s, WeatherDetail *v, Weather *w, const FcmTheme *t)
{
    static const char *const names[]={"Geomagnetic","Solar radiation","Radio blackout"};
    static const char *const source[]={"PLANETARY KP","PROTON FLUX / >=10 MEV / PFU","GOES X-RAY CLASS"};
    static const char *const threshold[][5]={
        {"5","6","7","8 / 9-","9"},{"10","100","1000","10000","100000"},{"M1","M5","X1","X10","X20"}
    };
    static const char *const effects[]={
        "Grid voltage changes / satellite drag / aurora at lower latitudes",
        "Polar radio disruption / spacecraft electronics and radiation exposure",
        "HF radio loss and navigation interference on the sunlit side of Earth"
    };
    static const char *const severity[]={"None","Minor","Moderate","Strong","Severe","Extreme"};
    FcmCanvas *c=&s->canvas;
    w->request=1u<<SCALES;
    bool available=weather_available(w,SCALES);
    card(c,t,"NOAA / CURRENT REPORT","STORM SCALES");
    char buf[64];
    for (int i=0; i<3; ++i) {
        int y=178+i*80;
        if (fcm_region(s,names[i],44,y,325,68)&FCM_PRESS) v->category=i;
    }
    int k=v->category;
    for (int i=0; i<3; ++i) {
        if (available) snprintf(buf,sizeof buf,"%c%d   %s","GSR"[i],w->scales[i],names[i]);
        else snprintf(buf,sizeof buf,"%c-   %s","GSR"[i],names[i]);
        obs_button(c,t,44,178+i*80,325,68,ICON_NONE,buf,i==k);
    }
    freshness(c,t,w,SCALES,56,"NOAA");
    int level=available ? w->scales[k] : -1;
    snprintf(buf,sizeof buf,"%s / %s",names[k],available?severity[level]:weather_status(w,SCALES));
    label(c,407,86,18,t->text,buf);
    label(c,407,129,10,t->muted,"LEVEL");
    label(c,538,129,10,t->muted,"SEVERITY");
    label(c,771,129,10,t->muted,source[k]);
    for (int i=1; i<=5; ++i) {
        int y=152+(i-1)*47;
        uint32_t ink=i==level?t->highlight:t->text;
        fcm_box(c,398,y,755,42,6,t->panel,t->panel,i==level?1:.55f);
        snprintf(buf,sizeof buf,"%c%d","GSR"[k],i);
        label(c,411,y+15,11,ink,buf);
        label(c,538,y+15,11,ink,severity[i]);
        label(c,771,y+15,11,ink,threshold[k][i-1]);
        if (i==level) label(c,1042,y+15,11,ink,"CURRENT");
    }
    label(c,407,403,10,t->accent,"POSSIBLE EFFECTS AT ELEVATED LEVELS");
    label(c,407,431,11,t->text,effects[k]);
}

void weather_detail(FcmStage *s, WeatherDetail *v, Weather *w, const FcmTheme *t)
{
    if (v->view==SCALE_GUIDE) {
        scale_guide(s,v,w,t);
        return;
    }
    /* Independent cursors: inspecting a Weather series leaves Scope's
     * selected pass, flare and time window untouched. */
    Scope plot={.window=v->window,.cursor=v->cursor,.mode=SOLAR};
    if (v->view==KP_HISTORY) kp_history(s,&plot,w,t);
    else observations(s,&plot,w,t);
    v->window=plot.window;
    v->cursor=plot.cursor;
}

void weather_tabs(FcmStage *s, WeatherDetail *v, const FcmTheme *t, bool draw)
{
    static const ObsChoice tabs[]={
        {"Map",ICON_GLOBE},{"Kp",ICON_TRACE},{"X-rays",ICON_SUN},{"Scales",ICON_LIST}
    };
    for (int i=0; i<4; ++i) {
        int x=475+117*i;
        if (draw) obs_button(&s->canvas,t,x,485,111,40,tabs[i].icon,tabs[i].name,v->view==i);
        else if (fcm_region(s,tabs[i].name,x,479,111,52)&FCM_PRESS) {
            v->view=i;
            v->cursor=0;
        }
    }
}
