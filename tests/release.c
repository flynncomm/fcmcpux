/* Android release scene with a writable, padded surface. No Android runtime. */
#include "require_assert.h"
#include "preferences.h"
#include "tracking.h"
#include <stdio.h>
#include <stdlib.h>

static Weather weather;
static FcmStage stage;
static void *state;
static FcmFrame frame;
static int shift;

static void draw(int x, int y, bool pressed, float elapsed)
{
    FcmInput input={.seconds=elapsed,.touch={(int16_t)x,(uint16_t)y,pressed}};
    assert(fcm_begin(&stage,frame,input));
    stage.canvas.shift=shift;
    fcm_app.frame(&stage,state,&weather);
    fcm_end(&stage);
    assert(!stage.overflow);
    stage.retained=true;
}

static void tap(int x, int y)
{
    draw(x,y,true,.033f);
    draw(x,y,false,.17f);
}

static void reset(void)
{
    stage=(FcmStage){0};
    memset(state,0,fcm_app.state_size);
}

static void preferences(void)
{
    double p[PREF_COUNT], q[PREF_COUNT];
    reset();
    assert(!observatory_save(&stage,state,p));
    tap(195,505);
    tap(645,505);
    tap(410,505);
    tap(160,430); /* Weather aim: preview only. */
    assert(observatory_save(&stage,state,p));
    assert(p[THEME]==FCM_PHOSPHOR && p[ORBIT_VIEW]==GLOBE && p[HAS_SITE]==0);
    tap(1091,30); /* Cancel */
    assert(observatory_save(&stage,state,q) && !memcmp(p,q,sizeof p));
    tap(410,505);
    tap(160,430);
    tap(1075,430); /* Apply */
    assert(observatory_save(&stage,state,p) && p[HAS_SITE]==1 && p[LATITUDE]!=0 && p[LONGITUDE]!=0);
    tap(357,30);
    tap(916,505);
    assert(observatory_save(&stage,state,p) && p[PAGE]==-1 && p[ZOOM]==1);
    reset();
    for (int i=0; i<PREF_COUNT; ++i) {
        memcpy(q,p,sizeof q);
        q[i]=(double)NAN;
        assert(!observatory_restore(&stage,state,q));
        q[i]=1e20;
        assert(!observatory_restore(&stage,state,q));
    }
    memcpy(q,p,sizeof q);
    q[REFERENCE]=8;
    assert(!observatory_restore(&stage,state,q));
    q[REFERENCE]=0;
    q[PAGE]=1.5;
    assert(!observatory_restore(&stage,state,q));
    assert(stage.theme==0 && !observatory_save(&stage,state,q));
    assert(observatory_restore(&stage,state,p) && !observatory_restore(&stage,state,p));
    draw(0,0,false,2.5f);
    assert(observatory_save(&stage,state,q) && !memcmp(p,q,sizeof p));
    tap(410,505);
    tap(110,430); /* Clear site */
    assert(observatory_save(&stage,state,p));
    assert(p[HAS_SITE]==0 && p[LATITUDE]==0 && p[LONGITUDE]==0);
    reset();
    assert(observatory_restore(&stage,state,p));
    tap(595,30);
    tap(707,505);
    tap(975,30);
    assert(observatory_save(&stage,state,p) && p[PAGE]==1 && p[FLAT]==1 && p[REPLAY_SPEED]==2);
    reset();
    assert(observatory_restore(&stage,state,p));
    draw(0,0,false,2.5f);
    assert(stage.speed==2 && observatory_save(&stage,state,q) && !memcmp(p,q,sizeof p));
    puts("PASS: applied and cleared site, cancelled preview, restored theme, tab, zoom and invalid settings");
}

static void resize_chart(void)
{
    double before[PREF_COUNT], after[PREF_COUNT];
    FcmFrame full=frame;
    draw(0,0,false,1);
    draw(0,0,false,1);
    assert(observatory_save(&stage,state,before) && before[PAGE]==-1);
    /* Keep the backing store to catch accidental frame reuse on resize. */
    frame.width=1170;
    frame.height=540;
    draw(0,0,false,.033f);
    assert(!stage.reused && stage.canvas.frame.width==1170);
    frame=full;
    draw(0,0,false,.033f);
    assert(!stage.reused && stage.canvas.frame.width==2640);
    assert(observatory_save(&stage,state,after) && !memcmp(before,after,sizeof before));
}

static void edges(void)
{
    FcmCanvas c;
    assert(fcm_canvas(&c,frame));
    c.shift=shift;
    fcm_clip(&c,INT32_MIN,INT32_MIN,INT32_MAX,INT32_MAX);
    assert(c.bottom==0);
    fcm_clip(&c,42,12,INT32_MAX,INT32_MAX);
    assert(c.left==raster_x(&c,42) && c.right==frame.width && c.bottom==frame.height);
    /* Two opaque spans must meet at the exact same pixel as the clip. */
    fcm_box(&c,41,12,2,3,0,0xffffff,0xffffff,1);
    fcm_box(&c,43,12,1,3,0,0,0,1);
    uint16_t *row=frame.pixels+c.top*frame.stride;
    assert(row[c.left-1]==0xa5a5 && row[c.left]==0xffff);
    assert(row[raster_x(&c,43)-1]==0xffff && row[raster_x(&c,43)]==0);
    assert(row[raster_x(&c,44)]==0xa5a5);
}

static void display(int width, int height, int offset)
{
    assert(view_size(width,height));
    reset();
    size_t stride=width+7, count=stride*height;
    uint16_t *pixels=malloc(count*sizeof *pixels);
    assert(pixels);
    memset(pixels,0xa5,count*sizeof *pixels);
    frame=(FcmFrame){pixels,count,stride,(uint16_t)width,(uint16_t)height,false};
    shift=offset;
    edges();
    draw(0,0,false,.3f); /* Opening */
    for (int y=0; y<height; ++y) {
        assert(pixels[y*stride]!=0xa5a5 && pixels[y*stride+width-1]!=0xa5a5);
    }
    draw(0,0,false,1.4f); /* Ground track / spatial filter */
    tap(645,505);
    tap(357,30);
    if (width==2640) {
        double chart[PREF_COUNT];
        draw(-56,270,true,.03f);
        draw(-24,270,true,.03f);
        draw(-24,270,false,.03f);
        assert(observatory_save(&stage,state,chart) && chart[PANNED]==1 && chart[RA]!=48);
        resize_chart();
    }
    tap(840,30);
    tap(595,30);
    tap(707,505); /* Physical spectrogram rows */
    tap(472,30);
    tap(530,505);
    double p[PREF_COUNT];
    assert(observatory_save(&stage,state,p) && p[FLAT]==1 && p[ORBIT_VIEW]==TRACK);
    if (width==2400) preferences();
    for (int y=0; y<height; ++y)
        for (size_t x=width; x<stride; ++x) assert(pixels[y*stride+x]==0xa5a5);
    free(pixels);
}

int main(void)
{
    assert(!view_size(3841,1440) && !view_size(2400,0) && !view_size(1050,540));
    assert(!view_size(INT32_MAX,1080) && !view_size(3840,1441));
    state=calloc(1,fcm_app.state_size);
    assert(state);
    weather.now=weather.at[SPECTRUM]=29972000;
    Spectrum *r=&weather.spectra[0];
    r->start_ms=(weather.now-15)*60000ULL+500;
    r->bins=RADIO_BINS;
    r->count=RADIO_CHANNELS;
    r->strongest=-1;
    for (int j=0; j<r->count; ++j) r->channels[j].khz=45000+125*j;
    display(1170,540,-20);
    display(1600,720,25);
    display(2340,1080,40);
    display(2400,1080,37);
    display(2520,1080,0);
    display(2640,1080,0);
    display(2856,1280,0);
    display(2811,1253,-46);
    display(3840,1440,53);
    free(state);
    puts("PASS: adaptive RGB565, padded stride, focus, globe, sky, spectrogram and map across nine surfaces");
    return 0;
}
