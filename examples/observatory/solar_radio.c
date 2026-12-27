/* Solar radio replay. The waterfall and spectrogram share one set of
 * measured peaks. Only the display gain and perspective change their height. */
#include "solar_radio.h"
#include <stdio.h>
#include <time.h>

enum { X=434, W=692, Y=111, H=250, ROWS=50, DIAL_X=206, DIAL_Y=239 };
static const char *const controls[]={"Recent","Burst 2024","3D","2D","Peak","X-rays"};
static const int edge[]={357,470,616,682,748,837,953};

static float unit(float x) { return fminf(1,fmaxf(0,x)); }

static void label(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *text)
{
    fcm_label(c,x,y,size,fmaxf(1.35f,size*.116f),1,ink,text);
}

static void center(FcmCanvas *c, float x, float y, int size, uint32_t ink, const char *text)
{
    label(c,x-fcm_text_width(text,size,1)/2,y,size,ink,text);
}

static void button(FcmCanvas *c, const FcmTheme *t, int x, int y, int width,
                   const char *text, bool active)
{
    uint32_t fill=active?t->accent:t->panel;
    fcm_box(c,x,y,width,40,7,fill,fill,1);
    center(c,x+width*.5f,y+14,11,active?t->background:t->text,text);
}

static void stamp(char out[32], uint64_t ms, bool date)
{
    time_t utc=(time_t)(ms/1000);
    struct tm *tm=gmtime(&utc);
    if (tm) strftime(out,32,date?"%Y-%m-%d   %H:%M:%S UTC":"%H:%M:%S",tm);
    else strcpy(out,"--:--:--");
}

static bool press(FcmStage *s, int i)
{
    return (fcm_region(s,controls[i],edge[i],479,edge[i+1]-edge[i]-5,52)&FCM_PRESS)!=0;
}

/* Only offer the comparison when the selected peak and GOES have a common
 * UTC minute. The archived example never links to today's X-rays. */
static bool overlap(const Weather *w, unsigned at)
{
    return at && weather_available(w,XRAY) && at<=w->at[XRAY] && w->at[XRAY]-at<HISTORY &&
           w->flux[HISTORY-1-(w->at[XRAY]-at)];
}

bool radio_compare(FcmStage *s, const SolarRadio *v, const Weather *w)
{
    return weather_available(w,SPECTRUM) && overlap(w,v->compare) && press(s,5);
}

bool radio_reuse_contact(FcmStage *s)
{
    return fcm_reuse_contact(s,"Waterfall") || fcm_reuse_contact(s,"Spectrogram") ||
           fcm_reuse_contact(s,"Radio time") || fcm_reuse_contact(s,"Frequency") ||
           fcm_reuse_contact(s,"Gain");
}

static void gain(FcmStage *s, SolarRadio *v)
{
    int hit=fcm_region(s,"Gain",51,151,318,166);
    if (hit&FCM_HIT) {
        float x=(float)s->input.touch.x-DIAL_X, y=(float)s->input.touch.y-DIAL_Y;
        if (x*x+y*y>35*35) {
            float angle=atan2f(y,x);
            if (angle<1.57f) angle+=6.2831853f;
            v->target=.25f+1.75f*unit((angle-2.36f)/4.705f);
        } else if (!(hit&FCM_PRESS)) {
            float dy=(float)s->previous.y-s->input.touch.y;
            v->target=fmaxf(.25f,fminf(2,v->target+dy*.012f));
        }
    }
}

static float frequency(const Spectrum *r, int j)
{
    unsigned low=r->channels[0].khz;
    return (float)(r->channels[j].khz-low)/(r->channels[r->count-1].khz-low);
}

static int nearest(const Spectrum *r, float x)
{
    int j=0;
    while (j+1<r->count && x>(frequency(r,j)+frequency(r,j+1))*.5f) ++j;
    return j;
}

/* The plot and overview both fill [X+W*i/bins, X+W*(i+1)/bins). */
static int bin_at(const Spectrum *r, int x)
{
    if (x<=X) return 0;
    if (x>=X+W) return r->bins-1;
    return ((x-X+1)*r->bins-1)/W;
}

static void select_peak(SolarRadio *v, const Spectrum *r)
{
    int at=r->strongest;
    if (at<0) {
        v->cursor=ROWS-1;
        v->channel=r->count/2;
        return;
    }
    v->cursor=at;
    int best=-256;
    for (int j=0; j<r->count; ++j) {
        const RadioChannel *q=&r->channels[j];
        int excess=q->peak[at]-q->median;
        if (q->peak[at] && excess>best) { best=excess; v->channel=j; }
    }
}

static void inspect(FcmStage *s, SolarRadio *v, const Spectrum *r)
{
    float x=s->input.touch.x, y=s->input.touch.y;
    if ((fcm_region(s,"Lower MHz",51,367,55,40)&FCM_PRESS) && v->channel>0) --v->channel;
    if ((fcm_region(s,"Higher MHz",307,367,55,40)&FCM_PRESS) && v->channel+1<r->count) ++v->channel;
    if (fcm_region(s,"Frequency",51,407,319,45)&FCM_HIT)
        v->channel=nearest(r,unit((x-62)/289));
    if (fcm_region(s,v->flat?"Spectrogram":"Waterfall",389,103,765,290)&FCM_HIT) {
        if (v->flat) {
            v->cursor=bin_at(r,s->input.touch.x);
            v->channel=nearest(r,unit(1-(y-Y)/H));
            s->paused=true;
        } else {
            v->channel=nearest(r,unit((x-X)/W));
            v->target=.25f+1.75f*unit(1-(y-Y)/H);
        }
    }
    if (fcm_region(s,"Radio time",394,394,758,72)&FCM_HIT) {
        v->cursor=bin_at(r,s->input.touch.x);
        s->paused=true;
    }
    if (r->strongest>=0 && press(s,4)) {
        select_peak(v,r);
        s->paused=true;
    }
}

static void panel(FcmStage *s, const SolarRadio *v, const Spectrum *r, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    char buf[64];
    fcm_box(c,44,72,325,77,10,t->panel,t->panel,1);
    snprintf(buf,sizeof buf,"E-CALLISTO  /  %s",r?r->receiver:"FHNW");
    label(c,60,86,fcm_text_width(buf,10,1)>294?9:10,t->accent,buf);
    label(c,60,111,21,t->text,"SOLAR RADIO");
    float value=v->gain.value;
    fcm_gauge(c,DIAL_X,DIAL_Y,61*fmaxf(.82f,fminf(1.04f,s->scale)),(value-.25f)/1.75f,t);
    snprintf(buf,sizeof buf,"%.2fX",(double)value);
    center(c,DIAL_X,221,22,t->text,buf);
    center(c,DIAL_X,256,10,t->muted,"GAIN");
    if (!r) return;
    const RadioChannel *q=&r->channels[v->channel];
    int peak=q->peak[(int)v->cursor];
    static const char *const names[]={"3 S PEAK","MEDIAN","CHANGE"};
    for (int i=0; i<3; ++i) {
        int x=95+111*i;
        center(c,x,322,10,t->muted,names[i]);
        if (!peak && i!=1) strcpy(buf,i==0?"GAP":"--");
        else snprintf(buf,sizeof buf,i==2?"%+d":"%d",i==2?peak-q->median:i?q->median:peak);
        center(c,x,343,19,i==2?t->highlight:i?t->text:t->accent,buf);
    }
    snprintf(buf,sizeof buf,"%.3f MHZ",q->khz/1000.0);
    center(c,DIAL_X,379,15,t->text,buf);
    fcm_box(c,58,372,41,30,6,t->panel,t->panel,1);
    fcm_box(c,314,372,41,30,6,t->panel,t->panel,1);
    center(c,78,381,12,v->channel>0?t->accent:t->muted,"<");
    center(c,334,381,12,v->channel+1<r->count?t->accent:t->muted,">");
    float x=62+289*frequency(r,v->channel);
    fcm_line(c,62,424,351,424,4,t->panel,1);
    fcm_line(c,62,424,x,424,4,t->accent,1);
    fcm_circle(c,x,424,7,14,t->accent,1);
    center(c,DIAL_X,448,10,t->muted,"UNCALIBRATED RECEIVER COUNTS");
}

static uint32_t color(const FcmTheme *t, float u, bool flat)
{
    uint32_t ink=u<.55f ? fcm_mix(t->secondary,t->accent,u/.55f) :
                          fcm_mix(t->accent,t->highlight,(u-.55f)/.45f);
    return flat ? fcm_mix(t->background,ink,fminf(1,.12f+u*2)) : ink;
}

static void axis(FcmCanvas *c, const Spectrum *r, const FcmTheme *t)
{
    char text[32];
    double low=r->channels[0].khz/1000.0, high=r->channels[r->count-1].khz/1000.0;
    for (int i=0; i<=4; ++i) {
        snprintf(text,sizeof text,"%.1f",low+(high-low)*i*.25);
        center(c,X+W*i/4,375,10,t->muted,text);
    }
    label(c,X+W/2+41,375,10,t->accent,"MHZ");
}

static void waterfall(FcmCanvas *c, const SolarRadio *v, const Spectrum *r, const FcmTheme *t, float scale)
{
    float u[RADIO_CHANNELS];
    for (int j=0; j<r->count; ++j) u[j]=frequency(r,j);
    int front=(int)v->cursor;
    float phase=(float)(v->cursor-front);
    float cursor=X+W*u[v->channel], mark=0;
    label(c,397,135,10,t->muted,"OLDER AT BACK");
    label(c,397,157,10,t->accent,"3 S PER ROW");
    for (int i=front-ROWS+1; i<=front; ++i) {
        if (i<0) continue; /* no wraparound across the recording boundary */
        float z=1-(front-i+phase)/ROWS;
        float l=X+165*(1-z), width=W-210*(1-z), base=Y+71+z*(H-71);
        float px=0, py=0;
        bool previous=false;
        for (int j=0; j<r->count; ++j) {
            const RadioChannel *q=&r->channels[j];
            if (!q->peak[i]) { previous=false; continue; }
            float strength=unit((q->peak[i]-q->median)*scale);
            float y=base-strength*(65+50*z), x=l+u[j]*width;
            uint32_t ink=color(t,strength,false);
            if (i==front && j==v->channel) { cursor=x; mark=y; }
            /* Leave wide holes in an irregular frequency programme blank. */
            if (previous && u[j]-u[j-1]<=3.f/(r->count-1)) {
                fcm_box(c,(int)x-2,(int)y+1,4,(int)(base-y)+1,0,t->background,t->background,.72f);
                fcm_line(c,px,py,x,y,i==front?2:1.15f,ink,.42f+.58f*z);
            } else fcm_dot(c,(int)x,(int)y,ink,1);
            px=x;
            py=y;
            previous=true;
        }
    }
    fcm_line(c,cursor,Y+H+4,cursor,mark>0?mark:Y+H-10,1.5f,t->text,.9f);
    if (mark>0) {
        fcm_circle(c,cursor,mark,8,16,t->highlight,.28f);
        fcm_circle(c,cursor,mark,4,8,t->text,1);
    }
    axis(c,r,t);
}

/* Project onto physical rows so the 2x renderer resolves closer channels.
 * Cap strips at three nominal spacings and preserve peaks from any channels
 * narrower than a pixel. The numerical readout always uses one channel. */
static void spectrogram(FcmCanvas *c, const SolarRadio *v, const Spectrum *r, const FcmTheme *t, float scale)
{
    int left=raster_x(c,X), bottom=raster_y(c,Y+H), height=bottom-raster_y(c,Y);
    uint16_t palette[256]={fcm_rgb565(t->background)};
    for (int i=0; i<255; ++i) {
        float strength=unit(i*scale);
        palette[i+1]=fcm_rgb565(color(t,strength,true));
    }
    int first[H*MAX_SCALE]={0}, past[H*MAX_SCALE]={0};
    for (int j=0; j<r->count; ++j) {
        float f=frequency(r,j), span=1.5f/(r->count-1);
        float hi=j+1==r->count ? 1 : fminf(f+span,(f+frequency(r,j+1))*.5f);
        float lo=j==0 ? 0 : fmaxf(f-span,(f+frequency(r,j-1))*.5f);
        int start=(int)roundf(lo*height), end=(int)roundf(hi*height);
        if (start==end) {
            start=(int)fminf(height-1,f*height);
            end=start+1;
        }
        for (int k=start; k<end; ++k) {
            if (!past[k]) first[k]=j;
            past[k]=j+1;
        }
    }
    /* Observatory owns an unrotated RGB565 view. Expand each time strip
     * once and copy it when adjacent rows cover the same frequency band. */
    int edge_x[RADIO_BINS+1];
    for (int i=0; i<=r->bins; ++i) edge_x[i]=raster_x(c,X+W*i/r->bins)-left;
    for (int k=height-1; k>=0; --k) {
        uint16_t *row=c->frame.pixels+(bottom-1-k)*c->frame.stride+left;
        if (k+1<height && first[k]==first[k+1] && past[k]==past[k+1]) {
            memcpy(row,row-c->frame.stride,edge_x[r->bins]*sizeof *row);
            continue;
        }
        for (int i=0; i<r->bins; ++i) {
            int level=0; /* Index zero is a gap, index one is the baseline. */
            for (int j=first[k]; j<past[k]; ++j) {
                const RadioChannel *q=&r->channels[j];
                if (!q->peak[i]) continue;
                int rise=q->peak[i]-q->median;
                if (!level || rise>=level) level=rise>0?rise+1:1;
            }
            for (int x=edge_x[i]; x<edge_x[i+1]; ++x) row[x]=palette[level];
        }
    }
    float x=X+W*((int)v->cursor+.5f)/r->bins, y=Y+H-H*frequency(r,v->channel);
    fcm_line(c,X,y,X+W,y,1,t->text,.65f);
    fcm_line(c,x,Y,x,Y+H,1,t->text,.65f);
    fcm_circle(c,x,y,6,1.7f,t->highlight,1);
    char buf[32];
    for (int i=0; i<=4; ++i) {
        unsigned lo=r->channels[0].khz, hi=r->channels[r->count-1].khz;
        snprintf(buf,sizeof buf,"%.1f",(lo+(hi-lo)*i*.25)/1000);
        label(c,425-fcm_text_width(buf,9,1),Y+H-5-H*i/4,9,t->muted,buf);
    }
    label(c,393,376,10,t->accent,"MHZ");
    center(c,X+W/2,375,10,t->muted,"UTC / DRAG TO READ TIME AND FREQUENCY");
}

static void timeline(FcmCanvas *c, const SolarRadio *v, const Spectrum *r, const FcmTheme *t)
{
    fcm_box(c,X,400,W,39,4,t->panel,t->panel,1);
    float high=r->strongest<0?1:fmaxf(1,r->activity[r->strongest]);
    for (int i=0; i<r->bins; ++i) {
        if (r->activity[i]<0) continue;
        int x=X+W*i/r->bins, height=1+(int)(34*r->activity[i]/high);
        fcm_box(c,x,438-height,X+W*(i+1)/r->bins-x,height,0,t->accent,t->secondary,.84f);
    }
    if (v->archive) {
        /* e-CALLISTO burst list: 10:50–10:53 UTC, file starts at 10:45. */
        fcm_line(c,X+W*100/r->bins,400,X+W*160/r->bins,400,2,t->highlight,1);
    }
    float x=X+W*((int)v->cursor+.5f)/r->bins;
    fcm_line(c,x,398,x,440,2,t->highlight,1);
    fcm_circle(c,x,398,4,8,t->highlight,1);
    char text[32];
    stamp(text,r->start_ms,false);
    label(c,X,448,10,t->muted,text);
    stamp(text,r->start_ms+r->bins*3000u,false);
    label(c,X+W-fcm_text_width(text,10,1),448,10,t->muted,text);
    center(c,X+W/2,448,10,t->muted,"MEAN EXCESS / DRAG TO SEEK");
}

static void plot(FcmStage *s, SolarRadio *v, const Spectrum *r, const Weather *w, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    int i=(int)v->cursor;
    const RadioChannel *q=&r->channels[v->channel];
    uint64_t ms=r->start_ms+i*3000u+q->offset[i]*250u;
    char text[48];
    stamp(text,ms,true);
    label(c,392,84,12,t->text,text);
    if (v->archive) strcpy(text,"ARCHIVE / BIRR");
    else {
        const char *state=weather_status(w,SPECTRUM);
        snprintf(text,sizeof text,"%s %u MIN AGO",state?state:"END",weather_age(w,SPECTRUM));
        if (q->peak[i] && overlap(w,(unsigned)(ms/60000))) v->compare=(unsigned)(ms/60000);
    }
    label(c,677,85,10,t->highlight,text);
    float scale=v->gain.value/(v->archive?80.f:24.f);
    label(c,849,85,10,t->muted,"EXCESS COUNTS");
    label(c,977,85,10,t->text,"0");
    for (int j=0; j<93; ++j) {
        uint32_t ink=color(t,j/92.f,v->flat);
        fcm_box(c,994+j,86,1,8,0,ink,ink,1);
    }
    snprintf(text,sizeof text,"+%.0f",1.0/(double)scale);
    label(c,1096,85,10,t->text,text);
    fcm_profile(s,"Solar radio spectrum");
    if (v->flat) spectrogram(c,v,r,t,scale);
    else waterfall(c,v,r,t,scale);
    fcm_profile(s,"Radio overview");
    timeline(c,v,r,t);
}

void radio_view(FcmStage *s, SolarRadio *v, Weather *w, const FcmTheme *t)
{
    FcmCanvas *c=&s->canvas;
    if (press(s,0) || press(s,1)) {
        v->archive=s->input.touch.x>=edge[1];
        v->start_ms=0;
        s->paused=false;
    }
    if (press(s,2)) v->flat=false;
    if (press(s,3)) v->flat=true;
    int kind=v->archive?BURST:SPECTRUM;
    const Spectrum *r=&w->spectra[kind-SPECTRUM];
    bool loaded=weather_available(w,kind);
    bool play=fcm_region(s,"Run",1034,5,120,53)&FCM_PRESS;
    if (play) s->paused=!s->paused;
    if (fcm_region(s,"Time scale",916,5,116,53)&FCM_PRESS)
        s->speed=s->speed==1?2:s->speed==2?4:1;
    gain(s,v);
    v->compare=0;
    if (loaded) {
        if (v->start_ms!=r->start_ms) {
            v->start_ms=r->start_ms;
            select_peak(v,r);
        } else {
            if (v->channel>=r->count) v->channel=r->count-1;
            if (v->cursor>=r->bins) v->cursor=0;
            if (!s->paused && !play) v->cursor=fmod(v->cursor+(double)s->elapsed*(double)s->speed*5,r->bins);
        }
        inspect(s,v,r);
    }
    fcm_spring(&v->gain,v->target,22,s->input.seconds);
    if (fabsf(v->gain.value-v->target)<.00001f) v->gain=(FcmSpring){v->target,0};
    v->has_peak=loaded && r->strongest>=0;
    v->moving=(loaded && !s->paused) || v->gain.value!=v->target;
    v->speed=s->speed;
    v->paused=s->paused;
    w->request=loaded && s->paused ? 0 : 1u<<kind;
    if (!v->archive) w->request|=1u<<XRAY;
    char speed[32];
    snprintf(speed,sizeof speed,"REPLAY %.0fX",15*(double)s->speed);
    fcm_box(c,917,11,113,40,7,t->panel,t->panel,1);
    center(c,974,26,10,t->accent,speed);
    button(c,t,1041,11,108,s->paused?"Play":"Hold",s->paused);
    panel(s,v,loaded?r:NULL,t);
    if (loaded) plot(s,v,r,w,t);
    else {
        const char *state=weather_status(w,kind);
        center(c,774,216,19,t->highlight,w->now?state:"NO UTC CLOCK");
        center(c,774,259,12,t->text,v->archive?"BIRR / 2024-05-18 / TYPE III":"RECENT SOLAR RADIO SPECTRUM");
        center(c,774,294,11,t->muted,w->at[kind] ? "LAST RECORDING STARTED AT" :
               w->failed&(1u<<kind) ? "NO USABLE FILE / CHECK CONNECTION" : "FETCHING E-CALLISTO OBSERVATIONS");
        if (!v->archive && w->at[kind]) {
            char text[32];
            stamp(text,r->start_ms,true);
            center(c,774,331,11,t->muted,text);
        }
    }
}

void radio_footer(FcmCanvas *c, const SolarRadio *v, const FcmTheme *t)
{
    for (int i=0; i<4; ++i)
        button(c,t,edge[i],485,edge[i+1]-edge[i]-7,controls[i],i==(int)v->archive || i==2+v->flat);
    if (v->has_peak) button(c,t,edge[4],485,82,controls[4],false);
    if (v->compare) button(c,t,edge[5],485,109,controls[5],false);
    else if (v->archive) {
        fcm_line(c,849,505,863,505,2,t->highlight,1);
        center(c,906,500,10,t->muted,"TYPE III");
    } else if (v->has_peak) center(c,891,500,10,t->muted,"NO MATCH");
}
