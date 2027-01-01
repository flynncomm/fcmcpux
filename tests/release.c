/* Android release scene with a writable, padded surface. No Android runtime. */
#include "require_assert.h"
#include "preferences.h"
#include "state.h"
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

static int compare_id(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a,*(const char *const *)b);
}

static void catalog_ids(void)
{
    const char **ids=malloc((size_t)sky_count*sizeof *ids);
    assert(ids);
    for (int i=0; i<sky_count; ++i) {
        ids[i]=sky_id(&sky_objects[i]);
        assert(ids[i][0] && strlen(ids[i])<=ID_BYTES);
        for (const char *c=ids[i]; *c; ++c) assert(*c>=32 && *c<=126);
    }
    qsort(ids,(size_t)sky_count,sizeof *ids,compare_id);
    for (int i=1; i<sky_count; ++i) assert(strcmp(ids[i-1],ids[i]));
    free(ids);
    printf("PASS: %d distinct printable Sky IDs fit the preference record\n",sky_count);
}

static void preferences(void)
{
    catalog_ids();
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
    assert(p[PREF_SCHEMA]==2 && PREF_V1_COUNT==25 && PREF_COUNT==48);
    /* The old releases saved row zero for NGC224. The current catalog can
     * have any order. A panned chart cannot infer the ID from its center. */
    double legacy[PREF_COUNT]={0};
    memcpy(legacy,p,PREF_V1_COUNT*sizeof *p);
    legacy[OBJECT]=0;
    legacy[PREF_SCHEMA]=1;
    legacy[PANNED]=1;
    legacy[RA]=123;
    legacy[DEC]=-30;
    reset();
    assert(observatory_restore(&stage,state,legacy));
    Observatory *scene=state;
    assert(!strcmp(sky_id(&sky_objects[scene->chart.selected]),"NGC224"));
    assert(observatory_save(&stage,state,q) && q[PREF_SCHEMA]==2 && q[OBJECT]==6);
    assert(q[LATITUDE]==p[LATITUDE] && q[LONGITUDE]==p[LONGITUDE] && q[RA]==123 && q[DEC]==-30);
    for (int i=0; i<6; ++i) assert(q[OBJECT_ID+i]=="NGC224"[i]);
    reset();
    assert(observatory_restore(&stage,state,q));
    assert(!strcmp(sky_id(&sky_objects[scene->chart.selected]),"NGC224"));
    reset();
    legacy[OBJECT]=22845;
    assert(observatory_restore(&stage,state,legacy));
    assert(!strcmp(sky_id(&sky_objects[scene->chart.selected]),"NGC997 NED01"));
    reset();
    legacy[OBJECT]=22846;
    assert(!observatory_restore(&stage,state,legacy));
    q[OBJECT_ID+6]=1;
    assert(!observatory_restore(&stage,state,q));
    q[OBJECT_ID+6]=0;
    q[OBJECT_ID]=0;
    assert(!observatory_restore(&stage,state,q));
    q[OBJECT_ID]='?';
    assert(observatory_restore(&stage,state,q));
    assert(scene->chart.selected==0 && scene->site.active && scene->site.lat==p[LATITUDE]);
    puts("PASS: schema 1 Sky migration, stable ID, separate pointing and missing object fallback");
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

static void location_swipe(void)
{
    Observatory *scene=state;
    double p[PREF_COUNT];
    tap(410,505);
    assert(scene->editor.open);
    Site boston=place_zip("02108");
    site_fill(&scene->editor,boston,SITE_CLOSE,"ZIP 02108","");
    /* Swipe from Logan Airport between frames. Only Apply may save the pan. */
    draw(622,230,true,.033f);
    draw(682,230,false,.033f);
    assert(!strcmp(scene->editor.label,"MAP AIM"));
    assert(observatory_save(&stage,state,p) && !p[HAS_SITE]);
    tap(1075,430);
    Site expected=place_pick(boston,10,-60./151,0);
    assert(observatory_save(&stage,state,p) && p[HAS_SITE]);
    assert(fabs(p[LATITUDE]-expected.lat)<=.0000005 && fabs(p[LONGITUDE]-expected.lon)<=.0000005);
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
    SolarRadio *signal=&((Observatory *)state)->signal;
    draw(434,361,true,.033f);
    assert(signal->cursor==0 && signal->channel==0);
    draw(1125,111,false,.033f);
    assert(signal->cursor==RADIO_BINS-1 && signal->channel==RADIO_CHANNELS-1);
    tap(472,30);
    tap(530,505);
    double p[PREF_COUNT];
    assert(observatory_save(&stage,state,p) && p[FLAT]==1 && p[ORBIT_VIEW]==TRACK);
    location_swipe();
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
    puts("PASS: adaptive RGB565, padded stride, focus, globe, sky, spectrogram and map swipes across nine surfaces");
    return 0;
}
