/* Launch schedules and DSN antenna reports use wall UTC. The historical
 * booster has a private playhead. Neither follows the held Orbit clock. */
#include "missions.h"
#include "controls.h"
#include <stdio.h>
#include <time.h>

#define RAD .017453292519943295
enum { CX=601, CY=253, R=143, LIST=816, ROW=60, ROWS=5 };
static const ObsChoice modes[]={
    {"Pads",ICON_ROCKET},{"Plan",ICON_LIST},{"Objects",ICON_SATELLITE},{"F9 replay",ICON_RESET}
};
static const char *const stations[]={"Goldstone","Madrid","Canberra"};
static const Site complexes[]={{35.426,-116.89,true},{40.428,-4.25,true},{-35.402,148.982,true}};
static const char *const states[]={"","GO","TBD","SUCCESS","FAILED","ON HOLD","IN FLIGHT",
                                  "PARTIAL FAILURE","TBC","DEPLOYED"};

static void label(FcmCanvas *c, float x, float y, int h, uint32_t ink, const char *s)
{
    fcm_label(c,x,y,h,fmaxf(1.3f,.115f*h),1,ink,s);
}

static void center(FcmCanvas *c, float x, float y, int h, uint32_t ink, const char *s)
{
    label(c,x-fcm_text_width(s,h,1)/2,y,h,ink,s);
}

static void right(FcmCanvas *c, float x, float y, int h, uint32_t ink, const char *s)
{
    label(c,x-fcm_text_width(s,h,1),y,h,ink,s);
}

static void fit(FcmCanvas *c, int x, int y, int width, int h, uint32_t ink, const char *s)
{
    while (h>10 && fcm_text_width(s,h,1)>width) --h;
    char text[128];
    if (fcm_text_width(s,h,1)>width) {
        snprintf(text,sizeof text,"%.*s...",width/9-3,s);
        s=text;
    }
    label(c,x,y,h,ink,s);
}

static void wrap(FcmCanvas *c, int x, int y, int h, int cols, int rows, uint32_t ink, const char *s)
{
    for (int i=0; i<rows && *s; ++i) {
        char text[64];
        int n=(int)strlen(s);
        if (n<=cols) { label(c,x,y,h,ink,s); return; }
        if (i+1==rows) {
            snprintf(text,sizeof text,"%.*s...",cols-3,s);
            label(c,x,y,h,ink,text);
            return;
        }
        n=cols;
        while (n>cols/2 && s[n]!=' ') --n;
        if (s[n]!=' ') n=cols;
        snprintf(text,sizeof text,"%.*s",n,s);
        label(c,x,y,h,ink,text);
        y+=h+7;
        s+=n;
        if (*s==' ') ++s;
    }
}

static bool press(FcmStage *s, const char *id, int x, int y, int w)
{
    return (fcm_region(s,id,x,y-4,w,48)&FCM_PRESS)!=0;
}

static void glow(FcmCanvas *c, float x, float y, float r, uint32_t color)
{
    for (int i=5; i>1; --i) fcm_circle(c,x,y,i*r,2*i*r,color,.5f/i);
    fcm_circle(c,x,y,r,2*r,color,1);
    fcm_circle(c,x,y,r*.5f,r,0xffffff,1);
}

static void line(FcmCanvas *c, SkyPoint a, SkyPoint b, float width, uint32_t ink, float alpha)
{
    fcm_line(c,a.x,a.y,b.x,b.y,width,ink,alpha);
}

static void beam(FcmCanvas *c, SkyPoint a, SkyPoint b, uint32_t ink, float phase)
{
    line(c,a,b,10,ink,.07f);
    line(c,a,b,5,ink,.18f);
    line(c,a,b,1.6f,ink,.93f);
    for (int i=0; i<3; ++i) {
        float f=(i+phase)/3;
        glow(c,a.x+(b.x-a.x)*f,a.y+(b.y-a.y)*f,2.1f,ink);
    }
}

static void clock_text(char out[32], unsigned seconds, int precision)
{
    time_t stamp=(time_t)seconds;
    struct tm *tm=gmtime(&stamp);
    if (!seconds || !tm) { strcpy(out,"--"); return; }
    int year=tm->tm_year+1900;
    if (precision>=8 && precision<=11) { snprintf(out,32,"%04d Q%d",year,precision-7); return; }
    if (precision==12 || precision==13) { snprintf(out,32,"%04d H%d",year,precision-11); return; }
    if (precision==15) { snprintf(out,32,"FY %04d",year); return; }
    if (precision==16) { snprintf(out,32,"%d0S",year/10); return; }
    if (precision>16) { strcpy(out,"TBD"); return; }
    const char *format=precision==0?"%m-%d %H:%M:%S":precision==1?"%m-%d %H:%M":
                       precision==2?"%m-%d %H H":precision<=5?"%Y-%m-%d":
                       precision==6?"%G W%V":precision==7?"%Y-%m":"%Y";
    strftime(out,32,format,tm);
}

static void duration_text(char out[32], int64_t delta, bool exact)
{
    int64_t s=delta<0?-delta:delta;
    char sign=delta<0?'-':'+';
    if (!exact && delta<0) s+=59;
    if (s>=86400) snprintf(out,32,"T%c%uD %02u:%02u",sign,(unsigned)(s/86400),
                           (unsigned)(s/3600%24),(unsigned)(s/60%60));
    else if (exact) snprintf(out,32,"T%c%02u:%02u:%02u",sign,(unsigned)(s/3600),
                             (unsigned)(s/60%60),(unsigned)(s%60));
    else snprintf(out,32,"T%c%02u:%02u",sign,(unsigned)(s/3600),(unsigned)(s/60%60));
}

/* A report may predate the current launch window by several years. */
static void report_time(char out[32], unsigned seconds)
{
    time_t at=(time_t)seconds;
    struct tm *tm=gmtime(&at);
    if (tm) strftime(out,32,"%Y-%m-%d %H:%M:%S",tm);
    else strcpy(out,"--");
}

static unsigned utc(const Weather *w) { return w->now*60+w->second; }

static void retry_time(char out[32], int seconds)
{
    if (seconds>=3600) snprintf(out,32,"%d:%02d:%02d",seconds/3600,seconds/60%60,seconds%60);
    else snprintf(out,32,"%02d:%02d",seconds/60,seconds%60);
}

static void feed_clock(FcmCanvas *c, const FcmTheme *t, const Weather *w, int kind)
{
    char text[64], clock[32];
    const char *state=weather_status(w,kind);
    clock_text(clock,utc(w),0);
    /* Share the date's space with the error when the card is showing a
     * saved schedule. An empty schedule has room for the retry in its body. */
    bool retry=kind==LAUNCHES && w->launch_retry>0 && weather_available(w,kind);
    const char *sep=retry ? strchr(clock,' ') : NULL;
    snprintf(text,sizeof text,"%s UTC",sep?sep+1:clock);
    right(c,1148,13,11,t->text,text);
    if (retry) {
        label(c,925,13,10,t->highlight,w->launch_limited?"RATE LIMIT":"NO UPDATE");
        retry_time(clock,w->launch_retry);
        snprintf(text,sizeof text,"%uM OLD / RETRY %s",weather_age(w,kind),clock);
    } else if (kind==LAUNCHES && w->launch_retry<0) strcpy(text,"RETRYING");
    else if (!w->at[kind]) snprintf(text,sizeof text,"%s",state);
    else if (kind==DSN) {
        unsigned at=w->missions.timestamp;
        snprintf(text,sizeof text,"%s / %u S OLD",state?state:"DSN",utc(w)>at?utc(w)-at:0);
    } else snprintf(text,sizeof text,"%s / %u MIN OLD",state?state:"LL2",weather_age(w,kind));
    right(c,1148,36,10,state?t->highlight:t->accent,text);
}

static void empty(FcmCanvas *c, const FcmTheme *t, const char *name, const char *state, const char *hint)
{
    label(c,57,96,12,t->accent,name);
    label(c,57,133,22,t->text,state);
    wrap(c,57,192,11,32,4,t->muted,hint);
}

static float dot(SkyVector a, SkyVector b) { return a.x*b.x+a.y*b.y+a.z*b.z; }

static SkyBasis axes(Site p) { return sky_basis((float)p.lon,(float)p.lat); }

static bool project(Site eye, Site p, SkyPoint *q)
{
    SkyBasis view=axes(eye);
    SkyVector v=axes(p).sight;
    *q=(SkyPoint){CX+R*dot(v,view.east),CY-R*dot(v,view.north)};
    return p.active && dot(v,view.sight)>0;
}

static void focus(MissionGlobe *g, Site p)
{
    if (!p.active) return;
    if (!g->center.active) g->center=p;
    g->aim=p;
    g->spin=(GlobeSpin){0};
    g->rotate=false;
    g->seeking=true;
}

static bool globe_input(FcmStage *s, MissionGlobe *g, Site home)
{
    if (!g->center.active) g->center=(Site){22,-25,true};
    if (press(s,"Recenter",468,423,129)) focus(g,home);
    if (press(s,"Spin",605,423,129)) {
        g->rotate=g->paused || !g->rotate;
        g->paused=false;
        g->seeking=false;
        g->spin=(GlobeSpin){0};
    }
    int ev=fcm_region(s,"Mission globe",CX-R,CY-R,2*R+1,2*R+1);
    Site next=g->center;
    int action=globe_spin(s,ev,&g->spin,&next,CX,CY,R);
    if (ev || action) g->seeking=g->rotate=false;
    if (action==GLOBE_TURN) g->center=next;
    if (g->seeking) {
        double a=remainder(g->aim.lon-g->center.lon,360), b=g->aim.lat-g->center.lat;
        double f=1-exp(-8*(double)s->input.seconds);
        g->center.lon=remainder(g->center.lon+f*a,360);
        g->center.lat+=f*b;
        if (fabs(a)+fabs(b)<.03) { g->center=g->aim; g->seeking=false; }
    }
    if (g->rotate && !g->paused) g->center.lon=remainder(g->center.lon+5*(double)s->elapsed,360);
    return action==GLOBE_PICK;
}

static void globe(FcmStage *s, const MissionGlobe *g, Site site, const FcmTheme *t, const Weather *w)
{
    FcmCanvas *c=&s->canvas;
    fcm_profile(s,"Mission Earth");
    site_globe(c,t,w,g->center,CX,CY,R);
    for (int i=0; i<120; ++i) {
        float x=(float)cos(i*3*RAD), y=(float)sin(i*3*RAD);
        int n=i%10?3:9;
        fcm_line(c,CX+x*155,CY+y*155,CX+x*(155+n),CY+y*(155+n),1,t->muted,i%10?.48f:1);
    }
    SkyPoint p;
    if (site.active && project(g->center,site,&p)) {
        glow(c,p.x,p.y,3,0xc699ff);
        fcm_circle(c,p.x,p.y,7,1.4f,t->text,1);
    }
    obs_button(c,t,468,423,129,40,ICON_TARGET,"Recenter",false);
    bool spinning=g->rotate && !g->paused;
    obs_button(c,t,605,423,129,40,spinning?ICON_PAUSE:ICON_SPIN,spinning?"Stop spin":"Spin",spinning);
}

static float distance(const FcmStage *s, SkyPoint q)
{
    FcmStageTouch tap=s->input.touch;
    if (!tap.x && !tap.y) tap=s->previous;
    return hypotf(tap.x-q.x,tap.y-q.y);
}

static void tag(FcmCanvas *c, const FcmTheme *t, SkyPoint p, const char *s)
{
    float dx=p.x>CX?-26:26, dy=p.y>CY?-31:31;
    int w=(int)fcm_text_width(s,11,1)+18;
    int x=(int)(p.x+dx)-(dx<0?w:0), y=(int)(p.y+dy)-12;
    fcm_line(c,p.x,p.y,p.x+dx,p.y+dy,1.5f,t->highlight,1);
    fcm_box(c,x,y,w,25,4,t->highlight,t->highlight,1);
    label(c,x+9,y+7,11,t->background,s);
    fcm_circle(c,p.x,p.y,11,1.6f,t->highlight,.95f);
    glow(c,p.x,p.y,4,t->highlight);
}

/* Five rows per page. The list region owns the gesture even on a page
 * with fewer rows. Its ID is stable when the provider reorders results. */
static int list_input(FcmStage *s, int *page, int count)
{
    int pages=(count+ROWS-1)/ROWS;
    if (!pages) return -1;
    if (*page>=pages) *page=0;
    if (pages>1 && press(s,"Previous page",LIST,420,70)) *page=(*page+pages-1)%pages;
    if (pages>1 && press(s,"Next page",1083,420,70)) *page=(*page+1)%pages;
    if (fcm_region(s,"Mission list",LIST,110,338,ROW*ROWS)&FCM_PRESS) {
        int i=*page*ROWS+((int)s->input.touch.y-110)/ROW;
        if (i<count) return i;
    }
    return -1;
}

static void list_header(FcmCanvas *c, const FcmTheme *t, const char *caption, int page, int count)
{
    char text[32];
    label(c,LIST+8,85,11,t->accent,caption);
    snprintf(text,sizeof text,"%d / %d",page+1,(count+ROWS-1)/ROWS);
    if (count>ROWS) {
        obs_button(c,t,LIST,420,70,40,ICON_PREV,"",false);
        obs_button(c,t,1083,420,70,40,ICON_NEXT,"",false);
    }
    center(c,985,434,11,t->muted,text);
}

static void list_row(FcmCanvas *c, const FcmTheme *t, int row, bool selected, uint32_t ink,
                     const char *title, const char *sub, const char *status)
{
    int y=110+row*ROW;
    if (selected) {
        fcm_box(c,LIST,y,338,ROW-4,7,t->panel,t->panel,1);
        fcm_box(c,LIST,y+8,3,ROW-20,1,t->accent,t->accent,1);
    } else fcm_line(c,LIST+8,y+ROW-2,1145,y+ROW-2,1,t->muted,.21f);
    fit(c,LIST+14,y+9,308,13,selected?t->accent:t->text,title);
    fit(c,LIST+14,y+35,308-(int)fcm_text_width(status,10,1),10,t->muted,sub);
    right(c,1141,y+35,10,ink,status);
}

static Site pad(const Launch *a) { return (Site){a->lat,a->lon,a->located}; }

static int current_launch(const Missions *m, unsigned now)
{
    for (int i=0; i<m->count; ++i)
        if (m->launches[i].status==IN_FLIGHT || m->launches[i].status==HOLD) return i;
    for (int i=0; i<m->count; ++i) if (m->launches[i].net>=now) return i;
    return m->count-1;
}

static void select_launch(LaunchView *v, const Missions *m, int i)
{
    v->brief=false;
    const Launch *a=&m->launches[i];
    v->selected=true;
    memcpy(v->id,a->id,16);
    v->index=i;
    v->event=0;
    while (v->event+1<a->count && a->plan[v->event].offset<0) ++v->event;
    v->catalog=0;
    v->page=v->mode==PLAN?v->event/ROWS:i/ROWS;
    focus(&v->globe,pad(a));
}

static uint32_t status_color(const FcmTheme *t, int status)
{
    return status==FAILURE || status==PARTIAL ? 0xff785f : status==IN_FLIGHT || status==HOLD ?
           t->highlight : status==TBD || status==TBC ? t->muted : t->accent;
}

static void launch_card(FcmStage *s, LaunchView *v, const FcmTheme *t, Weather *w)
{
    FcmCanvas *c=&s->canvas;
    const Launch *a=&w->missions.launches[v->index];
    unsigned now=utc(w);
    bool more=*a->description || a->reports;
    if (more && ((fcm_region(s,"Mission brief",44,73,347,95)&FCM_PRESS) ||
                 (fcm_region(s,"Report history",44,368,347,99)&FCM_PRESS))) {
        v->brief=true;
        v->history_page=v->text_page=0;
        v->report=s->input.touch.y>300 && a->reports ? 1 : 0;
        v->report_at=v->report ? a->history[0].at : 0;
    }
    char text[128], clock[32], end[32];
    uint32_t ink=status_color(t,a->status);
    bool cached=weather_status(w,LAUNCHES)!=NULL;
    bool live=!cached && a->webcast==2;
    fcm_box(c,44,73,347,95,10,t->panel,t->panel,1);
    snprintf(text,sizeof text,"%s / %s",a->vehicle,*a->orbit?a->orbit:"ORBIT TBD");
    fit(c,59,86,more?217:313,11,t->accent,text);
    if (more) right(c,376,86,11,t->text,"BRIEF >");
    wrap(c,59,111,16,23,2,t->text,a->name);
    label(c,58,186,11,ink,states[a->status]);
    clock_text(clock,a->net,a->precision);
    snprintf(text,sizeof text,"%s%s",clock,a->precision<=5?" UTC":"");
    right(c,378,186,10,t->muted,text);
    int64_t delta=(int64_t)now-a->net;
    if (cached) strcpy(text,"SAVED SCHEDULE");
    else if (a->status==HOLD) strcpy(text,"ON HOLD");
    else if (a->precision<=1 && ((a->status==GO && delta<0) || (a->status==IN_FLIGHT && delta>=0)))
        duration_text(text,delta,a->precision==0);
    else if (a->status==GO && delta>=0) strcpy(text,"AWAITING REPORT");
    else if (a->status==GO || a->status==TBD || a->status==TBC) strcpy(text,"TENTATIVE");
    else strcpy(text,states[a->status]);
    fit(c,58,209,319,30,cached?t->highlight:ink,text);
    if (cached) {
        clock_text(clock,w->at[LAUNCHES]*60,1);
        snprintf(text,sizeof text,"SAVED %s UTC",clock);
    } else if (a->status==IN_FLIGHT && a->precision<=1 && delta>=0) strcpy(text,"ELAPSED FROM REPORTED T-0");
    else if (a->start && a->end && a->start!=a->end && a->precision<=1) {
        clock_text(clock,a->start,1);
        clock_text(end,a->end,1);
        snprintf(text,sizeof text,"WINDOW %s - %s",clock,a->start/86400==a->end/86400?end+6:end);
    } else if (a->precision<=1 && a->start && a->start==a->end) strcpy(text,"INSTANTANEOUS WINDOW");
    else strcpy(text,"NO PRECISE WINDOW");
    fit(c,58,255,320,10,t->muted,text);
    fcm_line(c,58,278,377,278,1,t->muted,.33f);
    snprintf(text,sizeof text,"%s   /   %s",*a->provider?a->provider:"--",*a->country?a->country:"--");
    fit(c,58,293,170,11,t->accent,text);
    if (a->videos) {
        if (fcm_region(s,"Webcasts",230,276,159,42)&FCM_PRESS) w->webcast=v->index+1;
        snprintf(text,sizeof text,live?"LIVE VIDEO / %d":"VIDEOS / %d",a->videos);
        fcm_box(c,238,282,148,32,7,t->panel,t->panel,1);
        obs_caption(c,312,298,148,10,live?t->highlight:t->accent,ICON_PLAY,text);
    } else right(c,378,294,10,live?t->highlight:t->muted,
                 live?"WEBCAST LIVE":a->webcast?"VIDEO LISTED":"NO VIDEO LISTED");
    fit(c,58,320,320,12,t->text,*a->site?a->site:"SITE NOT LISTED");
    fit(c,58,344,320,11,t->muted,*a->pad?a->pad:"PAD NOT LISTED");
    fcm_line(c,58,368,377,368,1,t->muted,.33f);
    clock_text(clock,a->reported?a->reported:a->edited,1);
    snprintf(text,sizeof text,"%s / %s UTC",a->reported?"REPORT":"UPDATED",clock);
    label(c,58,383,10,t->accent,text);
    if (a->reports) right(c,378,383,10,t->text,"HISTORY >");
    wrap(c,58,405,10,35,3,t->text,*a->note?a->note:"NO MISSION REPORT");
}

/* Wrap prose by words. A report opens in the same reading area as the
 * description so even a long entry can be read without covering the list. */
static void brief(FcmStage *s, LaunchView *v, const FcmTheme *t, const Launch *a)
{
    FcmCanvas *c=&s->canvas;
    if (v->report && (v->report>a->reports || a->history[v->report-1].at!=v->report_at)) {
        v->report=0;
        for (int i=0; i<a->reports; ++i) if (a->history[i].at==v->report_at) {
            v->report=i+1;
            v->history_page=i/ROWS;
            break;
        }
    }
    int pick=list_input(s,&v->history_page,a->reports);
    if (pick>=0) {
        v->report=pick+1;
        v->report_at=a->history[pick].at;
        v->text_page=0;
    }
    if (press(s,"Overview",410,420,120)) v->report=v->text_page=0;
    if (press(s,"Back to launch",690,420,105)) v->brief=false;
    obs_button(c,t,410,420,120,40,ICON_INFO,"Overview",!v->report);
    obs_button(c,t,690,420,105,40,ICON_PREV,"Back",false);
    char clock[32], text[80];
    if (a->reports) {
        snprintf(text,sizeof text,"REPORTS / %d",a->reports);
        list_header(c,t,text,v->history_page,a->reports);
        for (int i=v->history_page*ROWS; i<a->reports && i<(v->history_page+1)*ROWS; ++i) {
            report_time(clock,a->history[i].at);
            list_row(c,t,i%ROWS,i+1==v->report,t->accent,a->history[i].text,clock,"UTC >");
        }
    } else label(c,LIST+8,85,11,t->muted,"NO DATED REPORTS");
    const char *p=a->description;
    if (v->report) {
        report_time(clock,v->report_at);
        snprintf(text,sizeof text,"REPORT / %s UTC",clock);
        p=a->history[v->report-1].text;
    } else strcpy(text,"MISSION BRIEF");
    label(c,418,85,11,t->accent,text);
    if (!*p) p="No description published.";
    enum { COLS=37, LINES=14 };
    int lines=0;
    const char *start[80];
    while (*p && lines<80) {
        start[lines++]=p;
        if (strlen(p)<=COLS) break;
        int n=COLS;
        while (n>COLS/2 && p[n]!=' ') --n;
        p+=p[n]==' ' ? n+1 : COLS;
    }
    int pages=(lines+LINES-1)/LINES;
    if (v->text_page>=pages) v->text_page=0;
    if (pages>1) {
        if (press(s,"Previous paragraph",536,420,47)) v->text_page=(v->text_page+pages-1)%pages;
        if (press(s,"Next paragraph",637,420,47)) v->text_page=(v->text_page+1)%pages;
        obs_button(c,t,536,420,47,40,ICON_PREV,"",false);
        obs_button(c,t,637,420,47,40,ICON_NEXT,"",false);
        snprintf(text,sizeof text,"%d/%d",v->text_page+1,pages);
        center(c,610,434,10,t->muted,text);
    }
    fcm_box(c,410,110,385,298,9,t->panel,t->panel,.72f);
    for (int i=v->text_page*LINES; i<lines && i<(v->text_page+1)*LINES; ++i) {
        int n=i+1==lines ? (int)strlen(start[i]) : (int)(start[i+1]-start[i]);
        snprintf(text,sizeof text,"%.*s",n,start[i]);
        label(c,422,124+i%LINES*20,11,t->text,text);
    }
}

static void pads(FcmStage *s, LaunchView *v, const FcmTheme *t, const Weather *w, Site site)
{
    FcmCanvas *c=&s->canvas;
    const Missions *m=&w->missions;
    int choice=list_input(s,&v->page,m->count);
    if (choice>=0) select_launch(v,m,choice);
    bool pick=globe_input(s,&v->globe,pad(&m->launches[v->index]));
    globe(s,&v->globe,site,t,w);
    float nearest=18;
    int hit=-1;
    SkyPoint q;
    for (int j=1; j<=m->count; ++j) {
        int i=(v->index+j)%m->count;
        const Launch *a=&m->launches[i];
        if (!project(v->globe.center,pad(a),&q)) continue;
        if (pick && distance(s,q)<nearest) { nearest=distance(s,q); hit=i; }
        if (i!=v->index) {
            fcm_circle(c,q.x,q.y,6,1.5f,t->text,.85f);
            glow(c,q.x,q.y,2.4f,status_color(t,a->status));
        }
    }
    if (hit>=0) select_launch(v,m,hit);
    const Launch *a=&m->launches[v->index];
    if (project(v->globe.center,pad(a),&q)) tag(c,t,q,*a->country?a->country:"PAD");
    center(c,CX,79,10,t->muted,a->located?"DRAG EARTH / TAP A PAD":"PAD COORDINATES UNAVAILABLE");
    list_header(c,t,"LAUNCH LIBRARY 2 / UTC",v->page,m->count);
    for (int i=v->page*ROWS; i<m->count && i<(v->page+1)*ROWS; ++i) {
        char clock[32], sub[80];
        const Launch *row=&m->launches[i];
        clock_text(clock,row->net,row->precision);
        snprintf(sub,sizeof sub,"%s  %.10s",clock,row->vehicle);
        list_row(c,t,i%ROWS,i==v->index,status_color(t,row->status),row->name,sub,states[row->status]);
    }
}

static SkyPoint event_point(float f)
{
    /* A sequence diagram. Slots are ordered events, not spacetime coordinates. */
    return (SkyPoint){455+288*f*f,372-183*f-63*sinf(f*2.5f)};
}

static void plan(FcmStage *s, LaunchView *v, const FcmTheme *t, const Launch *a)
{
    FcmCanvas *c=&s->canvas;
    center(c,CX,83,11,t->accent,"FLIGHT PLAN / SCHEMATIC");
    if (!a->count) {
        label(c,460,192,16,t->text,"NO PUBLISHED TIMELINE");
        label(c,460,232,11,t->muted,"SEE THE LATEST REPORT ON THE LEFT");
        return;
    }
    int picked=list_input(s,&v->page,a->count);
    if (picked>=0) v->event=picked;
    int ev=fcm_region(s,"Plan time",418,109,366,353);
    int last=a->count-1;
    if (obs_drag_sample(s,ev)) {
        if (s->input.touch.y>398) {
            float f=fmaxf(0,fminf(1,(s->input.touch.x-442.f)/318));
            v->event=(int)roundf(f*last);
        } else {
            float best=10000;
            for (int i=0; i<=last; ++i) {
                float d=distance(s,event_point(last?(float)i/last:0));
                if (d<best) { best=d; v->event=i; }
            }
        }
        v->page=v->event/ROWS;
    }
    const Milestone *selected=&a->plan[v->event];
    char text[80], stamp[32];
    duration_text(stamp,selected->offset,true);
    label(c,430,132,17,t->highlight,stamp);
    fit(c,430,163,233,13,t->text,selected->name);
    for (int i=1; i<=80; ++i) {
        SkyPoint p=event_point((i-1)/80.f), q=event_point(i/80.f);
        line(c,p,q,9,t->accent,.09f);
        line(c,p,q,2,t->accent,.78f);
    }
    list_header(c,t,"PLANNED EVENTS",v->page,a->count);
    fcm_line(c,442,421,760,421,2,t->secondary,.9f);
    for (int i=0; i<=last; ++i) {
        float f=last?(float)i/last:0;
        SkyPoint p=event_point(f);
        const Milestone *e=&a->plan[i];
        uint32_t ink=i==v->event?t->highlight:e->offset<0?t->muted:t->accent;
        fcm_circle(c,p.x,p.y,4,8,t->background,1);
        fcm_circle(c,p.x,p.y,3,1.6f,ink,1);
        fcm_line(c,442+318*f,417,442+318*f,425,1.35f,ink,1);
        if (i==v->event) {
            glow(c,p.x,p.y,4,ink);
            fcm_circle(c,p.x,p.y,10,1.5f,ink,1);
            glow(c,442+318*f,421,4,ink);
        }
        if (i/ROWS!=v->page) continue;
        duration_text(stamp,e->offset,true);
        snprintf(text,sizeof text,"STEP %02d",i+1);
        list_row(c,t,i%ROWS,i==v->event,ink,e->name,stamp,text);
    }
    center(c,CX,447,10,t->muted,"DRAG TO BROWSE / PLANNED ONLY");
}

static bool matches(const Launch *a, const OrbitalObject *p)
{
    return *a->designator && !memcmp(a->designator,p->designator,8) &&
           (a->status==SUCCESS || a->status==DEPLOYED || a->status==IN_FLIGHT || a->status==PARTIAL);
}

bool mission_track(FcmStage *s, const LaunchView *v, const Weather *w, Tracking *tracking)
{
    if (v->mode!=OBJECTS || v->brief || !v->catalog || !weather_available(w,FLEET) ||
        !weather_available(w,LAUNCHES) || !press(s,"Track in Orbit",LIST,415,338)) return false;
    const Missions *m=&w->missions;
    for (int j=0; j<m->count; ++j) if (!memcmp(m->launches[j].id,v->id,16)) {
        for (int i=0; i<m->satellites; ++i) {
            const OrbitalObject *p=&m->objects[i];
            if (p->catalog==v->catalog && matches(&m->launches[j],p)) {
                tracking_object(tracking,p);
                return true;
            }
        }
    }
    return false;
}

static bool position(const OrbitalObject *p, unsigned at, Position *result)
{
    Orbit model;
    return fabs(at-p->elements.epoch)<=14*86400 && orbit_init(&model,p->elements) &&
           orbit_position(&model,at,(Site){0},result);
}

static void objects(FcmStage *s, LaunchView *v, const FcmTheme *t, const Weather *w, Site site)
{
    FcmCanvas *c=&s->canvas;
    const Missions *m=&w->missions;
    const Launch *a=&m->launches[v->index];
    int indices[MAX_OBJECTS], n=0, selected=0;
    bool available=weather_available(w,FLEET);
    for (int i=0; available && i<m->satellites; ++i) {
        if (!matches(a,&m->objects[i])) continue;
        if (v->catalog==m->objects[i].catalog) selected=n;
        indices[n++]=i;
    }
    label(c,LIST+5,84,11,t->accent,"CELESTRAK / RECENT OBJECTS");
    const char *state=weather_status(w,FLEET);
    if (!n) {
        v->catalog=0;
        fit(c,LIST+5,142,325,16,t->highlight,available?"NO MATCH YET":state);
        wrap(c,LIST+5,184,11,32,5,t->muted,"AN ORBIT NEEDS BOTH A LAUNCH DESIGNATOR AND PUBLISHED ELEMENTS.");
        if (available) {
            for (int j=m->count-1; j>=0; --j) {
                int i=0;
                while (i<m->satellites && !matches(&m->launches[j],&m->objects[i])) ++i;
                if (i==m->satellites) continue;
                obs_button(c,t,LIST,307,338,40,ICON_ROCKET,"Latest matched launch",false);
                fit(c,LIST+5,363,327,11,t->text,m->launches[j].name);
                if (press(s,"Latest matched launch",LIST,307,338)) select_launch(v,m,j);
                break;
            }
        }
        globe_input(s,&v->globe,pad(a));
        globe(s,&v->globe,site,t,w);
        SkyPoint q;
        if (project(v->globe.center,pad(a),&q)) tag(c,t,q,"PAD");
        return;
    }
    if (n>1 && press(s,"Previous object",LIST,348,90)) selected=(selected+n-1)%n;
    if (n>1 && press(s,"Next object",1064,348,90)) selected=(selected+1)%n;
    const OrbitalObject *p=&m->objects[indices[selected]];
    Position current;
    bool valid=position(p,utc(w),&current);
    Site home=valid?(Site){current.ground.lat,current.ground.lon,true}:pad(a);
    if (p->catalog!=v->catalog) focus(&v->globe,home);
    if (globe_input(s,&v->globe,home) && n>1) {
        /* Only a release without a drag can select. Start after the current
         * object so successive taps can resolve overlapping subpoints. */
        float best=18;
        int hit=-1;
        for (int j=1; j<=n; ++j) {
            int k=(selected+j)%n;
            Position other;
            SkyPoint q;
            if (!position(&m->objects[indices[k]],utc(w),&other) ||
                !project(v->globe.center,(Site){other.ground.lat,other.ground.lon,true},&q)) continue;
            float d=distance(s,q);
            if (d<best) {
                best=d;
                hit=k;
                current=other;
                if (d<5) break;
            }
        }
        if (hit>=0) {
            selected=hit;
            p=&m->objects[indices[hit]];
            valid=true;
            focus(&v->globe,(Site){current.ground.lat,current.ground.lon,true});
        }
    }
    v->catalog=p->catalog;
    globe(s,&v->globe,site,t,w);
    center(c,CX,79,10,t->muted,n>1?"SGP4 PREDICTIONS / TAP A DOT":"SGP4 / PREDICTED SUBPOINT");
    for (int j=1; j<=n; ++j) {
        int k=(selected+j)%n;
        Position other;
        SkyPoint q;
        if (!position(&m->objects[indices[k]],utc(w),&other) ||
            !project(v->globe.center,(Site){other.ground.lat,other.ground.lon,true},&q)) continue;
        if (k==selected) tag(c,t,q,p->designator);
        else glow(c,q.x,q.y,2.2f,t->accent);
    }
    char text[80];
    fit(c,LIST+5,126,325,19,t->text,p->name);
    snprintf(text,sizeof text,"%s / NORAD %u",p->designator,p->catalog);
    label(c,LIST+5,165,11,t->accent,text);
    snprintf(text,sizeof text,"%s / GP AGE %.1f H",state?state:"CELESTRAK",(utc(w)-p->elements.epoch)/3600);
    fit(c,LIST+5,192,325,10,state?t->highlight:t->muted,text);
    if (valid) {
        snprintf(text,sizeof text,"%.1f KM    %.3f KM/S",current.height,current.speed);
        label(c,LIST+5,239,14,t->text,text);
        snprintf(text,sizeof text,"%.3f DEG INCLINATION",p->elements.inclination);
        label(c,LIST+5,273,11,t->muted,text);
    } else label(c,LIST+5,239,12,t->highlight,"NO CURRENT POSITION");
    label(c,LIST+5,312,10,t->muted,"MAY INCLUDE STAGES OR DEBRIS");
    if (n>1) {
        obs_button(c,t,LIST,348,90,40,ICON_PREV,"",false);
        obs_button(c,t,1064,348,90,40,ICON_NEXT,"",false);
    }
    snprintf(text,sizeof text,"%d / %d",selected+1,n);
    center(c,985,362,11,t->text,text);
    obs_button(c,t,LIST,415,338,40,ICON_SATELLITE,"Track in Orbit",true);
}

/* The horizontal axis is mission time. Only draw between adjacent webcast
 * samples. No stage positions, landing or ground track inferred from speed. */
static void replay(FcmStage *s, LaunchView *v, const FcmTheme *t, const Weather *w)
{
    enum { X=427, Y=132, W=681, H=253 };
    static const int rates[]={1,10,30};
    static const struct { int at; const char *name; } events[]={
        {0,"LIFTOFF"},{61,"MAX Q"},{150,"MAIN ENGINE CUTOFF"},{166,"BOOSTBACK START"},
        {199,"BOOSTBACK END"},{225,"APOGEE"},{337,"ENTRY BURN START"},
        {353,"ENTRY BURN END"},{404,"LANDING BURN START"}
    };
    FcmCanvas *c=&s->canvas;
    const Missions *m=&w->missions;
    if (!weather_available(w,BOOSTER)) {
        empty(c,t,"IRIDIUM NEXT 8 / 2019",weather_status(w,BOOSTER),"FIRST STAGE WEBCAST ARCHIVE");
        return;
    }
    if (press(s,"Booster speed",920,11,105)) v->speed=(v->speed+1)%3;
    if (press(s,"Booster play",1034,11,115)) {
        if (v->cursor>=FLIGHT_SECONDS-1) v->cursor=0;
        v->stopped=!v->stopped;
    }
    int ev=fcm_region(s,"Flight time",X-16,Y-30,W+32,H+98);
    if (obs_drag_sample(s,ev)) {
        v->cursor=fmax(0,fmin(1,(s->input.touch.x-X)/(double)W))*(FLIGHT_SECONDS-1);
        v->stopped=true;
    }
    int event=0;
    int count=(int)(sizeof events/sizeof *events);
    while (event+1<count && v->cursor>=events[event+1].at) ++event;
    if (press(s,"Previous burn",54,413,145)) {
        if (v->cursor-events[event].at<1) event=(event+count-1)%count;
        v->cursor=events[event].at;
        v->stopped=true;
    }
    if (press(s,"Next burn",210,413,145)) {
        event=(event+1)%count;
        v->cursor=events[event].at;
        v->stopped=true;
    }
    if (!v->stopped) {
        v->cursor+=rates[v->speed]*(double)s->elapsed;
        if (v->cursor>=FLIGHT_SECONDS-1) { v->cursor=FLIGHT_SECONDS-1; v->stopped=true; }
        while (event+1<count && v->cursor>=events[event+1].at) ++event;
    }
    char text[64];
    snprintf(text,sizeof text,"%dX",rates[v->speed]);
    obs_button(c,t,920,11,105,40,ICON_NONE,text,false);
    bool restart=v->cursor>=FLIGHT_SECONDS-1;
    obs_button(c,t,1034,11,115,40,!v->stopped?ICON_PAUSE:restart?ICON_RESET:ICON_PLAY,
               !v->stopped?"Hold":restart?"Restart":"Play",true);
    fcm_box(c,44,73,325,92,10,t->panel,t->panel,1);
    label(c,59,89,10,t->accent,"2019-01-11 / FALCON 9 STAGE 1");
    label(c,59,119,20,t->text,"IRIDIUM NEXT 8");
    int index=(int)round(v->cursor);
    duration_text(text,index,true);
    label(c,58,190,28,t->text,text);
    label(c,58,242,10,t->accent,"ALTITUDE KM");
    label(c,217,242,10,t->highlight,"SPEED M/S");
    if (m->height[index]!=GAP) {
        snprintf(text,sizeof text,"%.1f",m->height[index]/10.);
        label(c,58,264,23,t->accent,text);
        snprintf(text,sizeof text,"%.1f",m->speed[index]/10.);
        label(c,217,264,23,t->highlight,text);
    } else label(c,58,266,15,t->muted,"NO WEBCAST SAMPLE");
    fcm_line(c,58,311,355,311,1,t->muted,.35f);
    duration_text(text,events[event].at,true);
    label(c,58,332,11,t->muted,"LAST EVENT");
    right(c,355,332,11,t->muted,text);
    label(c,58,358,16,t->text,events[event].name);
    obs_button(c,t,54,413,145,40,ICON_PREV,"Event",false);
    obs_button(c,t,210,413,145,40,ICON_NEXT,"Event",false);
    label(c,X,86,11,t->accent,"ALTITUDE / KM");
    center(c,X+W/2,86,11,t->text,"ARCHIVE / WEBCAST READINGS");
    right(c,X+W,86,11,t->highlight,"SPEED / M/S");
    fcm_box(c,X,Y,W,H,0,t->panel,t->background,.45f);
    for (int i=0; i<=20; ++i) {
        float y=Y+H-H*i/20.f;
        fcm_line(c,X,y,X+W,y,1,t->muted,i%5?.12f:.35f);
        if (i%5) continue;
        snprintf(text,sizeof text,"%d",i*6);
        right(c,X-10,y-5,10,t->accent,text);
        snprintf(text,sizeof text,"%d",i*100);
        label(c,X+W+9,y-5,10,t->highlight,text);
    }
    for (int i=0; i<=420; i+=15) {
        float x=X+i*(W/426.f);
        fcm_line(c,x,Y,x,Y+H,1,t->muted,i%60?.12f:.35f);
        if (i%60) continue;
        snprintf(text,sizeof text,"%d:00",i/60);
        center(c,x,Y+H+15,10,t->muted,text);
    }
    for (int j=0; j<2; ++j) {
        const uint16_t *a=j?m->speed:m->height;
        uint32_t ink=j?t->highlight:t->accent;
        SkyPoint last={0};
        for (int i=0; i<FLIGHT_SECONDS; ++i) {
            if (a[i]==GAP) continue;
            SkyPoint q={X+i*(W/426.f),Y+H-H*a[i]/(j?20000.f:1200.f)};
            if (!j && i<=index) fcm_line(c,q.x,q.y,q.x,Y+H,1.4f,ink,.13f);
            if (i && a[i-1]!=GAP) {
                line(c,last,q,7,ink,i<=index?.14f:.05f);
                line(c,last,q,2,ink,i<=index?1:.48f);
            }
            if (i==index) glow(c,q.x,q.y,4,ink);
            last=q;
        }
    }
    float head=X+index*(W/426.f);
    fcm_line(c,head,Y,head,Y+H,1.4f,t->text,.87f);
    fcm_line(c,X,430,X+W,430,2,t->secondary,1);
    for (int j=0; j<count; ++j) {
        float x=X+events[j].at*(W/426.f);
        fcm_line(c,x,425,x,435,1.6f,t->text,1);
    }
    glow(c,head,430,4,t->highlight);
    center(c,X+W/2,450,10,t->muted,"DRAG TO SEEK / ELAPSED MIN:SEC / GAPS IN WEBCAST");
}

void launch_view(FcmStage *s, LaunchView *v, const FcmTheme *t, Weather *w, Site site)
{
    FcmCanvas *c=&s->canvas;
    const Missions *m=&w->missions;
    for (int i=0; i<4; ++i) if (press(s,modes[i].name,475+118*i,485,111)) {
        v->brief=false;
        v->mode=i;
        v->page=(i==PLAN?v->event:v->index)/ROWS;
        v->globe.spin=(GlobeSpin){0};
        if (i==PADS && v->index<m->count) focus(&v->globe,pad(&m->launches[v->index]));
        if (i==OBJECTS) v->catalog=0;
    }
    if (v->mode==REPLAY) {
        w->request=1u<<BOOSTER;
        replay(s,v,t,w);
        return;
    }
    w->request=1u<<LAUNCHES;
    feed_clock(c,t,w,LAUNCHES);
    if (!weather_available(w,LAUNCHES)) {
        const char *state=weather_status(w,LAUNCHES);
        const char *hint="WORLDWIDE SCHEDULE AND REPORTS";
        if (w->launch_retry>0) {
            hint=w->launch_limited ? "PHONES ON THE SAME NETWORK CAN SHARE THE HOURLY REQUEST LIMIT." :
                                     "COULD NOT REFRESH THE SCHEDULE. CHECK YOUR CONNECTION.";
            char clock[32], text[64];
            retry_time(clock,w->launch_retry);
            snprintf(text,sizeof text,"RETRY IN %s",clock);
            label(c,57,271,16,t->highlight,text);
        }
        empty(c,t,"LAUNCH LIBRARY 2",state,hint);
        globe_input(s,&v->globe,(Site){20,-70,true});
        globe(s,&v->globe,site,t,w);
        return;
    }
    int i=0;
    while (i<m->count && (!v->selected || memcmp(v->id,m->launches[i].id,16))) ++i;
    if (i==m->count) select_launch(v,m,current_launch(m,utc(w)));
    else {
        if (i!=v->index && v->mode==PADS) v->page=i/ROWS;
        v->index=i;
        if (v->event>=m->launches[i].count) v->event=0;
    }
    if (v->brief) brief(s,v,t,&m->launches[v->index]);
    else if (v->mode==PADS) pads(s,v,t,w,site);
    else if (v->mode==PLAN) plan(s,v,t,&m->launches[v->index]);
    else {
        w->request|=1u<<FLEET;
        objects(s,v,t,w,site);
    }
    launch_card(s,v,t,w);
}

static const char *craft_name(const Link *p)
{
    static const struct { const char *code, *name; } names[]={
        {"JWST","JAMES WEBB"},{"NHPC","NEW HORIZONS"},{"KPLO","DANURI"},{"VGR1","VOYAGER 1"},
        {"VGR2","VOYAGER 2"},{"STA","STEREO A"},{"ORX","OSIRIS-APEX"},{"M01O","MARS ODYSSEY"},
        {"MSL","CURIOSITY"},{"MRO","MARS RECON ORBITER"},{"M20","PERSEVERANCE"},
        {"RST","ROMAN"},{"LRO","LUNAR RECON ORBITER"},{"MEX","MARS EXPRESS"},
        {"TGO","TRACE GAS ORBITER"},{"PSP","PARKER SOLAR PROBE"},{"JNO","JUNO"}
    };
    if (!p->direction) return "NO ACTIVE LINK";
    for (size_t i=0; i<sizeof names/sizeof *names; ++i)
        if (!strcmp(names[i].code,p->craft)) return names[i].name;
    return p->craft;
}

static void rate_text(char text[32], double rate)
{
    if (rate<=0) strcpy(text,"--");
    else if (rate>=1e9) snprintf(text,32,"%.5G GBPS",rate/1e9);
    else if (rate>=1e6) snprintf(text,32,"%.5G MBPS",rate/1e6);
    else if (rate>=1000) snprintf(text,32,"%.5G KBPS",rate/1000);
    else snprintf(text,32,"%.5G BPS",rate);
}

static uint32_t link_color(const FcmTheme *t, const Link *p)
{
    return p->direction==DOWNLINK?t->accent:p->direction==UPLINK?t->highlight:t->muted;
}

static void connection(FcmCanvas *c, const FcmTheme *t, const Link *p, unsigned at)
{
    char text[80], clock[32];
    uint32_t ink=link_color(t,p);
    fcm_box(c,44,73,347,80,10,t->panel,t->panel,1);
    snprintf(text,sizeof text,"DSS-%d / %s / %s",p->dish,stations[p->station],*p->craft?p->craft:"IDLE");
    fit(c,59,88,313,11,ink,text);
    fit(c,59,113,315,21,t->text,craft_name(p));
    label(c,58,166,11,ink,p->direction==DOWNLINK?"DOWNLINK":p->direction==UPLINK?"UPLINK":"INACTIVE");
    snprintf(text,sizeof text,"%s BAND",*p->band?p->band:"--");
    right(c,377,166,11,t->muted,text);
    rate_text(text,p->rate);
    fit(c,58,189,319,27,ink,text);
    if (p->power==-1000 || !p->direction) strcpy(text,"--");
    else snprintf(text,sizeof text,"%.5G %s",p->power,p->direction==UPLINK?"KW":"DBM");
    label(c,58,231,10,t->muted,p->direction==UPLINK?"POWER TRANSMITTED":
          p->direction==DOWNLINK?"POWER RECEIVED":"POWER");
    right(c,377,230,12,t->text,text);
    fcm_line(c,58,254,377,254,1,t->muted,.33f);
    label(c,58,267,10,t->muted,"AZIMUTH DEG");
    label(c,236,267,10,t->muted,"ELEVATION DEG");
    for (int i=0; i<2; ++i) {
        double angle=i?p->el:p->az;
        if (angle<0) strcpy(text,"--"); else snprintf(text,sizeof text,"%.1f",angle);
        label(c,58+i*178,287,18,t->text,text);
    }
    if (p->km>0) {
        snprintf(text,sizeof text,"%.0f KM",p->km);
        label(c,58,323,14,t->accent,text);
        double sec=p->km/299792.458;
        if (sec<60) snprintf(text,sizeof text,"ONE WAY   %.3f S",sec);
        else snprintf(text,sizeof text,"ONE WAY   %02u:%02u:%02u",(unsigned)sec/3600,
                      (unsigned)sec/60%60,(unsigned)sec%60);
        label(c,58,348,12,t->text,text);
        label(c,58,371,10,t->muted,"CALCULATED / JPL EARTH CENTER");
    } else label(c,58,337,11,t->muted,"NO DISTANCE SOLUTION");
    fcm_line(c,58,391,377,391,1,t->muted,.33f);
    wrap(c,58,401,10,35,2,t->text,*p->activity?p->activity:"NO ACTIVITY REPORT");
    if (p->wind<0) strcpy(text,"WIND --");
    else snprintf(text,sizeof text,"WIND %g KM/H",p->wind/10.);
    right(c,377,447,10,t->accent,text);
    clock_text(clock,at,0);
    snprintf(text,sizeof text,"NASA / %.8s UTC",clock+6);
    label(c,58,447,10,t->muted,text);
}

/* Project the reported local horizontal direction into the globe camera.
 * The outer tick is just the end of the display ray, never a spacecraft fix. */
static void link_ray(FcmCanvas *c, const FcmTheme *t, const NetworkView *d, const Link *p,
                     SkyPoint origin, bool selected)
{
    if (!p->direction || p->az<0 || p->el<0) return;
    SkyBasis station=axes(complexes[p->station]), eye=axes(d->globe.center);
    double a=p->az*RAD, h=p->el*RAD;
    float e=(float)(cos(h)*sin(a)), n=(float)(cos(h)*cos(a)), up=(float)sin(h);
    float x=e*dot(station.east,eye.east)+n*dot(station.north,eye.east)+up*dot(station.sight,eye.east);
    float y=-e*dot(station.east,eye.north)-n*dot(station.north,eye.north)-up*dot(station.sight,eye.north);
    float length=hypotf(x,y);
    if (length<.001f) return;
    x/=length;
    y/=length;
    float dx=origin.x-CX, dy=origin.y-CY, along=dx*x+dy*y;
    float extent=sqrtf(fmaxf(0,along*along+170*170-dx*dx-dy*dy))-along;
    SkyPoint end={origin.x+extent*x,origin.y+extent*y};
    uint32_t ink=link_color(t,p);
    if (!selected) line(c,origin,end,1.4f,ink,.48f);
    else {
        beam(c,origin,end,ink,p->direction==UPLINK?(float)d->phase:1-(float)d->phase);
        fcm_circle(c,end.x,end.y,5,1.5f,t->text,1);
    }
}

/* Wireframe paraboloid in local east/north/up coordinates. The orbiting
 * camera is independent of the physical azimuth and elevation. */
typedef struct { double yaw, az, el; } Dish;

static SkyPoint dish_project(Dish d, double x, double y, double z)
{
    double side=cos(d.yaw)*x-sin(d.yaw)*y, depth=sin(d.yaw)*x+cos(d.yaw)*y;
    return (SkyPoint){CX+(float)side,277-(float)(z*.954+depth*.3)};
}

static SkyPoint bowl(Dish d, double r, double phi, double forward)
{
    double x=r*cos(phi), y=r*sin(phi);
    double h=forward*cos(d.el)-y*sin(d.el), z=forward*sin(d.el)+y*cos(d.el);
    return dish_project(d,cos(d.az)*x+sin(d.az)*h,-sin(d.az)*x+cos(d.az)*h,z);
}

static void antenna(FcmStage *s, NetworkView *v, const FcmTheme *t, const Link *p)
{
    FcmCanvas *c=&s->canvas;
    int ev=fcm_region(s,"Antenna",400,66,407,347);
    if (obs_drag_sample(s,ev) && !(ev&FCM_PRESS))
        v->yaw=remainder(v->yaw+((int)s->input.touch.x-s->previous.x)*.012,360*RAD);
    if (p->az<0 || p->el<0) {
        center(c,CX,246,12,t->muted,"NO POINTING DATA");
        return;
    }
    Dish d={v->yaw,p->az*RAD,p->el*RAD};
    uint32_t ink=link_color(t,p);
    center(c,CX,81,10,t->muted,"ANTENNA / DRAG TO ROTATE");
    for (int i=0; i<96; ++i) {
        double a=360*RAD*i/96, b=360*RAD*(i+1)/96;
        SkyPoint q=dish_project(d,101*cos(a),101*sin(a),-98);
        line(c,q,dish_project(d,101*cos(b),101*sin(b),-98),1,t->secondary,.8f);
        if (i%4==0) line(c,q,dish_project(d,91*cos(a),91*sin(a),-98),1,t->accent,.75f);
        if (i%24==0) {
            const char *const compass[]={"E","N","W","S"};
            q=dish_project(d,119*cos(a),119*sin(a),-98);
            center(c,q.x,q.y-4,10,t->muted,compass[i/24]);
        }
        if (i%12==0) {
            SkyPoint base=dish_project(d,48*cos(a),48*sin(a),-97);
            SkyPoint apex=dish_project(d,13*cos(a),13*sin(a),-8);
            line(c,base,apex,3,t->secondary,.86f);
            line(c,base,dish_project(d,13*cos(a+.7854),13*sin(a+.7854),-8),1,t->muted,.7f);
            line(c,base,dish_project(d,48*cos(a+.7854),48*sin(a+.7854),-97),3,t->secondary,1);
        }
    }
    SkyPoint feed=bowl(d,0,0,83), ray=bowl(d,0,0,166);
    if (p->direction) beam(c,feed,ray,ink,p->direction==UPLINK?(float)v->phase:1-(float)v->phase);
    for (int i=1; i<=11; ++i) {
        double r=i*9, f=r*r/332;
        for (int j=0; j<64; ++j) {
            double a=j*360*RAD/64, b=(j+1)*360*RAD/64;
            SkyPoint q=bowl(d,r,a,f);
            line(c,q,bowl(d,r,b,f),i==11?2.4f:1,ink,i==11?1:.56f);
            if (j%2==0) line(c,q,bowl(d,r-9,a,(r-9)*(r-9)/332),1,ink,.55f);
            if (i==11 && j%16==0) line(c,q,feed,1.7f,t->text,.9f);
        }
    }
    glow(c,feed.x,feed.y,4,t->text);
}

static bool same_link(const Link *a, const Link *b)
{
    return a->dish==b->dish && a->direction==b->direction &&
           !strcmp(a->craft,b->craft) && !strcmp(a->band,b->band);
}

static void station(NetworkView *d, int i)
{
    d->station=i;
    d->selected=(Link){0};
    d->index=0;
    focus(&d->globe,complexes[i]);
}

void network_view(FcmStage *s, NetworkView *d, const FcmTheme *t, Weather *w, Site site)
{
    FcmCanvas *c=&s->canvas;
    const Missions *m=&w->missions;
    w->request=1u<<DSN;
    feed_clock(c,t,w,DSN);
    if (!d->globe.center.active) station(d,0);
    for (int i=0; i<3; ++i) if (press(s,stations[i],475+123*i,485,116)) station(d,i);
    if (press(s,"Motion",844,485,102)) d->still=!d->still;
    d->globe.paused=d->still;
    if (d->detail && press(s,"Globe view",467,423,129)) d->detail=false;
    if (!weather_available(w,DSN)) {
        empty(c,t,"DEEP SPACE NETWORK",weather_status(w,DSN),"AWAITING A CURRENT NASA ANTENNA REPORT");
        d->detail=false;
        d->selected=(Link){0};
        globe_input(s,&d->globe,complexes[d->station]);
        d->still=d->globe.paused;
        globe(s,&d->globe,site,t,w);
        return;
    }
    if (!d->detail) {
        bool pick=globe_input(s,&d->globe,complexes[d->station]);
        d->still=d->globe.paused;
        if (pick) for (int j=0; j<3; ++j) {
            SkyPoint q;
            if (project(d->globe.center,complexes[j],&q) && distance(s,q)<20) station(d,j);
        }
    }
    int rows[MAX_LINKS], n=0, selected=-1;
    for (int pass=0; pass<3; ++pass) {
        for (int i=0; i<m->signals; ++i) {
            const Link *p=&m->links[i];
            if (p->station!=d->station || p->direction!=(pass+1)%3) continue;
            /* DSN may report two receivers on the same band and dish. Keep
             * the chosen reading when rows move, including a zero-rate one. */
            if (same_link(p,&d->selected) && (selected<0 ||
                (p->rate==d->selected.rate && p->power==d->selected.power))) selected=n;
            rows[n++]=i;
        }
    }
    if (!n) {
        empty(c,t,"DEEP SPACE NETWORK","NO DISH REPORTS","SELECT ANOTHER COMPLEX");
        return;
    }
    if (selected<0) {
        selected=0;
        for (int i=1; i<n; ++i)
            if (m->links[rows[i]].direction==DOWNLINK && m->links[rows[i]].rate>m->links[rows[selected]].rate)
                selected=i;
        d->index=selected/ROWS;
    }
    int choice=list_input(s,&d->index,n);
    if (choice>=0) {
        selected=choice;
        focus(&d->globe,complexes[d->station]);
    }
    const Link *p=&m->links[rows[selected]];
    d->selected=*p;
    if (!d->still && p->direction) d->phase=fmod(d->phase+(double)s->elapsed*.7,1);
    connection(c,t,p,m->timestamp);
    char text[64];
    snprintf(text,sizeof text,"%s / SIGNALS",stations[d->station]);
    list_header(c,t,text,d->index,n);
    for (int i=d->index*ROWS; i<n && i<(d->index+1)*ROWS; ++i) {
        const Link *a=&m->links[rows[i]];
        char rate[32], name[64];
        snprintf(name,sizeof name,"DSS-%d   %s",a->dish,craft_name(a));
        if (a->direction) snprintf(text,sizeof text,"%s / %s BAND",a->direction==DOWNLINK?"DOWN":"UP",
                                   *a->band?a->band:"--");
        else strcpy(text,"INACTIVE");
        rate_text(rate,a->rate);
        list_row(c,t,i%ROWS,i==selected,link_color(t,a),name,text,rate);
    }
    if (press(s,"Dish view",399,423,64)) d->detail=!d->detail;
    if (d->detail) {
        antenna(s,d,t,p);
        obs_button(c,t,467,423,129,40,ICON_GLOBE,"Globe",false);
        if (press(s,"Reset angle",605,423,129)) d->yaw=0;
        obs_button(c,t,605,423,129,40,ICON_RESET,"Reset",false);
    } else {
        globe(s,&d->globe,site,t,w);
        center(c,CX,76,10,t->muted,"DEEP SPACE NETWORK");
        SkyPoint q;
        for (int i=0; i<3; ++i) if (project(d->globe.center,complexes[i],&q)) {
            for (int j=0; j<m->signals; ++j)
                if (m->links[j].station==i && &m->links[j]!=p) link_ray(c,t,d,&m->links[j],q,false);
            if (i==d->station) {
                link_ray(c,t,d,p,q,true);
                fcm_circle(c,q.x,q.y,12,1.5f,t->text,1);
            }
            glow(c,q.x,q.y,4,i==d->station?link_color(t,p):t->text);
        }
    }
    obs_button(c,t,399,423,64,40,ICON_DISH,"Dish",d->detail);
}

void mission_footer(FcmCanvas *c, const FcmTheme *t, const LaunchView *v, const NetworkView *d)
{
    if (d) {
        for (int i=0; i<3; ++i) obs_button(c,t,475+123*i,485,116,40,ICON_NONE,stations[i],d->station==i);
        obs_button(c,t,844,485,102,40,d->still?ICON_PLAY:ICON_PAUSE,d->still?"Animate":"Freeze",d->still);
    } else {
        for (int i=0; i<4; ++i)
            obs_button(c,t,475+118*i,485,111,40,modes[i].icon,modes[i].name,i==v->mode);
    }
}

bool mission_still(const LaunchView *v, const NetworkView *d)
{
    if (d && !d->still && d->selected.direction) return false;
    if (d && d->detail) return true;
    if (!d && v->mode==REPLAY) return v->stopped;
    if (!d && (v->mode==PLAN || v->brief)) return true;
    const MissionGlobe *g=d?&d->globe:&v->globe;
    return (!g->rotate || g->paused) && !g->seeking && !g->spin.coasting && !g->spin.grabbed;
}
