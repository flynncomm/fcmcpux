#include "tiles.h"
#include "weather.h"
#include "observer.h"
#include "gazetteer.h"
#include "scope.h"
#include "solar_radio.h"
#include "missions.h"
#include "motion.h"
#include "controls.h"
#ifdef FCM_GLOBE_VULKAN
#include "android/globe.h"
#endif
#include "require_assert.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void paint(FcmCanvas *c)
{
    fcm_clip(c,-3,4,82,43);
    fcm_box(c,-3,2,80,43,8,0x040911,0x999de7,1);
    fcm_box(c,1,11,55,39,20,0xafff00,0x993399,.41f);
    fcm_line(c,-100,-20,98,52,3.8f,0xff5555,.73f);
    fcm_line(c,19,100,40,-28,1,0xaa44cc,.55f);
    fcm_circle(c,40,31,24,2,0x48efdf,.7f);
    fcm_arc(c,33,16,12,1.45f,-4.7f,2,0xffffff,.8f);
    fcm_label(c,4,8,10,1.5f,1,0xf7e2c3,"A1 / 10%");
    const float trace[] = {0,.1f,NAN,-3,5,.8f};
    fcm_scope(c,-2,0,80,56,trace,6,0x70ff70,.65f);
    assert(c->left == 0 && c->right == 79*RASTER_SCALE &&
           c->top == 4*RASTER_SCALE && c->bottom == 47*RASTER_SCALE);
}

static void geometry(void)
{
    enum { W=81*RASTER_SCALE, H=53*RASTER_SCALE, S=W+9 };
    uint16_t a[H*S], b[W*S];
    for (size_t i=0; i<H*S; ++i) a[i] = 0xf81f;
    for (size_t i=0; i<W*S; ++i) b[i] = 0xf81f;
    FcmFrame fa = {a,(H-1)*S+W,S,W,H,false}, fb = {b,(W-1)*S+H,S,W,H,true};
    FcmCanvas c;
    assert(!fcm_canvas(NULL,fa) && !fcm_canvas(&c,(FcmFrame){0}));
    assert(!fcm_canvas(&c,(FcmFrame){a,1,0,1,1,false}));
    assert(!fcm_canvas(&c,(FcmFrame){a,1,SIZE_MAX,1,2,false}));
    --fa.capacity;
    assert(!fcm_canvas(&c,fa));
    ++fa.capacity;
    assert(fcm_canvas(&c,fa));
    paint(&c);
    assert(fcm_canvas(&c,fb));
    paint(&c);
    int changed = 0;
    for (int y=0; y<H; ++y) {
        for (int x=0; x<W; ++x) {
            assert(a[y*S+x] == b[x*S+H-1-y]);
            if (a[y*S+x] != 0xf81f) {
                assert(y>=4*RASTER_SCALE && y<47*RASTER_SCALE && x<79*RASTER_SCALE);
                ++changed;
            }
        }
        for (int x=W; x<S; ++x) assert(a[y*S+x] == 0xf81f);
    }
    for (int x=0; x<W; ++x)
        for (int i=H; i<S; ++i) assert(b[x*S+i] == 0xf81f);
    assert(changed>3000*RASTER_SCALE*RASTER_SCALE);
    assert(fcm_canvas(&c,fa));
    fcm_clip(&c,INT_MIN,INT_MIN,INT_MAX,INT_MAX);
    assert(c.right==0 && c.bottom==0);
    fcm_clip(&c,0,0,INT_MAX,INT_MAX);
    fcm_box(&c,INT_MIN,0,INT_MAX,INT_MAX,INT_MAX,0,0,1);
    fcm_box(&c,INT_MAX,INT_MAX,2,2,1,0,0,1);
    fcm_line(&c,NAN,0,1,1,1,1,1);
    fcm_line(&c,0,INFINITY,1,1,1,1,1);
    fcm_arc(&c,0,0,1,1,INFINITY,1,1,1);
    fcm_circle(&c,0,0,INFINITY,3,0,1);
    assert(a[0]==0xf81f);
    fcm_dot(&c,0,0,0,1);
    fcm_dot(&c,0,0,0xffffff,.5f);
    assert(a[0]==0x8410);
    fcm_dot(&c,0,0,0,NAN);
    assert(a[0]==0x8410);
    assert(fcm_mix(0xff0000,0x00ffff,.5f)==0x808080);
    assert(fcm_mix(1,2,-1)==1 && fcm_mix(1,2,3)==2);
    assert(fcm_rgb565(0xc0ffff)==0xc7ff);
    fcm_box(&c,0,0,2,3,0,0,0xffffff,1);
    assert(!a[0] && a[(3*RASTER_SCALE-1)*S]==0xffff);
    if (RASTER_SCALE==1) assert(a[S]==0x8410);
    else for (int y=1; y<6; ++y) assert(a[(y-1)*S]<a[y*S]);
    assert(fcm_text_width("AB",10,1)==15 && fcm_text_width("",10,1)==0);
    for (int i=1; i<256; ++i) {
        char glyph[2] = {(char)i,0};
        fcm_label(&c,5,5,27,1.2f,1,0xffffff,glyph);
    }
    FcmSpring one = {0}, many = {0};
    fcm_spring(&one,1,8,1);
    for (int i=0; i<60; ++i) fcm_spring(&many,1,8,1.f/60);
    assert(fabsf(one.value-many.value) < .00001f && one.value < 1);
    assert(fcm_spring(&many,0,10,10)==0 && many.velocity==0);
    assert(fcm_theme(UINT_MAX)==fcm_theme(FCM_TRON));
}

static uint64_t tick(void)
{
    static uint64_t clock;
    return ++clock;
}

static uint32_t random_word(void)
{
    static uint32_t seed = 7;
    return seed = seed * 1664525u + 1013904223u;
}

/* The rotated canvas uses the general pixel path. Compare it with the
 * contiguous span, wide stroke and reflected ring paths on textured pixels. */
static void raster_paths(void)
{
    enum { N=127*RASTER_SCALE, S=N+6 };
    uint16_t plain[N*S], rotated[N*S];
    FcmCanvas c[2];
    assert(fcm_canvas(c,(FcmFrame){plain,N*S,S,N,N,false}));
    assert(fcm_canvas(c+1,(FcmFrame){rotated,N*S,S,N,N,true}));
    for (int y=0; y<N; ++y)
        for (int x=0; x<N; ++x)
            plain[y*S+x]=rotated[x*S+N-1-y]=(uint16_t)(random_word()>>16);
    for (int i=0; i<2; ++i) {
        FcmCanvas *p=&c[i];
        fcm_circle(p,63,59,57,2,0x08beea,.34f);
        fcm_clip(p,3,9,117,111);
        fcm_circle(p,61,60,42,2,0xec9a27,.09f);
        fcm_line(p,4,92,49,76,38,0x50ffff,.028f);
        fcm_line(p,88.25f,53,79,102.5f,19,0x20ffff,.05f);
        fcm_line(p,85,8,85,8,24,0xff8888,.65f);
        fcm_box(p,42,11,4,96,0,0x030b18,0x030b18,.7f);
        fcm_box(p,-3,40,54,22,5,0xe83629,0xe83629,.4f);
        fcm_box(p,101,0,22,96,0,0x455123,0x236457,1);
    }
    assert(c[0].calls==8 && c[1].calls==8);
    for (int y=0; y<N; ++y)
        for (int x=0; x<N; ++x)
            assert(plain[y*S+x]==rotated[x*S+N-1-y]);
}

static void clipping_stress(void)
{
    enum { W=29, H=21 };
    uint16_t pixels[W*H];
    FcmCanvas c;
    assert(fcm_canvas(&c,(FcmFrame){pixels,W*H,W,W,H,false}));
    const int bounds[] = {INT_MIN,INT_MAX,0,-1,1,-2147483634,32,400};
    const float special[] = {INFINITY,NAN,1e-32f,1.03e6f,-1.03e6f,-1e30f,0,16.5f};
    for (int i=0; i<30000; ++i) {
        memset(pixels,0,sizeof pixels);
        int box[5];
        float point[6];
        for (int j=0; j<5; ++j)
            box[j] = random_word()%3 ? (int)(random_word()%81)-31 : bounds[random_word()>>29];
        for (int j=0; j<6; ++j)
            point[j] = random_word()>>30 ? (float)(random_word()%512)/6-34 : special[random_word()>>29];
        fcm_clip(&c,(int)(random_word()%14),(int)(random_word()%11),
                 (int)(random_word()%25),(int)(random_word()%17));
        fcm_box(&c,box[0],box[1],box[2],box[3],box[4],0xff00ff,0x39ffff,.6f);
        fcm_circle(&c,point[0],point[1],point[2],point[3],0x7ef200,.3f);
        fcm_line(&c,point[0],point[1],point[2],point[3],point[4],0xffffff,.7f);
        if (i%100==1)
            fcm_arc(&c,point[0],point[1],point[2],point[3],point[4],point[5],0x00ff55,.7f);
        for (int j=0; j<W*H; ++j)
            if (pixels[j]) assert(j%W>=c.left && j%W<c.right && j/W>=c.top && j/W<c.bottom);
    }
}

static void events(void)
{
    uint16_t pixels[100] = {0};
    FcmStage s = {.clock_ns=tick};
    FcmFrame f = {pixels,100,10,10,10,false};
    FcmInput input = {.touch={1,2,true},.seconds=3};
    assert(fcm_begin(&s,f,input) && s.input.seconds==.1f && s.scale==1);
    assert(fcm_region(&s,"A",1,2,4,4)==(FCM_HIT|FCM_PRESS));
    fcm_dot(&s.canvas,0,0,1,1);
    assert(!fcm_region(&s,"B",1,2,4,4));
    fcm_end(&s);
    assert(s.regions[0].calls==1 && s.regions[0].ns==1 && s.regions[1].calls==0);
    input.touch.x=9;
    assert(fcm_begin(&s,f,input));
    assert(!fcm_region(&s,"B",7,2,3,4));
    assert(fcm_region(&s,"A",1,2,4,4)==FCM_HIT);
    fcm_end(&s);
    input.touch.pressed=false;
    assert(fcm_begin(&s,f,input));
    assert(fcm_region(&s,"A",1,2,4,4)==FCM_RELEASE);
    fcm_end(&s);
    s.inspecting=true;
    input.touch.pressed=true;
    assert(fcm_begin(&s,f,input));
    assert(!fcm_button(&s,"B",7,2,3,4));
    fcm_end(&s);
    assert(s.selected==1 && s.regions[0].line>0 && strstr(s.regions[0].file,"canvas.c"));
    assert(fcm_begin(&s,f,input));
    fcm_region(&s,"A",1,2,4,4);
    assert(!fcm_button(&s,"B",7,2,3,4));
    fcm_end(&s);
    assert(s.selected==2);
    /* Inspect must find the same region that would receive this press. */
    input.touch.pressed=false;
    assert(fcm_begin(&s,f,input));
    fcm_end(&s);
    input.touch=(FcmTouch){1,2,true};
    assert(fcm_begin(&s,f,input));
    assert(!fcm_region(&s,"A",1,2,4,4));
    assert(!fcm_button(&s,"B",1,2,4,4));
    fcm_end(&s);
    assert(s.selected==1 && !s.capture);
    assert(fcm_begin(&s,f,input));
    for (int i=0;i<=FCM_STAGE_REGIONS;++i) fcm_region(&s,"over",0,0,1,1);
    fcm_end(&s);
    assert(s.overflow && s.count==FCM_STAGE_REGIONS && !s.selected);
}

static void control_icons(void)
{
    enum { W=192*RASTER_SCALE, H=40*RASTER_SCALE };
    uint16_t pixels[W*H];
    FcmFrame frame={pixels,W*H,W,W,H,false};
    FcmStage s={0};
    assert(fcm_canvas(&s.canvas,frame));
    /* Measure the ink, including the stroke caps, on the tightest buttons. */
    static const struct { ObsIcon icon; const char *label; int width, size; } cases[]={
        {ICON_DISH,"Dish",64,11}, {ICON_PIN,"Location",110,11},
        {ICON_RESET,"F9 replay",111,11}, {ICON_SUN,"Solar activity",153,11},
        {ICON_PLAY,"LIVE VIDEO / 3",148,10}, {ICON_SATELLITE,"Find satellite",154,11},
        {ICON_BACKSPACE,"Delete",100,12}, {ICON_NEXT,"Next",82,12}
    };
    for (size_t i=0; i<sizeof cases/sizeof *cases; ++i) {
        memset(pixels,0,sizeof pixels);
        obs_caption(&s.canvas,96,20,cases[i].width,cases[i].size,0xffffff,cases[i].icon,cases[i].label);
        int left=W, right=-1;
        for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) if (pixels[y*W+x]) {
            if (x<left) left=x;
            if (x>right) right=x;
        }
        int inset=(W-cases[i].width*RASTER_SCALE)/2;
        assert(left>=inset+4*RASTER_SCALE && right<W-inset-4*RASTER_SCALE);
        assert(abs(left+right-W)<=3*RASTER_SCALE);
        assert(right-left>=(fcm_text_width(cases[i].label,8,.5f)+12)*RASTER_SCALE);
    }
    /* Compare a labeled control to its full-size standalone icon and smaller
     * lettering. "Play" fits at 11 normally and 10 with tight spacing. */
    for (int tight=0; tight<=1; ++tight) {
        int width=tight?60:90;
        float h=tight?8:9, tracking=tight?.5f:1;
        float text=fcm_text_width("Play",h,tracking), gap=width*.07f;
        memset(pixels,0,sizeof pixels);
        obs_caption(&s.canvas,48,20,width,11,0xffffff,ICON_PLAY,"Play");
        obs_caption(&s.canvas,144-(text+gap)/2,20,width,11,0xffffff,ICON_PLAY,"");
        fcm_label(&s.canvas,144+(12+gap-text)/2,20-h/2,h,1.35f,tracking,0xffffff,"Play");
        for (int y=0; y<H; ++y)
            assert(!memcmp(pixels+y*W,pixels+y*W+W/2,W/2*sizeof *pixels));
    }
    /* The icon and text are one hit target, inspected at the original call. */
    for (int inspect=0; inspect<=1; ++inspect) {
        s=(FcmStage){.inspecting=inspect!=0};
        assert(fcm_begin(&s,frame,(FcmInput){.touch={18,20,true}}));
        int line=__LINE__+1;
        assert(obs_action(&s,ICON_RESET,"Reset",0,0,108,40)==!inspect);
        fcm_end(&s);
        const FcmRegion *r=&s.regions[0];
        assert(s.count==1 && s.selected==inspect && !strcmp(r->id,"Reset"));
        assert(r->line==line && !strcmp(r->file,__FILE__));
        assert(!r->x && !r->y && r->w==108 && r->h==40);
    }
    puts("PASS: Observatory icon and label bounds, hit targets and Studio inspection");
}

static void retained_frames(void)
{
    uint16_t pixels[100] = {0}, other[100] = {0};
    FcmStage s = {.clock_ns=tick};
    FcmFrame f = {pixels,100,10,10,10,false};
    FcmInput input = {0};
    assert(fcm_begin(&s,f,input) && !fcm_reuse(&s));
    fcm_profile(&s,"Background");
    fcm_dot(&s.canvas,0,0,0xffffff,1);
    assert(!fcm_region(&s,"Action",0,0,10,10));
    fcm_profile(&s,"Label");
    fcm_dot(&s.canvas,0,1,0xffffff,1);
    fcm_end(&s);
    assert(s.count==3 && !s.regions[0].w && s.regions[0].calls==1 &&
           s.regions[1].calls==0 && s.regions[2].calls==1);
    s.retained=true;
    assert(fcm_begin(&s,f,input) && fcm_reuse(&s));
    fcm_end(&s);
    assert(s.reused && !s.canvas.calls && s.count==3 && pixels[0]==0xffff);
    for (int i=0; i<s.count; ++i) assert(!s.regions[i].calls && !s.regions[i].ns);
    assert(!strcmp(s.regions[1].id,"Action"));
    input.touch.pressed=true;
    assert(fcm_begin(&s,f,input) && !fcm_reuse(&s));
    assert(!fcm_reuse_contact(&s,"Action"));
    assert(fcm_region(&s,"Action",0,0,10,10) & FCM_PRESS);
    fcm_end(&s);
    assert(fcm_begin(&s,f,input) && !fcm_reuse(&s));
    assert(!fcm_reuse_contact(&s,NULL) && !fcm_reuse_contact(&s,"Other"));
    assert(fcm_reuse_contact(&s,"Action") && !fcm_reuse_contact(&s,"Action"));
    fcm_end(&s);
    input.touch.x=11;
    assert(fcm_begin(&s,f,input) && !fcm_reuse_contact(&s,"Action"));
    assert(fcm_region(&s,"Action",0,0,10,10)==FCM_HIT);
    assert(!fcm_reuse_contact(&s,"Action"));
    fcm_end(&s);
    assert(fcm_begin(&s,f,input) && fcm_reuse_contact(&s,"Action"));
    fcm_end(&s);
    input.touch.y=1;
    assert(fcm_begin(&s,f,input) && !fcm_reuse_contact(&s,"Action"));
    assert(fcm_region(&s,"Action",0,0,10,10)==FCM_HIT);
    fcm_end(&s);
    input.touch.pressed=false;
    assert(fcm_begin(&s,f,input) && !fcm_reuse_contact(&s,"Action"));
    assert(fcm_region(&s,"Action",0,0,10,10)==FCM_RELEASE);
    fcm_end(&s);
    input.touch=(FcmTouch){1,1,true};
    assert(fcm_begin(&s,f,input));
    assert(fcm_region(&s,"Action",0,0,10,10) & FCM_PRESS);
    fcm_end(&s);
    assert(fcm_begin(&s,f,input) && fcm_reuse_contact(&s,"Action"));
    fcm_end(&s);
    fcm_cancel(&s);
    input.touch.pressed=false;
    assert(fcm_begin(&s,f,input) && !fcm_reuse(&s));
    assert(!fcm_region(&s,"Action",0,0,10,10));
    fcm_end(&s);
    s.retained=true;
    f.pixels=other;
    assert(fcm_begin(&s,f,input) && !fcm_reuse(&s));
    fcm_end(&s);
}

static void simulation_time(void)
{
    uint16_t pixel = 0;
    FcmFrame f = {&pixel,1,1,1,1,false};
    FcmStage s = {0};
    const int rates[] = {1,5,10,30,60,120};
    for (size_t i=0; i<sizeof rates/sizeof *rates; ++i) {
        int hz = rates[i];
        assert(fcm_begin(&s,f,(FcmInput){.seconds=1.f/(float)hz}));
        assert(s.input.seconds<=.1f && s.elapsed==1.f/(float)hz);
        double clock = 0, lon = .25;
        for (int n=0; n<21600*hz; ++n) {
            clock = fcm_advance(&s,clock,86400);
            lon = fmod(lon+.058*fcm_advance(&s,0,0),6.283185307179586);
        }
        assert(fabs(clock-21600)<.002);
        assert(fabs(lon-fmod(.25+.058*21600,6.283185307179586))<.0001);
        fcm_end(&s);
    }
    s.speed=4;
    assert(fcm_begin(&s,f,(FcmInput){.seconds=.5f}));
    assert(fcm_advance(&s,86399,86400)==1 && fcm_advance(&s,1,0)==3);
    s.paused=true;
    assert(fcm_advance(&s,1,0)==1);
    fcm_end(&s);
    assert(fcm_begin(&s,f,(FcmInput){.seconds=INFINITY}) && s.elapsed==0);
    fcm_end(&s);
}

static uint16_t a[RASTER_PIXELS], b[RASTER_PIXELS];
static uint8_t data[MAX_FRAME];
static Weather weather;

static const SkyObject *find_object(const char *id)
{
    int matches[SKY_RESULTS];
    assert(sky_find(id,0,matches)>0);
    return &sky_objects[matches[0]];
}

static void astronomy(void)
{
    _Static_assert(sizeof(SkyObject)==72, "keep Sky text out of the numeric records");
    int galaxies=0, angled=0, disks=0, stars=0, distances=0, messier=0;
    bool seen[111]={false};
    for (int i=0; i<sky_count; ++i) {
        const SkyObject *o=&sky_objects[i];
        assert(*sky_id(o) && *sky_kind(o) && o->source && o->ra>=0 && o->ra<360 && fabsf(o->dec)<=90);
        assert(strlen(sky_id(o))<24 && strlen(sky_name(o))<28 && strlen(sky_kind(o))<7);
        assert(strlen(sky_subtype(o))<16 && strlen(sky_constellation(o))<4);
        assert(isnan(o->pa) || (o->pa>=0 && o->pa<180));
        assert(isnan(o->image_pa) || (o->image_pa>=0 && o->image_pa<180));
        assert(isnan(o->major) || o->major>0);
        assert(isnan(o->minor) || (o->minor>0 && o->minor<=o->major));
        assert(isnan(o->mag) ? !o->band : (o->band=='V' || o->band=='B'));
        if (isfinite(o->pc)) { assert(o->pc>0); ++distances; }
        if (o->messier) {
            assert(o->messier<=110 && !seen[o->messier]);
            seen[o->messier]=true;
            ++messier;
        }
        if (o->source&HYG) { ++stars; assert(isnan(o->pc) || o->pc<100000); }
        if (!strcmp(sky_kind(o),"G")) { ++galaxies; angled+=isfinite(o->pa)!=0; }
        assert(sky_matches(o,ALL_SKY) && (sky_matches(o,GALAXIES) || sky_matches(o,STARS) ||
               sky_matches(o,CLUSTERS) || sky_matches(o,NEBULAE)));
        if (!sky_matches(o,DISKS)) { assert(isnan(o->incl)); continue; }
        ++disks;
        assert(!strcmp(sky_kind(o),"G") && *sky_subtype(o)=='S' && (o->source&(VDM|CS4G|CLOUDS)));
        assert(o->incl>=0 && o->incl<=90);
        SkyBasis local=sky_basis(o->ra,o->dec);
        for (int side=0; side<2; ++side) {
            SkyVector normal=sky_disk(o,side!=0);
            assert(fabsf(sky_angle(normal,local.sight)-o->incl)<.05f);
        }
        SkyPoint u=sky_axis(local,o);
        assert(fabsf(u.x+sinf(o->pa*.017453293f))<.00001f);
        assert(fabsf(u.y+cosf(o->pa*.017453293f))<.00001f);
    }
    assert(sky_count==22846 && galaxies==11935 && angled==11921 && disks==2621);
    assert(stars==9026 && distances==12107 && messier==109 && !seen[102]);
    int r[SKY_RESULTS], second[SKY_RESULTS];
    assert(!sky_find("bogus",0,r) && sky_find("",0,r)==sky_count);
    int count=sky_find("M1",0,r);
    assert(count>SKY_RESULTS && sky_objects[r[0]].messier==1);
    assert(sky_find("M1",SKY_RESULTS,second)==count);
    for (int i=0; i<SKY_RESULTS; ++i)
        for (int j=0; j<SKY_RESULTS; ++j) assert(r[i]!=second[j]);
    const SkyObject *m31=find_object("M31");
    assert(!strcmp(sky_id(m31),"NGC224") && !strcmp(sky_name(m31),"Andromeda Galaxy"));
    assert(!strcmp(sky_constellation(m31),"And") && !strcmp(sky_subtype(m31),"Sb"));
    assert(sky_kind(m31)==sky_kind(find_object("M33")));
    assert(m31==find_object("ngc 0224") && m31==find_object("andromeda") && m31->pc==770000);
    assert(m31==find_object("Messier 031") && m31->image_pa==35);
    assert(m31->pa==37.5f && m31->incl==77.5f && m31->rv<0);
    const SkyObject *lmc=find_object("LMC");
    assert(lmc==find_object("large magellanic cloud") && lmc->pc==49590);
    assert(lmc->pa==122.5f && lmc->image_pa==170 && lmc->incl==34.7f);
    assert(find_object("SMC")->pc==62440 && isnan(find_object("SMC")->incl));
    assert(find_object("M104")->incl==84 && find_object("M104")->pa==90);
    assert(isnan(find_object("NGC4343")->incl) && isfinite(find_object("NGC4343")->pa));
    const SkyObject *m87=find_object("M87");
    assert(isfinite(m87->pa) && isnan(m87->incl) && isnan(sky_angle(sky_disk(m87,false),sky_pole(0))));
    assert(find_object("ngc7592a")->messier==0 && isnan(find_object("NGC7592A")->pa));
    assert(find_object("M42")->source&HUBBLE);
    assert(find_object("Sirius")->mag<0 && find_object("M2")->dec<0);
    assert(find_object("M51")->incl==32.6f && find_object("M51")->pa==163);
    SkyVector gal=sky_pole(MILKY_WAY), ecl=sky_pole(ECLIPTIC);
    assert(fabsf(sky_angle(gal,ecl)-60.19f)<.02f);
    assert(fabsf(sky_angle(ecl,sky_pole(SOLAR_EQUATOR))-7.25f)<.02f);
    assert(fabsf(sky_angle(gal,sky_pole(SOLAR_EQUATOR))-67.2f)<.1f);
    assert(fabsf(sky_angle(gal,sky_disk(m31,false))-48.8f)<.1f);
    assert(fabsf(sky_angle(gal,sky_disk(m31,true))-60.1f)<.1f);
    SkyObject flat=*m31;
    for (int i=0; i<=90; i+=90) {
        flat.incl=(float)i;
        assert(sky_angle(sky_disk(&flat,false),sky_disk(&flat,true))<.05f);
    }
    SkyBasis view=sky_basis(359,0);
    SkyPoint q;
    assert(sky_project(view,sky_basis(1,0).sight,100,&q) && q.x<0 && fabsf(q.y)<.001f);
    assert(sky_project(view,sky_basis(359,1).sight,100,&q) && q.y<0);
    assert(!sky_project(view,sky_basis(179,0).sight,100,&q));
    /* An off-center local north axis follows the projected meridian. */
    SkyObject sample={.ra=80,.dec=45,.pa=0};
    SkyPoint u=sky_axis(view,&sample), p;
    assert(sky_project(view,sky_basis(80,45).sight,100,&p));
    assert(sky_project(view,sky_basis(80,45.1f).sight,100,&q));
    float len=hypotf(q.x-p.x,q.y-p.y);
    assert(fabsf(u.x-(q.x-p.x)/len)<.002f && fabsf(u.y-(q.y-p.y)/len)<.002f);
}

static void observer_geometry(void)
{
    /* Independent PyEphem fixed-J2000 references, 2026-12-25 02:35 UTC.
     * Observer pressure and elevation zero; no atmospheric refraction. */
    static const struct {
        Site site;
        float alt, az, sun;
        int rise, transit, set;
    } cases[]={
        {{34.1182187,-118.3002933,true},82.3169f,342.7929f,-21.1651f,919,1424,493},
        {{0,0,true},-22.9440f,315.9253f,-45.6770f,593,952,1311},
        {{-33.86,151.21,true},-19.9434f,52.8369f,76.3600f,135,349,563}
    };
    SkyVector m31=sky_basis(10.6847917f,41.2690556f).sight;
    for (size_t i=0; i<sizeof cases/sizeof *cases; ++i) {
        Horizon h=sky_horizon(cases[i].site,29969435);
        SkyLook l=sky_look(&h,m31);
        assert(fabsf(l.alt-cases[i].alt)<.02f && fabsf(l.az-cases[i].az)<.1f);
        assert(abs(l.rise-cases[i].rise)<=1 && abs(l.transit-cases[i].transit)<=1 &&
               abs(l.set-cases[i].set)<=1);
        assert(fabsf(sky_look(&h,h.sun).alt-cases[i].sun)<.03f);
        l=sky_look(&h,h.axes.sight);
        assert(l.alt>89.999f && isnan(l.az));
        l=sky_look(&h,h.axes.east);
        assert(fabsf(l.alt)<.001f && fabsf(l.az-90)<.001f && abs(l.transit-359)<=1);
        l=sky_look(&h,h.pole);
        assert(fabs((double)l.alt-h.site.lat)<.001 && l.transit==-1 && l.rise==-1 && l.set==-1);
    }
    for (int sign=-1; sign<=1; sign+=2) {
        Horizon h=sky_horizon((Site){64*sign,-85,true},29969435);
        SkyLook l=sky_look(&h,m31);
        assert(l.alt*sign>0 && l.rise==-1 && l.set==-1 && l.transit>=0);
        h=sky_horizon((Site){90*sign,180,true},29969435);
        l=sky_look(&h,m31);
        assert(isnan(l.az) && l.alt*sign>41 && l.transit==-1 && l.rise==-1 && l.set==-1);
    }
    /* Tangency at J2000 and the same site on either side of the date line. */
    Horizon h=sky_horizon((Site){45,180,true},15778800);
    assert(sky_look(&h,sky_basis(80,45).sight).rise==-1);
    assert(sky_look(&h,sky_basis(80,44.99f).sight).rise>=0);
    Horizon west=sky_horizon((Site){45,-180,true},15778800);
    assert(fabsf(sky_look(&h,m31).alt-sky_look(&west,m31).alt)<.001f);
    Station p={.lat=0,.lon=179.9f};
    assert(fabsf(weather_distance(&p,-179.9f,0)-22.24f)<.01f);
    assert(weather_distance(&p,p.lon,p.lat)==0);
    p.lat=90;
    assert(weather_distance(&p,0,90)<.01f && weather_distance(&p,0,-90)>20000);
}

static void places(void)
{
    _Static_assert(sizeof(Place)==12, "keep place names out of the coordinate records");
    Site los_angeles={34.05223,-118.24368,true};
    Nearby rows[PLACE_ROWS];
    assert(place_near(los_angeles,0,ALL_PLACES,rows,NULL,NULL)==PLACE_ROWS);
    assert(!strcmp(place_name(rows[0].place),"LOS ANGELES / CA US") && rows[0].km<.001);
    assert(fabs(rows[1].km-7.316)<.002);
    assert(place_near(los_angeles,40,ALL_PLACES,rows,NULL,NULL)==PLACE_ROWS);
    unsigned seen=0;
    for (int i=0; i<PLACE_ROWS; ++i) {
        const Nearby *row=rows+i;
        assert(row->km>0 && row->km<=40 && (!i || row->km>=rows[i-1].km));
        seen|=1u<<row->kind;
        Site point=place_pick(los_angeles,40,(double)row->x,(double)row->y);
        Site expected=place_site(row->place);
        assert(point.active && fabs(point.lat-expected.lat)<1e-6 && fabs(point.lon-expected.lon)<1e-6);
        Nearby filtered[PLACE_ROWS];
        assert(place_near(los_angeles,40,row->kind,filtered,NULL,NULL)>0);
        assert(filtered[0].place==row->place);
    }
    assert(seen==(1u<<PLACE_KINDS)-2);
    assert(place_near((Site){90,0,true},200,ALL_PLACES,rows,NULL,NULL)==0);
    assert(place_near((Site){-16.69,179.99,true},40,AIRPORTS,rows,NULL,NULL)>=2);
    assert(!strcmp(place_name(rows[0].place),"TVU / MATEI") && rows[0].x>0 && rows[0].km<15);
    assert(!place_pick(los_angeles,0,.8,.8).active);
    Site limb=place_pick((Site){0,160,true},0,1,0);
    assert(limb.active && fabs(limb.lon+110)<1e-8 && limb.lat==0);
    Site boston=place_zip("02108");
    assert(boston.active && boston.lat==42.3551 && boston.lon==-71.06574);
    assert(!place_zip("00000").active && !place_zip("2108").active &&
           !place_zip("90210-1234").active && !place_zip("9O210").active);
    FcmCanvas c;
    memset(a,0,sizeof a);
    assert(fcm_canvas(&c,view_frame(a)));
    place_shores(&c,boston,200,600,270,150,0xffffff);
    assert(c.calls>100);
    for (int y=0; y<RASTER_H; ++y)
        for (int x=0; x<RASTER_W; ++x) {
            int dx=x-600*RASTER_SCALE, dy=y-270*RASTER_SCALE;
            if (a[y*RASTER_W+x]) assert(dx*dx+dy*dy<152*152*RASTER_SCALE*RASTER_SCALE);
        }
}

/* Press a named key in a fresh stage. Only the persistent editor state
 * should affect the result, even after reloading the renderer. */
static bool enter(SiteEditor *edit, Site *site, Site *preview, const char *key)
{
    FcmStage s={0};
    FcmInput input={0};
    Site aim={-33.86,151.21,true};
    for (int pass=0; pass<2; ++pass) {
        assert(fcm_begin(&s,view_frame(a),input));
        bool changed=site_editor(&s,edit,site,aim,&weather,preview);
        fcm_end(&s);
        assert(!s.overflow);
        if (!key || pass) return changed;
        for (int i=0; i<s.count; ++i) {
            const FcmRegion *r=&s.regions[i];
            if (!strcmp(r->id,key))
                input.touch=(FcmTouch){(uint16_t)(r->x+r->w/2),(uint16_t)(r->y+r->h/2),true};
        }
        assert(input.touch.pressed);
    }
    return false;
}

static void spin_gestures(void)
{
    const int steps[]={1,3,5,10};
    double stop=0;
    for (size_t k=0; k<sizeof steps/sizeof *steps; ++k) {
        int n=steps[k];
        FcmStage s={.elapsed=.1f/(float)n,.speed=4,.paused=true};
        Site center={0,-175,true};
        GlobeSpin g={0};
        s.input.touch=(FcmTouch){500,240,true};
        assert(globe_spin(&s,FCM_PRESS|FCM_HIT,&g,&center,500,240,160)==GLOBE_IDLE);
        for (int i=1; i<=n; ++i) {
            s.previous=s.input.touch;
            s.input.touch.x=(uint16_t)(500+60*i/n);
            assert(globe_spin(&s,FCM_HIT,&g,&center,500,240,160)==GLOBE_TURN);
        }
        s.previous=s.input.touch;
        s.input.touch.pressed=false;
        assert(globe_spin(&s,FCM_RELEASE,&g,&center,500,240,160)==GLOBE_IDLE);
        assert(g.coasting && center.lon>150 && center.lon<170);
        for (int i=0; g.coasting && i<15*n; ++i)
            assert(globe_spin(&s,0,&g,&center,500,240,160)==GLOBE_TURN);
        assert(!g.coasting && center.lat==0 && center.lon>120 && center.lon<140);
        if (!k) stop=center.lon;
        else assert(fabs(stop-center.lon)<1e-5);
    }
}

static Site map_touch(FcmStage *s, SiteEditor *edit, FcmTouch touch)
{
    Site site={0}, draft={0}, aim={0,0,true};
    assert(fcm_begin(s,view_frame(a),(FcmInput){.touch=touch,.seconds=.05f}));
    assert(!site_editor(s,edit,&site,aim,&weather,&draft));
    fcm_end(s);
    assert(!s->overflow && !site.active && !weather.place_prompt);
    return draft;
}

static void map_gestures(void)
{
    FcmStage s={0};
    FcmTouch release={0};
    SiteEditor edit={0};
    site_open(&edit,(Site){0});
    map_touch(&s,&edit,(FcmTouch){390,90,true});
    assert(!map_touch(&s,&edit,release).active); /* Outside the disc. */
    assert(!map_touch(&s,&edit,(FcmTouch){626,242,true}).active);
    Site tap=map_touch(&s,&edit,release);
    double lon=asin(76./151)*180/3.141592653589793;
    assert(tap.active && tap.lat==0 && fabs(tap.lon-lon)<1e-6);
    map_touch(&s,&edit,(FcmTouch){550,242,true});
    Site drag=map_touch(&s,&edit,(FcmTouch){590,282,true});
    double angle=40./151*180/3.141592653589793;
    assert(drag.active && fabs(drag.lat-angle)<1e-6 && fabs(drag.lon-(lon-angle))<1e-6);
    Site end=map_touch(&s,&edit,release);
    assert(end.lat==drag.lat && end.lon==drag.lon && edit.spin.coasting);
    Site coast=map_touch(&s,&edit,release);
    assert(coast.lat>end.lat && coast.lon<end.lon);
    map_touch(&s,&edit,(FcmTouch){470,200,true});
    Site brake=map_touch(&s,&edit,release);
    assert(!edit.spin.coasting && brake.lat==coast.lat && brake.lon==coast.lon);
    /* The grabbed landmark stays under the finger on its way to the sight,
     * even near the limb and across the date line. */
    Site start={59,177,true};
    site_fill(&edit,start,SITE_WORLD,"SITE","");
    Site goal=place_pick(start,0,120./151,60./151);
    assert(goal.lon<0);
    map_touch(&s,&edit,(FcmTouch){670,302,true});
    for (int i=4; i>0; --i) {
        map_touch(&s,&edit,(FcmTouch){(uint16_t)(550+24*i),(uint16_t)(242+12*i),true});
        Site point=place_pick(edit.center,0,24.*i/151,12.*i/151);
        assert(fabs(point.lat-goal.lat)<1e-8 && fabs(point.lon-goal.lon)<1e-8);
    }
    Site drop=map_touch(&s,&edit,(FcmTouch){552,243,false});
    assert(edit.spin.centered);
    assert(!edit.spin.coasting && fabs(drop.lat-goal.lat)<1e-6 && fabs(drop.lon-goal.lon)<1e-6);
    /* A quick swipe may have only down and up samples. A hold must stop it. */
    map_touch(&s,&edit,(FcmTouch){550,242,true});
    Site flick=map_touch(&s,&edit,(FcmTouch){585,242,false});
    assert(edit.spin.coasting && flick.lon<drop.lon);
    map_touch(&s,&edit,(FcmTouch){550,242,true});
    for (int i=0; i<5; ++i) map_touch(&s,&edit,(FcmTouch){578,270,true});
    map_touch(&s,&edit,release);
    assert(!edit.spin.coasting); /* Holding before release is a precise adjustment. */
    map_touch(&s,&edit,(FcmTouch){550,242,true});
    map_touch(&s,&edit,(FcmTouch){550,539,true});
    fcm_cancel(&s);
    Site cancel=map_touch(&s,&edit,release);
    assert(cancel.lat==90 && !edit.spin.coasting && !edit.spin.grabbed);
    /* The airport callout and the marker it points to must agree. */
    const FcmTouch boston[]={{714,216,true},{622,230,true}};
    for (size_t i=0; i<sizeof boston/sizeof *boston; ++i) {
        site_fill(&edit,place_zip("02108"),SITE_CLOSE,"ZIP 02108","APPROXIMATE AREA POINT");
        map_touch(&s,&edit,boston[i]);
        map_touch(&s,&edit,release);
        assert(!strcmp(edit.label,"BOS / BOSTON LOGAN INTL") && edit.zoom==SITE_CLOSE);
    }
    /* Finger-up may be the first sample past the tap threshold, or the
     * final part of a pan. Do not click the marker under the press. */
    Site origin=place_zip("02108");
    const int travel[]={4,5,60};
    for (size_t i=0; i<sizeof travel/sizeof *travel; ++i) {
        int dx=travel[i];
        Site expected=place_pick(origin,10,-dx/151.,0);
        for (int variant=0; variant<4; ++variant) {
            site_fill(&edit,origin,SITE_CLOSE,"ZIP 02108","");
            map_touch(&s,&edit,boston[1]);
            uint16_t x=(uint16_t)(622+dx);
            if (variant) {
                uint16_t move_x=variant==1 ? (uint16_t)(622+dx/2) : x;
                map_touch(&s,&edit,(FcmTouch){move_x,230,true});
            }
            Site result=map_touch(&s,&edit,variant==3?release:(FcmTouch){x,230,false});
            if (dx<=4) assert(!edit.moved && !strcmp(edit.label,"BOS / BOSTON LOGAN INTL"));
            else {
                assert(edit.moved && !strcmp(edit.label,"MAP AIM"));
                assert(edit.center.lat==expected.lat && edit.center.lon==expected.lon);
                /* The editor exposes coordinates to six decimal places. */
                assert(fabs(result.lat-expected.lat)<=.0000005 && fabs(result.lon-expected.lon)<=.0000005);
            }
        }
    }
    site_fill(&edit,origin,SITE_CLOSE,"ZIP 02108","");
    map_touch(&s,&edit,boston[1]);
    fcm_cancel(&s);
    Site unchanged=map_touch(&s,&edit,(FcmTouch){682,230,false});
    assert(unchanged.lat==origin.lat && unchanged.lon==origin.lon && !strcmp(edit.label,"ZIP 02108"));
    /* The regional map is a magnified part of the orthographic globe.
     * Crossing its rim must not change the direction or scale of a pan. */
    Site polar={89,-71,true};
    const int offsets[]={150,151,152,302};
    for (int streamed=0; streamed<=1; ++streamed) {
        site_fill(&edit,polar,SITE_REGION,"SITE","");
        map_touch(&s,&edit,(FcmTouch){550,242,true});
        for (size_t i=0; i<sizeof offsets/sizeof *offsets; ++i) {
            int dx=offsets[i];
            bool down=dx<302;
            if (down && !streamed) continue;
            map_touch(&s,&edit,(FcmTouch){(uint16_t)(550+dx),242,down});
            Site expected=place_pick(polar,0,-dx/151.*sin(200./6371.),0);
            assert(edit.moved && fabs(edit.center.lat-expected.lat)<1e-9 &&
                   fabs(edit.center.lon-expected.lon)<1e-9);
        }
    }
}

static void site_controls(void)
{
    SiteEditor edit={0};
    Site site={0}, draft={0};
    site_open(&edit,site);
    assert(!enter(&edit,&site,&draft,"Latitude") && edit.panel==SITE_COORDS);
    const char *keys[]={"9","1","Lon","1","8","0",".",".","0","0","0","0","0","1","9","+/-"};
    for (size_t i=0; i<sizeof keys/sizeof *keys; ++i)
        assert(!enter(&edit,&site,&draft,keys[i]) && !draft.active && !site.active);
    assert(!strcmp(edit.number[1],"-180.000001"));
    assert(!enter(&edit,&site,&draft,"Delete") && !draft.active);
    assert(!enter(&edit,&site,&draft,"Latitude"));
    assert(!enter(&edit,&site,&draft,"9") && draft.active && draft.lat==9);
    assert(!enter(&edit,&site,&draft,"0") && draft.active && draft.lon==-180);
    assert(enter(&edit,&site,&draft,"Apply") && site.active && site.lat==90 && !edit.open);
    site_open(&edit,site);
    assert(!enter(&edit,&site,&draft,"Weather aim") && draft.lat==-33.86 && draft.lon==151.21);
    assert(!enter(&edit,&site,&draft,"City 1") && edit.zoom==SITE_CITY);
    assert(!strcmp(edit.label,"SYDNEY / AU") && site.lat==90);
    assert(!enter(&edit,&site,&draft,"Air") && edit.filter==AIRPORTS);
    assert(!enter(&edit,&site,&draft,"Place 1") && !strncmp(edit.label,"SYD / ",6));
    double airport=draft.lon;
    assert(!enter(&edit,&site,&draft,"US ZIP") && edit.panel==SITE_ZIP);
    for (int i=0; i<6; ++i) assert(!enter(&edit,&site,&draft,"0"));
    assert(!strcmp(edit.zip,"00000") && draft.lon==airport);
    assert(!enter(&edit,&site,&draft,"Back") && draft.lon==airport);
    assert(!enter(&edit,&site,&draft,"US ZIP") && !*edit.zip);
    const char *zip[]={"0","2","1","0","7","Delete","8","Show ZIP"};
    for (size_t i=0; i<sizeof zip/sizeof *zip; ++i) assert(!enter(&edit,&site,&draft,zip[i]));
    assert(edit.panel==SITE_BROWSE && edit.filter==ALL_PLACES && edit.zoom==SITE_CLOSE);
    assert(draft.lat==42.3551 && draft.lon==-71.06574 && !strcmp(edit.label,"ZIP 02108"));
    assert(!enter(&edit,&site,&draft,"+") && edit.zoom==SITE_BLOCK);
    assert(!enter(&edit,&site,&draft,"-") && edit.zoom==SITE_CLOSE);
    assert(!enter(&edit,&site,&draft,"Globe") && !edit.zoom && draft.lon==-71.06574);
    assert(!enter(&edit,&site,&draft,"Cancel") && !edit.open && site.lat==90);
    site_open(&edit,site);
    assert(!enter(&edit,&site,&draft,"Latitude"));
    assert(!enter(&edit,&site,&draft,"Clear") && !draft.active);
    assert(!enter(&edit,&site,&draft,"Address / paste"));
    int first=weather.place_prompt;
    assert(first>0 && edit.pending);
    weather.place_reply=-first;
    assert(!enter(&edit,&site,&draft,NULL) && !edit.pending && !weather.place_prompt);
    assert(!enter(&edit,&site,&draft,"Address / paste") && weather.place_prompt!=first);
    weather.place_reply=first;
    assert(!enter(&edit,&site,&draft,NULL) && !draft.active && edit.pending);
    weather.place_reply=edit.ticket;
    weather.place_lat=(double)NAN;
    assert(!enter(&edit,&site,&draft,NULL) && !draft.active);
    weather.place_lat=34.1182187;
    weather.place_lon=-181;
    assert(!enter(&edit,&site,&draft,NULL) && !draft.active);
    weather.place_lon=-118.3002933;
    assert(!enter(&edit,&site,&draft,NULL) && draft.active && !edit.pending && site.lat==90);
    assert(!strcmp(edit.number[0],"34.118219") && !strcmp(edit.number[1],"-118.300293"));
    weather.place_reply=0;
    assert(!enter(&edit,&site,&draft,"Address / paste"));
    assert(!enter(&edit,&site,&draft,"Longitude") && !edit.pending);
    weather.place_reply=edit.ticket;
    weather.place_lon=0;
    assert(!enter(&edit,&site,&draft,NULL) && draft.lon==-118.300293);
    assert(enter(&edit,&site,&draft,"Clear site") && !site.active && !edit.open);
    memset(&weather,0,sizeof weather);
    puts("PASS: observer geometry, globe spin and target, stations, cities, transport, ZIP, keypad and dialog replies");
}

static void sky_touch(FcmStage *s, SkyView *v, int x, int y, bool down)
{
    FcmInput in={.touch={(uint16_t)x,(uint16_t)y,down}};
    assert(fcm_begin(s,view_frame(a),in));
    sky_view(s,v,fcm_theme(0),NULL);
    fcm_end(s);
    assert(!s->overflow && s->canvas.right==RASTER_W && s->canvas.bottom==RASTER_H);
}

static void sky_tap(FcmStage *s, SkyView *v, int x, int y)
{
    sky_touch(s,v,x,y,true);
    sky_touch(s,v,x,y,false);
}

static bool changed(int x, int y, int w, int h)
{
    for (int row=y*RASTER_SCALE; row<(y+h)*RASTER_SCALE; ++row) {
        int offset=row*RASTER_W+x*RASTER_SCALE;
        if (memcmp(a+offset,b+offset,(size_t)w*RASTER_SCALE*sizeof *a)) return true;
    }
    return false;
}

static void sky_layers(void)
{
    /* M31 belongs to both All and Disks. Switching filters changes only
     * the catalog and filter row, with the same aim, card and navigation. */
    void *state=calloc(1,fcm_app.state_size);
    assert(state);
    FcmStage s={0};
    const FcmTouch touches[]={{358,59,true},{358,59,false},{1102,444,true}};
    for (int i=0; i<3; ++i) {
        assert(fcm_begin(&s,view_frame(a),(FcmInput){.touch=touches[i]}));
        fcm_app.frame(&s,state,&weather);
        fcm_end(&s);
        assert(!s.overflow && !s.reused);
        if (i==1) memcpy(b,a,sizeof a);
    }
    free(state);
    assert(changed(0,0,VIEW_W,5) && changed(0,VIEW_H-5,VIEW_W,5));
    assert(changed(0,70,16,390) && changed(VIEW_W-16,70,16,390));
    assert(changed(52,70,305,390));  /* Object card */
    assert(changed(623,13,211,38));  /* Header */
    assert(changed(390,78,160,25));  /* Milky Way */
    assert(changed(524,435,108,24)); /* Stars */
    assert(changed(480,493,66,24));  /* Prev */
    puts("PASS: full-screen catalog behind translucent Sky controls");
}

static void sky_controls(void)
{
    FcmStage s={0};
    SkyView v;
    sky_reset(&v);
    assert(sky_objects[v.selected].messier==31);
    sky_tap(&s,&v,1040,86);
    assert(v.compare);
    sky_tap(&s,&v,870,500);
    assert(v.flip);
    sky_tap(&s,&v,724,500);
    assert(v.yaw==sky_objects[0].ra && v.pitch==sky_objects[0].dec);
    sky_touch(&s,&v,745,225,true);
    sky_touch(&s,&v,932,134,false);
    assert(v.yaw!=sky_objects[0].ra);
    sky_tap(&s,&v,1040,86);
    assert(!v.compare);
    for (int j=0; j<SKY_PLANES; ++j) {
        sky_tap(&s,&v,455+j*188,88);
        assert(v.hidden[j]);
    }
    sky_tap(&s,&v,1102,444);
    sky_tap(&s,&v,599,503);
    assert(v.filter==DISKS && sky_objects[v.selected].messier==33);
    sky_tap(&s,&v,965,30);
    assert(v.search);
    sky_tap(&s,&v,450,105);
    assert(v.offset==SKY_RESULTS);
    sky_tap(&s,&v,343,105);
    assert(!v.offset);
    sky_tap(&s,&v,1023,410);
    sky_tap(&s,&v,746,180);
    sky_tap(&s,&v,630,180);
    assert(!strcmp(v.query,"M42"));
    sky_tap(&s,&v,210,168);
    assert(!v.search && v.filter==ALL_SKY && sky_objects[v.selected].messier==42);
    sky_tap(&s,&v,329,446);
    assert(v.guide);
    sky_tap(&s,&v,1091,29);
    assert(!v.guide);
    sky_tap(&s,&v,1091,29);
    assert(!v.zoom && !v.filter && !v.hidden[0] && !v.selected);
    sky_touch(&s,&v,123,237,true); /* Card owns the drag. */
    sky_touch(&s,&v,601,229,false);
    assert(!v.panned && !v.selected);
    sky_tap(&s,&v,1173,290); /* M2 in the exposed right margin */
    assert(sky_objects[v.selected].messier==2);
    /* The shorter header leaves the chart's drag boundary at row 62. */
    sky_touch(&s,&v,20,61,true);
    sky_touch(&s,&v,150,230,false);
    assert(!v.panned);
    sky_touch(&s,&v,20,62,true);
    sky_touch(&s,&v,150,230,false);
    assert(v.panned);
    sky_tap(&s,&v,1091,29);
    sky_touch(&s,&v,740,279,true); /* Pleiades */
    fcm_cancel(&s);
    sky_touch(&s,&v,740,279,false);
    assert(!v.selected);
    sky_tap(&s,&v,740,279);
    assert(sky_objects[v.selected].messier==45);
    for (int j=0; j<9; ++j) sky_tap(&s,&v,916,504);
    assert(v.zoom==7);
    sky_touch(&s,&v,680,311,true);
    sky_touch(&s,&v,1160,22,false);
    assert(v.panned && v.ra!=sky_objects[v.selected].ra);
    sky_tap(&s,&v,701,501);
    assert(!v.panned && v.ra==sky_objects[v.selected].ra);
    puts("PASS: sky catalog, J2000 planes, projected axes, both disk tilts, search and gestures");
}

static void put32(uint8_t *p, unsigned n)
{
    for (int i=0; i<4; ++i) p[i]=(uint8_t)(n>>(24-8*i));
}

static void put_double(uint8_t *p, double value)
{
    uint64_t bits;
    memcpy(&bits,&value,sizeof bits);
    put32(p,(unsigned)(bits>>32));
    put32(p+4,(unsigned)bits);
}

static void mission_touch(FcmStage *s, LaunchView *v, int x, int y, bool down)
{
    FcmInput input={.seconds=.05f,.touch={(uint16_t)x,(uint16_t)y,down}};
    assert(fcm_begin(s,view_frame(a),input));
    launch_view(s,v,fcm_theme(0),&weather,(Site){0});
    fcm_end(s);
    assert(!s->overflow);
}

static void mission_products(void)
{
    Weather *w=&weather;
    memset(w,0,sizeof *w);
    Missions *m=&w->missions;
    Elements e=spacecraft[ISS].seed;
    w->now=(unsigned)(e.epoch/60);
    unsigned now=w->now*60;
    assert(LAUNCHES==20 && DSN==21 && FLEET==22 && BOOSTER==23 && PRODUCTS==24);
    w->failed=1u<<LAUNCHES;
    w->launch_retry=201;
    assert(!strcmp(weather_status(w,LAUNCHES),"UNAVAILABLE"));
    w->launch_limited=true;
    assert(!weather_available(w,LAUNCHES) && !strcmp(weather_status(w,LAUNCHES),"RATE LIMITED"));
    assert(!strcmp(weather_status(w,DSN),"LOADING"));
    w->launch_retry=-1;
    assert(!strcmp(weather_status(w,LAUNCHES),"RETRYING"));
    w->launch_limited=false;
    w->launch_retry=0;
    w->failed=0;
    memset(data,0,MAX_UPDATE);
    data[0]=LAUNCHES;
    put32(data+1,w->now);
    data[5]=1;
    data[21]=1;
    put32(data+22,now+1);
    put32(data+34,now);
    data[42]=GO;
    put32(data+45,12300000);
    put32(data+49,6100000);
    memcpy(data+53,"2026-123",8);
    memcpy(data+62,"TEST",4);
    data[422]=1;
    put32(data+423,604800);
    memcpy(data+427,"LIFTOFF",7);
    for (size_t i=0; i<459; ++i) assert(!weather_update(w,data,i));
    assert(!m->count && weather_update(w,data,459));
    assert(m->count==1 && !strcmp(m->launches[0].name,"TEST") && m->launches[0].plan[0].offset==0);
    w->second=2;
    assert(m->launches[0].status==GO && weather_available(w,LAUNCHES));
    w->now+=19;
    assert(weather_available(w,LAUNCHES) && weather_status(w,LAUNCHES)==NULL);
    ++w->now;
    assert(weather_available(w,LAUNCHES) && !strcmp(weather_status(w,LAUNCHES),"CACHED"));
    w->failed=1u<<LAUNCHES;
    w->launch_retry=201;
    w->launch_limited=true;
    w->now=w->at[LAUNCHES]+1440;
    assert(weather_available(w,LAUNCHES) && !strcmp(weather_status(w,LAUNCHES),"CACHED"));
    ++w->now;
    assert(!weather_available(w,LAUNCHES) && !strcmp(weather_status(w,LAUNCHES),"RATE LIMITED"));
    w->launch_limited=false;
    w->launch_retry=0;
    w->failed=0;
    assert(!strcmp(weather_status(w,LAUNCHES),"STALE"));
    w->now=w->at[LAUNCHES];
    data[42]=SUCCESS;
    data[458]='?';
    assert(!weather_update(w,data,459));
    data[458]=0;
    data[5]=2;
    memcpy(data+459,data+6,453);
    assert(!weather_update(w,data,912) && m->launches[0].status==GO);
    data[5]=1;
    put32(data+45,18000001);
    assert(!weather_update(w,data,459) && w->generation==1);

    /* Extended rows must be complete before replacing the old schedule. */
    put32(data+45,12300000);
    data[5]=129;
    memset(data+459,0,453);
    data[459]=data[460]=1;
    memcpy(data+461,"aBCD_67-901",11);
    memcpy(data+501,"Feed",4);
    memcpy(data+565,"Brief",6);
    data[571]=1;
    put32(data+572,now);
    memcpy(data+576,"News",5);
    for (size_t i=459; i<581; ++i) assert(!weather_update(w,data,i));
    data[461]='/';
    assert(!weather_update(w,data,581));
    data[461]='a';
    data[460]=4;
    assert(!weather_update(w,data,581));
    data[460]=1;
    data[571]=26;
    assert(!weather_update(w,data,581));
    data[571]=1;
    put32(data+572,now+361);
    assert(!weather_update(w,data,581));
    put32(data+572,now);
    assert(!m->launches[0].videos && w->generation==1 && weather_update(w,data,581));
    const Launch *launch=&m->launches[0];
    assert(!strcmp(launch->description,"Brief") && launch->videos==1 && launch->reports==1);
    assert(!strcmp(launch->video[0].url,"https://www.youtube.com/watch?v=aBCD_67-901"));
    assert(!strcmp(launch->history[0].text,"News") && launch->history[0].at==now);

    memset(data+5,0,160);
    data[0]=DSN;
    put32(data+5,now+1);
    data[10]=26;
    data[11]=DOWNLINK;
    put32(data+12,(2640u<<16)|290);
    memcpy(data+16,"KPLO",4);
    data[28]='X';
    put_double(data+33,8500000);
    put_double(data+41,-95);
    put_double(data+49,364976);
    assert(!weather_update(w,data,56) && weather_update(w,data,57));
    assert(m->signals==1 && m->links[0].rate==8500000 && m->links[0].km==364976);
    put32(data+5,now);
    assert(!weather_update(w,data,57)); /* regression within the same minute */
    put32(data+5,now+2);
    put_double(data+33,nan(""));
    assert(!weather_update(w,data,57) && m->timestamp==now+1);
    put_double(data+33,8192);
    data[11]=IDLE;
    memset(data+16,0,17);
    assert(!weather_update(w,data,57) && m->links[0].rate==8500000);
    w->second=46;
    assert(weather_available(w,DSN));
    w->second=47;
    assert(!weather_available(w,DSN) && m->links[0].wind==-1);
    put_double(data+33,-1);
    put_double(data+41,-1000);
    put_double(data+49,0);
    memmove(data+10,data+9,48);
    data[9]=255;
    data[59]=23;
    memcpy(data+60,"Engineering Upgrades",21);
    assert(!weather_update(w,data,123) && weather_update(w,data,124));
    assert(m->links[0].wind==23 && !strcmp(m->links[0].activity,"Engineering Upgrades"));
    data[58]=255;
    assert(!weather_update(w,data,124) && m->links[0].wind==23);
    data[59]=255;
    assert(weather_update(w,data,124) && m->links[0].wind==-1);

    memset(data+5,0,218);
    data[0]=FLEET;
    put32(data+5,101784);
    double gp[]={e.epoch,e.motion,e.eccentricity,e.inclination,e.node,e.perigee,e.anomaly,e.bstar};
    for (int i=0; i<8; ++i) put_double(data+9+i*8,gp[i]);
    memcpy(data+73,"2026-123A",9);
    memcpy(data+86,"OBJECT A",8);
    assert(weather_update(w,data,114) && m->satellites==1);
    memcpy(data+114,data+5,109);
    data[86]='Z';
    assert(!weather_update(w,data,223) && m->objects[0].name[0]=='O');
    data[81]=0;
    assert(!weather_update(w,data,114));
    Tracking track={.mask=10,.frequency=2};
    tracking_object(&track,&m->objects[0]);
    m->objects[0].elements.epoch-=1;
    tracking_prepare(&track,w,(Site){0},false);
    assert(track.valid && track.satellite==SPACECRAFT && track.model.elements.epoch==e.epoch);
    assert(!strcmp(tracking_name(&track),"OBJECT A") && track.mask==10 && track.frequency==2);
    assert(w->request==1u<<FLEET && !strcmp(tracking_source(&track,w),"CELESTRAK"));
    m->objects[0].elements.epoch+=2;
    tracking_prepare(&track,w,(Site){0},false);
    assert(track.valid && track.model.elements.epoch==e.epoch+1);

    /* Two coincident subpoints. Drag and cancel cannot select either. */
    m->objects[1]=m->objects[0];
    ++m->objects[1].catalog;
    strcpy(m->objects[1].designator,"2026-123B");
    m->satellites=2;
    FcmStage stage={0};
    LaunchView v={.mode=OBJECTS};
    for (int i=0; i<36; ++i) mission_touch(&stage,&v,0,0,false);
    assert(!v.globe.seeking && v.catalog==101784);
    mission_touch(&stage,&v,601,253,true);
    mission_touch(&stage,&v,0,0,false);
    assert(v.catalog==101785);
    mission_touch(&stage,&v,601,253,true);
    mission_touch(&stage,&v,601,253,false);
    assert(v.catalog==101784);
    mission_touch(&stage,&v,601,253,true);
    fcm_cancel(&stage);
    mission_touch(&stage,&v,0,0,false);
    assert(v.catalog==101784);
    mission_touch(&stage,&v,601,253,true);
    mission_touch(&stage,&v,662,270,true);
    mission_touch(&stage,&v,601,253,false);
    assert(v.catalog==101784);

    data[0]=BOOSTER;
    put32(data+1,25787011);
    size_t n=5+4*FLIGHT_SECONDS;
    for (int i=0; i<FLIGHT_SECONDS; ++i) put32(data+5+i*4,(300u<<16)|15000);
    put32(data+5+4*194,UINT32_MAX);
    assert(!weather_update(w,data,n-1) && weather_update(w,data,n));
    assert(m->height[194]==GAP && m->speed[193]==15000 && weather_available(w,BOOSTER));
    put32(data+n-4,65535);
    assert(!weather_update(w,data,n) && m->height[426]==300 && w->generation==7);
    memset(w,0,sizeof *w);
    puts("PASS: bounded mission updates, atomic rejection, DSN age, launch selection and webcast gaps");
}

static size_t radio_packet(int kind, uint64_t start)
{
    /* A peak in bin 120 straddles a UTC minute boundary. Bin 61 has no data. */
    size_t size=40+200*605;
    memset(data,0,size);
    data[0]=(uint8_t)kind;
    put32(data+1,(unsigned)((start+899750)/60000));
    put32(data+5,(unsigned)(start>>32));
    put32(data+9,(unsigned)start);
    data[13]=1;
    data[14]=44;
    data[15]=200;
    memcpy(data+16,"BIR 01",6);
    for (int j=0; j<200; ++j) {
        uint8_t *q=data+40+j*605;
        put32(q,45000+125*j+(j>120?2000:0));
        q[4]=123;
        for (int i=0; i<300; ++i) {
            if (i==61) continue;
            q[5+2*i]=(uint8_t)(i==120?(j==50?199:147):124);
            q[6+2*i]=11;
        }
    }
    return size;
}

static void radio_products(void)
{
    Weather *w=&weather;
    w->now=29972000;
    uint64_t start=(w->now-16)*60000ULL+59000;
    size_t size=radio_packet(SPECTRUM,start);
    assert(size<=MAX_UPDATE && weather_update(w,data,size));
    Spectrum *r=&w->spectra[0];
    assert(w->at[SPECTRUM]==w->now-1 && r->start_ms==start && !strcmp(r->receiver,"BIR 01"));
    assert(r->count==200 && r->bins==300 && r->strongest==120);
    assert(r->activity[61]<0 && r->activity[119]==1 && fabsf(r->activity[120]-24.26f)<.001f);
    assert(r->channels[50].khz==51250 && r->channels[50].offset[120]==11);
    unsigned generation=w->generation;
    assert(!weather_update(w,data,size-1) && !weather_update(w,data,size+1));
    data[size-1]=12;
    data[40+4]=87;
    assert(!weather_update(w,data,size) && r->channels[0].median==123);
    data[size-1]=11;
    data[40+5+2*61+1]=1;
    assert(!weather_update(w,data,size)); /* offset on a missing peak */
    data[40+5+2*61+1]=0;
    put32(data+40+605,45000);
    assert(!weather_update(w,data,size)); /* duplicate kHz */
    radio_packet(SPECTRUM,start);
    data[39]=1;
    assert(!weather_update(w,data,size));
    data[39]=0;
    data[16]='%';
    assert(!weather_update(w,data,size));
    radio_packet(SPECTRUM,start);
    put32(data+1,w->now);
    assert(!weather_update(w,data,size)); /* end must come from the FITS clock */
    radio_packet(SPECTRUM,start-5);
    assert(!weather_update(w,data,size) && w->generation==generation && r->start_ms==start);
    radio_packet(BURST,start);
    assert(!weather_update(w,data,size));
    radio_packet(BURST,1716029100387ULL);
    assert(weather_update(w,data,size) && weather_available(w,BURST));
    assert(w->spectra[1].start_ms==1716029100387ULL && r->start_ms==start);
    w->now+=59;
    w->failed=1u<<SPECTRUM;
    assert(!strcmp(weather_status(w,SPECTRUM),"CACHED"));
    ++w->now;
    assert(!strcmp(weather_status(w,SPECTRUM),"STALE") && weather_available(w,BURST));
    memset(w,0,sizeof *w);
}

static void products(void)
{
    Weather *w=&weather;
    w->now=29700720; /* 2026-06-21 12:00 UTC */
    float lon, lat;
    subsolar(w->now,&lon,&lat);
    assert(fabsf(lon)<.02f && lat>.408f && lat<.410f);
    subsolar(29964240,&lon,&lat);
    assert(fabsf(lon)<.02f && lat<-.408f && lat>-.410f);
    subsolar(29566800,&lon,&lat);
    assert(fabsf(lon)<.04f && fabsf(lat)<.01f);

    size_t n = 9+sizeof w->oval;
    memset(data,0,n);
    data[0]=AURORA;
    put32(data+1,w->now-7);
    put32(data+5,w->now+3);
    data[9+90*360+359]=60;
    data[9+90*360]=20;
    data[n-1]=100;
    assert(!weather_update(w,data,n-1) && !w->at[AURORA]);
    assert(weather_update(w,data,n));
    assert(weather_sample(w,AURORA,-1,0)==60 && weather_sample(w,AURORA,359,0)==60);
    assert(weather_sample(w,AURORA,-.5f,0)==40 && weather_sample(w,AURORA,0,.5f)==10);
    assert(weather_sample(w,AURORA,359,-90)==100 && weather_sample(w,AURORA,0,90)==0);
    assert(!weather_stale(w,AURORA));
    w->now+=4;
    assert(weather_stale(w,AURORA));
    data[n-1]=101;
    put32(data+1,w->now-1);
    assert(!weather_update(w,data,n) && w->oval[sizeof w->oval-1]==100);
    data[n-1]=99;
    put32(data+1,w->now-12);
    assert(!weather_update(w,data,n)); /* previous update was newer */
    put32(data+1,w->now);
    put32(data+5,w->now);
    assert(weather_update(w,data,n));
    ++w->now;
    assert(!weather_stale(w,AURORA)); /* zero-lead nowcast */

    n = 5+sizeof w->radio;
    memset(data,0,n);
    data[0]=RADIO;
    put32(data+1,w->now);
    assert(weather_update(w,data,n) && !w->max_radio);
    data[6]=75;
    data[6+2*89]=125;
    data[n-1]=5;
    assert(weather_update(w,data,n) && w->max_radio==125);
    assert(weather_sample(w,RADIO,-178,89)==7.5f && weather_sample(w,RADIO,178,90)==12.5f);
    assert(weather_sample(w,RADIO,-180,89)==10 && weather_sample(w,RADIO,180,89)==10);
    assert(weather_sample(w,RADIO,178,-90)==.5f);
    data[5]=255;
    assert(!weather_update(w,data,n) && w->radio[0]==75);

    n = 5+REPORT_BYTES;
    data[0]=SURFACE;
    memcpy(data+5,"TEST",4);
    put32(data+9,w->now-11);
    put32(data+13,(9000u<<16)|18000u);
    data[17]=90;
    data[18]=5;
    data[19]=255;
    data[20]=SNOW;
    assert(weather_update(w,data,n) && w->count==1);
    const Station *p=&w->stations[0];
    assert(!strcmp(p->id,"TEST") && p->lat==0 && p->lon==0 && p->temp==-10);
    assert(p->condition==SNOW && p->wind==5 && p->gust==255 && p->minute+11==w->now);
    data[20]=CONDITIONS;
    assert(!weather_update(w,data,n) && p->condition==SNOW);
    memset(data+5,0,sizeof w->flux);
    data[0]=XRAY;
    n = 5+sizeof w->flux;
    assert(!weather_update(w,data,n));
    put32(data+n-4,23899);
    assert(weather_update(w,data,n) && w->flux[359]==23899);
    /* Reject an entire correction if one word is invalid. Distinguish
     * missing readings from a genuine zero in the signed GSM component. */
    data[0]=WIND;
    n=5+2*HISTORY;
    memset(data+5,255,n-5);
    assert(!weather_update(w,data,n));
    put32(data+n-4,(4123u<<16)|3956);
    assert(!weather_update(w,data,n-1));
    assert(weather_update(w,data,n) && w->wind[359]==3956);
    put32(data+n-4,(40001u<<16)|3552);
    assert(!weather_update(w,data,n) && w->wind[359]==3956);
    data[0]=IMF;
    put32(data+1,w->now-1);
    put32(data+n-4,(30000u<<16)|29775);
    assert(weather_update(w,data,n));
    put32(data+n-4,(60001u<<16)|34567);
    assert(!weather_update(w,data,n) && w->bz[359]==29775);
    double speed,bz;
    scope_reading(w,SPACE_WEATHER,w->now,&speed,&bz);
    assert(speed==395.6 && isnan(bz));
    scope_reading(w,SPACE_WEATHER,w->now-1,&speed,&bz);
    assert(speed==412.3 && bz==-2.25);
    scope_reading(w,SPACE_WEATHER,w->now-2,&speed,&bz);
    assert(isnan(speed) && bz==0);
    w->now+=15;
    scope_reading(w,SPACE_WEATHER,w->at[WIND]-1,&speed,&bz);
    assert(speed==412.3 && isnan(bz)); /* only the magnetic field is stale */
    w->now-=15;
    data[0]=FLARES;
    put32(data+1,w->now);
    put32(data+5,w->now-2);
    data[9]='M'; data[10]=0; data[11]=13;
    assert(weather_update(w,data,12) && w->flare_count==1 && w->flares[0].tenths==13);
    memcpy(data+12,data+5,7);
    assert(!weather_update(w,data,19) && w->flare_count==1);
    data[9]='Z';
    assert(!weather_update(w,data,12) && w->flares[0].band=='M');
    assert(weather_update(w,data,5) && !w->flare_count);
    memset(data+5,0,sizeof w->kp);
    data[0]=KP;
    n = 5+sizeof w->kp;
    data[5]=255;
    data[n-1]=9;
    assert(weather_update(w,data,n) && w->kp[0]==255 && w->kp[359]==9);
    data[n-1]=28;
    assert(!weather_update(w,data,n) && w->kp[359]==9);
    data[0]=SCALES;
    data[5]=2;
    assert(weather_update(w,data,8));
    data[5]=6;
    assert(!weather_update(w,data,8) && w->scales[0]==2);
    assert(!weather_update(w,data,0) && !weather_update(w,data,MAX_UPDATE+1));
    w->now+=16;
    assert(weather_stale(w,KP) && weather_stale(w,RADIO) && !weather_stale(w,SURFACE));
    w->now+=15;
    assert(weather_stale(w,SURFACE));
    memset(w,0,sizeof *w);
}

static void check_tiles(void)
{
    for (int y=0; y<RASTER_H; ++y)
        for (int x=0; x<RASTER_W; ++x)
            assert(b[y*RASTER_W+x]==a[(y/RASTER_SCALE)*VIEW_W+x/RASTER_SCALE]);
}

static void tiles(void)
{
    static uint16_t previous[VIEW_PIXELS];
    assert(MAP_BYTES==203 && MAX_FRAME==1296203);
    for (int i=0; i<VIEW_PIXELS; ++i) a[i]=(uint16_t)(i*13);
    size_t n = encode_tiles(data,a,NULL);
    assert(n==MAX_FRAME && apply_tiles(b,data,n,true));
    check_tiles();
    memcpy(previous,a,sizeof previous);
    assert(encode_tiles(data,a,previous)==MAP_BYTES && apply_tiles(b,data,MAP_BYTES,false));
    assert(!apply_tiles(b,data,MAP_BYTES,true));
    a[0] ^= 1;
    a[VIEW_W*TILE+TILE] ^= 1;
    a[VIEW_PIXELS-1] ^= 1;
    n = encode_tiles(data,a,previous);
    assert(n==MAP_BYTES+3*TILE_BYTES);
    assert(!apply_tiles(b,data,n-1,false) && !apply_tiles(b,data,n+1,false));
    assert(!apply_tiles(b,data,n,true) && b[0]==0);
    data[MAP_BYTES-1] |= 128;
    assert(!apply_tiles(b,data,n,false) && b[0]==0);
    data[MAP_BYTES-1] &= 127;
    assert(apply_tiles(b,data,n,false));
    check_tiles();
}

static void native_globe(void)
{
    /* A 2x surface alone is insufficient. Require detail within 2x2 blocks
     * inside the globe and leave every word of the row padding untouched. */
    enum { S=RASTER_W+16, CX=RASTER_W/2, CY=RASTER_H/2, HALF=100*RASTER_SCALE };
    uint16_t *pixels=calloc(S*RASTER_H,sizeof *pixels);
    FcmCanvas c;
    assert(pixels && fcm_canvas(&c,(FcmFrame){pixels,S*RASTER_H,S,RASTER_W,RASTER_H,false}));
    site_globe(&c,fcm_theme(0),&weather,(Site){35,-100,true},600,270,150);
    int detail=0;
    for (int y=0; y<RASTER_H; ++y) {
        uint16_t *row=pixels+y*S;
        for (int x=RASTER_W; x<S; ++x) assert(!row[x]);
        if (y<CY-HALF || y>=CY+HALF || y%2) continue;
        for (int x=CX-HALF; x<CX+HALF; x+=2) {
            assert(row[x] && row[x+1] && row[x+S] && row[x+S+1]);
            if (row[x]!=row[x+1] || row[x]!=row[x+S]) ++detail;
        }
    }
    assert(detail>0);
    free(pixels);
}

static void scene(void)
{
    weather.now=29972000;
    size_t nradio=radio_packet(SPECTRUM,(weather.now-15)*60000ULL+500);
    assert(weather_update(&weather,data,nradio));
    assert(fcm_app.abi==APP_ABI && fcm_app.stage_size==sizeof(FcmStage));
    void *state = calloc(1,fcm_app.state_size);
    assert(state);
    FcmStage s = {0};
    const char *const regions[] = {"Star chart","Ground track","Waterfall",SCOPE_TRACE,"Weather map"};
    for (unsigned t=0; t<FCM_THEME_COUNT; ++t) {
        s.theme = t;
        for (int page=-1; page<4; ++page) {
            for (int frame=0; frame<6; ++frame) {
                int x = frame<2 ? 472+page*126 : frame==3 ? 1199 : 679;
                int y = frame<2 ? 26 : frame==3 ? 539 : 130;
                FcmInput in = {.seconds=.04f,.cpu=-1,.ram=-1,
                               .touch={(uint16_t)x,(uint16_t)y,frame==0 || frame==2 || frame==3}};
                s.scale = frame%2 ? .78f : 1.12f;
                assert(fcm_begin(&s,view_frame(a),in));
                fcm_app.frame(&s,state,&weather);
                fcm_end(&s);
                assert(!s.overflow && s.canvas.calls>2000 && s.theme==t);
                bool found = false;
                for (int i=0; i<s.count; ++i)
                    if (!strcmp(s.regions[i].id,regions[page+1])) found = true;
                assert(found);
                if (page==0 || page==2) assert(weather.request==(1u<<GP));
                else if (page==1) assert(weather.request==((1u<<SPECTRUM)|(1u<<XRAY)));
                else assert((weather.request!=0)==(page==3));
                if (RASTER_SCALE==1) {
                    size_t n = encode_tiles(data,a,b);
                    assert(apply_tiles(b,data,n,false) && !memcmp(a,b,sizeof a));
                }
            }
        }
    }
    free(state);
    memset(&weather,0,sizeof weather);
}

static void orbital_mechanics(void)
{
    /* Vallado SGP4-VER.TLE / tcppver.out, minute 120. Both near-Earth
     * (6251) and synchronous resonance (24208) exercise the GP adapter. */
    const Elements test[]={
        {1136073600+175.82412014*86400,15.56387291,.0030035,58.0579,54.0425,139.1568,221.1854,.00012808},
        {1136073600+176.04061740*86400,1.00778054,.002664,3.8536,80.0121,311.0977,48.3000,.0001}
    };
    const double reference[][6]={
        {-3935.69800083,409.10980837,5471.33577327,-3.374784183,-6.635211043,-1.942056221},
        {-14289.19940414,39469.05530051,1428.62838591,-2.893205245,-1.045447840,.179634249}
    };
    Orbit m;
    for (int i=0; i<2; ++i) {
        double r[3],v[3];
        assert(orbit_init(&m,test[i]));
        assert(orbit_teme(&m,test[i].epoch+7200,r,v));
        for (int j=0; j<3; ++j) {
            assert(fabs(r[j]-reference[i][j])<1e-5);
            assert(fabs(v[j]-reference[i][j+3])<1e-8);
        }
    }
    Site site={34.1182,-118.3003,true};
    double utc=1798336800;
    for (int i=0; i<SPACECRAFT; ++i) {
        Position p,l,r;
        assert(orbit_init(&m,spacecraft[i].seed));
        assert(orbit_position(&m,utc,site,&p));
        assert(orbit_position(&m,utc-1,site,&l) && orbit_position(&m,utc+1,site,&r));
        assert(fabs((r.range-l.range)/2-p.rate)<.001);
        assert(p.height>300 && p.height<37000 && p.az>=0 && p.az<360);
        Horizon h=sky_horizon(site,(unsigned)(utc/60));
        SkyLook look=sky_look(&h,p.ray);
        assert(fabs((double)look.alt-p.el)<.001 && fabs((double)look.az-p.az)<.001);
        assert(!orbit_position(&m,utc+40*86400,site,&p));
    }
    Schedule predicted;
    assert(orbit_init(&m,spacecraft[ISS].seed));
    assert(orbit_predict(&m,utc,site,10,&predicted) && predicted.count>0);
    /* Skyfield 1.53, sgp4 2.25, same OMM, sea level and 10 degree mask.
     * find_events() from 06:00 to 09:00 UTC on 2026-12-27. */
    Pass first=predicted.passes[0];
    assert(fabs(first.rise-1798357242.842)<1 && fabs(first.peak-1798357442.289)<1 &&
           fabs(first.set-1798357642.690)<1);
    for (int i=0; i<predicted.count; ++i) {
        Pass p=predicted.passes[i];
        Position start,end;
        assert(p.rise<p.peak && p.peak<p.set && p.high.el>=10 && p.set>utc);
        assert(orbit_position(&m,p.rise,site,&start) && orbit_position(&m,p.set,site,&end));
        assert(fabs(start.el-10)<.05 && fabs(end.el-10)<.05);
        Schedule during;
        assert(orbit_predict(&m,p.peak,site,10,&during) && during.count);
        assert(fabs(p.rise-during.passes[0].rise)<.15 && fabs(p.set-during.passes[0].set)<.15);
    }
    assert(isfinite(orbit_event(&m,utc,false)));
    assert(orbit_init(&m,spacecraft[GOES18].seed));
    assert(orbit_predict(&m,utc,site,0,&predicted) && predicted.continuous && !predicted.count);
    assert(orbit_predict(&m,utc,(Site){10,50,true},0,&predicted) && !predicted.continuous && !predicted.count);
    assert(orbit_init(&m,spacecraft[LANDSAT8].seed));
    Scene scene=wrs_nearest((Ground){-118.25,34.05});
    assert(scene.path==41 && scene.row==36);
    assert(isfinite(wrs_crossing(&m,utc,scene.center)));
    assert(wrs_nearest((Ground){180,0}).path==wrs_nearest((Ground){-180,0}).path);
    for (int path=1; path<=233; ++path) {
        Scene source=wrs_scene(path,60), match=wrs_nearest(source.center);
        assert(match.row==60 && match.path==path);
    }
    puts("PASS: Vallado near/deep vectors, topocentric rays, range rate, passes, GEO and WRS-2");
}

static void orbit_touch(FcmStage *s, Tracking *v, Site site, int x, int y, bool down)
{
    FcmInput input={.touch={(uint16_t)x,(uint16_t)y,down}};
    weather.request=0;
    assert(fcm_begin(s,view_frame(a),input));
    tracking_input(s,v,&weather,site);
    fcm_end(s);
    assert(!s->overflow && v->valid);
}

static void orbit_tap(FcmStage *s, Tracking *v, Site site, int x, int y)
{
    orbit_touch(s,v,site,x,y,true);
    orbit_touch(s,v,site,x,y,false);
}

static void orbit_controls(void)
{
    FcmStage s={0};
    Tracking v={0};
    Site site={34,-118,true};
    const Elements seed=spacecraft[ISS].seed;
    memset(&weather,0,sizeof weather);
    orbit_touch(&s,&v,site,0,0,false);
    assert(v.archive && v.at==floor(seed.epoch) && !weather.request);
    weather.now=(unsigned)(seed.epoch/60)+15*1440;
    orbit_touch(&s,&v,site,0,0,false);
    assert(v.archive && v.at==floor(seed.epoch) && weather.request==1u<<GP);
    weather.now=29972280;
    weather.second=58;
    orbit_touch(&s,&v,site,0,0,false);
    assert(!v.archive && v.at==weather.now*60.0+58 && v.schedule.count);
    double live=v.at;
    orbit_tap(&s,&v,site,170,110);
    assert(v.chooser && !strcmp(tracking_reference(&v),"ARISS VOICE"));
    orbit_tap(&s,&v,site,1095,30);
    ++weather.now;
    weather.second=1;
    orbit_touch(&s,&v,site,0,0,false);
    assert(v.chooser && s.paused && v.at==live);
    orbit_tap(&s,&v,site,170,110);
    assert(!v.chooser && s.paused && v.at==live);
    orbit_touch(&s,&v,site,772,450,true);
    orbit_touch(&s,&v,site,917,450,false);
    assert(v.at==round(live+v.period/2));
    orbit_tap(&s,&v,site,772,450);
    assert(v.at==live);
    orbit_tap(&s,&v,site,1095,30);
    assert(!s.paused && v.at==live+3);
    orbit_tap(&s,&v,site,1120,80);
    Ground center=v.center;
    orbit_touch(&s,&v,site,700,190,true);
    orbit_touch(&s,&v,site,630,210,false);
    assert(v.zoom==2 && fabs(v.center.lon-center.lon)>1);
    orbit_tap(&s,&v,site,760,505);
    orbit_tap(&s,&v,site,1050,90);
    assert(v.view==PASSES && v.mask==10 && v.schedule.count);
    Pass pass=v.schedule.passes[0];
    orbit_tap(&s,&v,site,620,190);
    assert(v.sky && s.paused && v.at==pass.peak && !weather.request);
    orbit_tap(&s,&v,site,409,448);
    assert(v.at==pass.rise && fabs(v.current.el-v.mask)<.05);
    orbit_tap(&s,&v,site,550,505);
    assert(!v.sky && v.view==PASSES && v.paused);
    orbit_tap(&s,&v,site,1095,30);
    orbit_tap(&s,&v,site,885,505);
    orbit_tap(&s,&v,site,560,404);
    assert(v.view==DETAILS && v.frequency==1);
    orbit_tap(&s,&v,site,180,100);
    orbit_tap(&s,&v,site,430,380);
    assert(v.satellite==GOES18 && v.zoom==1 && weather.request==1u<<(GP+GOES18));
    assert(tracking_mhz(&v)==1694.1 && !strcmp(tracking_reference(&v),"HRIT / EMWIN"));
    tracking_cycle_frequency(&v);
    assert(tracking_mhz(&v)==1686.6 && !strcmp(tracking_reference(&v),"GOES GRB"));
    orbit_tap(&s,&v,site,180,100);
    orbit_tap(&s,&v,site,730,180);
    assert(v.satellite==LANDSAT8 && v.scene.path==41 && v.scene.row==36);
    orbit_tap(&s,&v,site,520,500);
    orbit_tap(&s,&v,site,565,82);
    assert(v.crossing>v.at);
    orbit_touch(&s,&v,(Site){0},0,0,false);
    assert(!v.site.active && !v.predicted && !v.schedule.count);

    /* Reject malformed GP packets and a regression within the same minute. */
    double record[]={seed.epoch+60,seed.motion,seed.eccentricity,seed.inclination,
                     seed.node,seed.perigee,seed.anomaly,seed.bstar};
    data[0]=GP;
    put32(data+1,(unsigned)(record[0]/60));
    put32(data+5,norad[ISS]);
    for (int i=0; i<8; ++i) put_double(data+9+8*i,record[i]);
    assert(!weather_update(&weather,data,72) && weather_update(&weather,data,73));
    put32(data+13,0);
    assert(!weather_update(&weather,data,73));
    uint64_t epoch;
    memcpy(&epoch,&record[0],sizeof epoch);
    put32(data+13,(unsigned)epoch);
    data[0]=GP+LANDSAT8;
    assert(!weather_update(&weather,data,73));
    data[0]=GP;
    put32(data+17,0x7ff80000);
    assert(!weather_update(&weather,data,73) && weather.generation==1);
    orbit_tap(&s,&v,site,180,100);
    orbit_tap(&s,&v,site,460,180);
    assert(v.model.elements.epoch==record[0]);
    /* A Launch selection can leave the live list and still be inspected in
     * Sky. Returning to the picker must restore the bundled GP request. */
    OrbitalObject launched={.catalog=101784,.elements=seed,.designator="2026-123A",.name="OBJECT A"};
    tracking_object(&v,&launched);
    s.paused=false;
    orbit_tap(&s,&v,site,760,505);
    assert(v.view==PASSES && v.schedule.count && weather.request==1u<<FLEET);
    orbit_tap(&s,&v,site,620,190);
    assert(v.sky && v.paused && !strcmp(tracking_name(&v),"OBJECT A"));
    assert(fcm_begin(&s,view_frame(a),(FcmInput){0}));
    tracking_sky(&s,&v,fcm_theme(0));
    fcm_end(&s);
    assert(!s.overflow && s.canvas.calls);
    orbit_tap(&s,&v,site,510,505);
    orbit_tap(&s,&v,site,180,100);
    orbit_tap(&s,&v,site,460,180);
    assert(!v.sky && v.satellite==ISS && weather.request==1u<<GP);
    memset(&weather,0,sizeof weather);
    puts("PASS: GP validation, archive time, UTC scrub, map, mask, pass preview, Doppler and WRS selection");
}

static bool render(FcmStage *s, void *state, FcmTouch touch)
{
    FcmInput in={.touch=touch,.seconds=.1f,.cpu=-1,.ram=-1};
    assert(fcm_begin(s,view_frame(a),in));
    fcm_app.frame(s,state,&weather);
    fcm_end(s);
    assert(!s->overflow && s->reused==(s->canvas.calls==0));
    s->retained=!s->inspecting;
    return s->reused;
}

static void entrances(void)
{
    const FcmTouch up={0};
    weather.now=29972000;
    FcmStage s={0};
    void *state=calloc(1,fcm_app.state_size);
    assert(state);
    /* A still UTC second must not freeze the introduction, even on a
     * retained surface. GP loading and the normal controls remain live. */
    for (int i=0; i<22; ++i) {
        assert(!render(&s,state,up) && weather.request==1u<<GP);
        if (i && i<20) assert(memcmp(a,b,sizeof a));
        memcpy(b,a,sizeof a);
    }
    assert(render(&s,state,up));
    free(state);
    state=calloc(1,fcm_app.state_size);
    assert(state);
    s=(FcmStage){0};
    weather.reduce_motion=true;
    assert(!render(&s,state,up) && !memcmp(a,b,sizeof a));
    /* Measure the settled Orbit tab separately from its underline. */
    const FcmTheme *t=fcm_theme(s.theme);
    uint16_t accent=fcm_rgb565(t->accent);
    int top=57*RASTER_SCALE, bottom=0;
    for (int y=0; y<57*RASTER_SCALE; ++y) {
        const uint16_t *row=a+y*RASTER_W;
        if (y<=3*RASTER_SCALE)
            assert((row[472*RASTER_SCALE]==fcm_rgb565(t->background))==(y<3*RASTER_SCALE));
        for (int x=409*RASTER_SCALE; x<535*RASTER_SCALE; ++x) if (row[x]==accent) {
            if (y<top) top=y;
            bottom=y+1;
        }
    }
    assert(top<bottom && abs((top-3*RASTER_SCALE)-(60*RASTER_SCALE-bottom))<=1);
    for (int y=56*RASTER_SCALE; y<62*RASTER_SCALE; ++y) {
        bool underline=y>=57*RASTER_SCALE && y<60*RASTER_SCALE;
        assert((a[y*RASTER_W+472*RASTER_SCALE]==accent)==underline);
    }
    assert(render(&s,state,up));
    weather.reduce_motion=false;
    /* A direct press during a reveal lands on the ordinary hit target. */
    assert(!render(&s,state,(FcmTouch){850,30,true}));
    assert(!render(&s,state,up));
    assert(!render(&s,state,(FcmTouch){997,170,true}) && weather.request==1u<<KP);
    free(state);
    state=calloc(1,fcm_app.state_size);
    assert(state);
    s=(FcmStage){0};
    assert(!render(&s,state,up));
    assert(!render(&s,state,(FcmTouch){1090,30,true}) && s.paused);
    assert(!render(&s,state,up) && render(&s,state,up));
    free(state);
    memset(&weather,0,sizeof weather);

    /* Synthetic hard edges distinguish a spatial filter from a tint.
     * Constant fields, adjacent labels and the card must stay unchanged. */
    s=(FcmStage){0};
    assert(fcm_begin(&s,view_frame(a),(FcmInput){.seconds=.1f}));
    fcm_box(&s.canvas,0,0,VIEW_W,VIEW_H,0,0xff0000,0xff0000,1);
    fcm_box(&s.canvas,800,0,400,VIEW_H,0,0x00ffff,0x00ffff,1);
    memcpy(b,a,sizeof a);
    Motion m={.active=GROUND_VIEW,.seen=1u<<GROUND_VIEW};
    assert(motion_reveal(&s,&m,t,EARTH_VIEW,false));
    int middle=265*RASTER_SCALE*RASTER_W+800*RASTER_SCALE;
    assert(a[middle-1]!=b[middle-1] && a[middle]!=b[middle]);
    assert(!changed(0,0,790,VIEW_H) && !changed(810,0,390,VIEW_H));
    assert(!changed(0,0,VIEW_W,62) && !changed(0,473,VIEW_W,67));
    memcpy(a,b,sizeof a);
    s.elapsed=2;
    assert(!motion_reveal(&s,&m,t,EARTH_VIEW,false));
    assert(!motion_reveal(&s,&m,t,GROUND_VIEW,false));
    assert(!motion_reveal(&s,&m,t,EARTH_VIEW,false) && !memcmp(a,b,sizeof a));

    /* Data can arrive after the panel is already visible. Focus just the
     * fresh plot, even if the previous frame followed a long idle period. */
    assert(motion_reveal(&s,&m,t,SIGNAL_WAIT,false));
    memcpy(a,b,sizeof a);
    assert(!motion_reveal(&s,&m,t,SIGNAL_WAIT,false));
    assert(motion_reveal(&s,&m,t,SPECTRUM_VIEW,false));
    assert(changed(790,220,20,20) && !changed(0,0,434,VIEW_H));
    assert(!changed(0,361,VIEW_W,VIEW_H-361));
    s.input.touch=(FcmTouch){800,230,true};
    s.elapsed=.01f;
    memcpy(a,b,sizeof a);
    assert(!motion_reveal(&s,&m,t,SPECTRUM_VIEW,false) && !memcmp(a,b,sizeof a));
    assert(!motion_reveal(&s,&m,t,SIGNAL_WAIT,false));
    assert(!motion_reveal(&s,&m,t,SPECTRUM_VIEW,false));
    fcm_end(&s);
    puts("PASS: startup, live input, reduced motion, spatial focus and one-time entrances");
}

static void scope_touch(FcmStage *s, Scope *scope, Tracking *orbit, Site site, int x, int y, bool down)
{
    weather.request=0;
    FcmInput in={.touch={(uint16_t)x,(uint16_t)y,down}};
    assert(fcm_begin(s,view_frame(a),in));
    scope_view(s,scope,orbit,&weather,site,fcm_theme(s->theme));
    fcm_end(s);
    assert(!s->overflow);
}

static void scope_tap(FcmStage *s, Scope *scope, Tracking *orbit, Site site, int x, int y)
{
    scope_touch(s,scope,orbit,site,x,y,true);
    scope_touch(s,scope,orbit,site,x,y,false);
}

static void scope_controls(void)
{
    FcmStage stage={0};
    Scope v={.window=2};
    Tracking o={.mask=10};
    Site site={34.1182,-118.3003,true};
    memset(&weather,0,sizeof weather);
    scope_touch(&stage,&v,&o,(Site){0},0,0,false);
    assert(o.archive && !o.site.active && v.site.active && !weather.request);
    weather.now=1798336800/60;
    scope_touch(&stage,&v,&o,site,0,0,false);
    assert(v.schedule.count>1 && weather.request==1u<<GP && o.site.active && !o.archive);
    assert(fabs(v.closest-1798357442.3)<1);
    Position q;
    assert(orbit_position(&o.model,v.closest,site,&q) && fabs(q.rate)<.00001);
    assert(fabs(q.el-65.604)<.01 && fabs(q.range-459.963)<.01);
    assert(fabs(tracking_doppler(&o,v.rate[0])-3281.1)<1);
    assert(fabs(tracking_doppler(&o,v.rate[HISTORY])+3282)<1);
    double initial=o.at;
    scope_touch(&stage,&v,&o,site,449,200,true);
    assert(v.cursor==v.begin);
    scope_touch(&stage,&v,&o,site,1199,40,false);
    assert(v.cursor==v.end && !stage.paused && initial==o.at);
    scope_tap(&stage,&v,&o,site,1100,90);
    assert(v.cursor==v.closest);
    scope_tap(&stage,&v,&o,site,287,425);
    assert(tracking_mhz(&o)==437 && fabs(tracking_doppler(&o,v.rate[0])-9834.3)<1);
    scope_tap(&stage,&v,&o,site,912,88);
    assert(v.pass==1 && v.cursor==0 && v.begin==v.schedule.passes[1].rise);
    scope_tap(&stage,&v,&o,site,780,205);
    double pinned=v.cursor;
    weather.now=(unsigned)(v.schedule.passes[0].set/60)+1;
    scope_touch(&stage,&v,&o,site,0,0,false);
    assert(v.pass==0 && v.cursor==pinned && v.begin<pinned && v.end>pinned);
    weather.now=(unsigned)(initial/60);
    scope_tap(&stage,&v,&o,site,135,432);
    assert(o.mask==20 && v.mask==20 && !v.pass);
    scope_tap(&stage,&v,&o,site,150,100);
    assert(o.chooser);
    scope_tap(&stage,&v,&o,site,460,400);
    assert(o.satellite==GOES18 && v.schedule.continuous && v.end-v.begin==86400);
    scope_touch(&stage,&v,&o,(Site){10,50,true},0,0,false);
    assert(!v.schedule.continuous && !v.schedule.count && v.begin==0);
    scope_tap(&stage,&v,&o,site,701,505);
    assert(v.mode==SOLAR && weather.request==((1u<<XRAY)|(1u<<FLARES)));
    unsigned now=weather.now;
    weather.at[XRAY]=weather.at[FLARES]=now;
    for (int i=0; i<15; ++i) weather.flux[359-i]=(unsigned)(100+i);
    weather.flux[200]=12345;
    double flux,avg;
    scope_reading(&weather,SOLAR,now,&flux,&avg);
    assert(flux==100 && avg==107);
    weather.flux[350]=0;
    scope_reading(&weather,SOLAR,now,&flux,&avg);
    assert(flux==100 && isnan(avg));
    scope_reading(&weather,SOLAR,now-9,&flux,&avg);
    assert(isnan(flux) && isnan(avg));
    weather.flares[0]=(Flare){now-90,'C',26};
    weather.flares[1]=(Flare){now-3,'M',13};
    weather.flares[2]=(Flare){now+1,'M',14}; /* beyond the X-ray series */
    weather.flare_count=3;
    scope_tap(&stage,&v,&o,site,284,430);
    assert(v.cursor==(now-3)*60.0);
    scope_tap(&stage,&v,&o,site,284,430);
    assert(v.cursor==(now-90)*60.0);
    scope_tap(&stage,&v,&o,site,120,430);
    assert(v.cursor==(now-159)*60.0);
    scope_tap(&stage,&v,&o,site,975,90);
    assert(!v.window && v.cursor==0);
    scope_tap(&stage,&v,&o,site,449,230);
    assert(v.cursor==(now-59)*60.0);
    scope_tap(&stage,&v,&o,site,1100,30);
    assert(v.cursor==0);
    weather.at[WIND]=now-2;
    weather.at[IMF]=now;
    memset(weather.wind,255,sizeof weather.wind);
    memset(weather.bz,255,sizeof weather.bz);
    weather.wind[355]=4276;
    weather.wind[359]=4105;
    weather.bz[350]=29003;
    weather.bz[359]=30000;
    scope_tap(&stage,&v,&o,site,866,505);
    assert(v.mode==SPACE_WEATHER && weather.request==((1u<<WIND)|(1u<<IMF)));
    scope_tap(&stage,&v,&o,site,120,430);
    assert(v.cursor==(now-6)*60.0);
    scope_tap(&stage,&v,&o,site,273,430);
    assert(v.cursor==(now-9)*60.0);
    memset(&weather,0,sizeof weather);
    puts("PASS: Scope pass geometry, frequency selection, GOES reports, gapped means and UTC-aligned solar wind");
}

static void scope_frames(void)
{
    void *state=calloc(1,fcm_app.state_size);
    assert(state);
    FcmStage s={0};
    const FcmTouch up={0}, cursor={635,210,true};
    weather.now=1798357440/60; /* ISS in view at the public example site. */
    assert(!render(&s,state,(FcmTouch){720,30,true}));
    for (int i=0; i<30 && !s.reused; ++i) render(&s,state,up);
    assert(s.reused && render(&s,state,up));
    ++weather.second;
    assert(!render(&s,state,up) && render(&s,state,up));
    assert(!render(&s,state,cursor) && render(&s,state,cursor));
    ++weather.second;
    assert(render(&s,state,cursor));
    weather.request=0;
    assert(render(&s,state,cursor) && weather.request==1u<<GP);
    fcm_cancel(&s);
    assert(!render(&s,state,up) && render(&s,state,up));
    ++weather.generation;
    assert(!render(&s,state,up) && render(&s,state,up));
    free(state);
    memset(&weather,0,sizeof weather);
    puts("PASS: Scope live UTC tick, retained cursor, cancellation and feed refresh");
}

static void radio_touch(FcmStage *s, SolarRadio *v, int x, int y, bool down)
{
    FcmInput in={.touch={(uint16_t)x,(uint16_t)y,down},.seconds=.1f,.cpu=-1,.ram=-1};
    assert(fcm_begin(s,view_frame(a),in));
    radio_view(s,v,&weather,fcm_theme(0));
    fcm_end(s);
    assert(!s->overflow);
}

static void radio_frames(void)
{
    FcmStage s={0};
    SolarRadio v={.target=1,.gain={1,0}};
    weather.now=29972000;
    radio_touch(&s,&v,0,0,false);
    assert(!v.moving && !v.compare && weather.request==((1u<<SPECTRUM)|(1u<<XRAY)));
    size_t size=radio_packet(SPECTRUM,(weather.now-16)*60000ULL+59000);
    assert(weather_update(&weather,data,size));
    weather.at[XRAY]=weather.now;
    weather.flux[HISTORY-1-9]=503;
    radio_touch(&s,&v,0,0,false);
    assert(v.channel==50 && v.cursor==120 && v.moving && v.compare==weather.now-9);
    /* With matching X-rays, Peak must not put a NO MATCH notice over the button. */
    assert(v.has_peak);
    SolarRadio no_peak=v;
    no_peak.has_peak=false;
    FcmCanvas other;
    assert(fcm_canvas(&other,view_frame(b)));
    memcpy(b,a,sizeof a);
    radio_footer(&s.canvas,&v,fcm_theme(0));
    radio_footer(&other,&no_peak,fcm_theme(0));
    assert(changed(748,485,82,40) && !changed(837,485,109,40));
    radio_touch(&s,&v,0,0,false);
    assert(fabs(v.cursor-120.5)<.001);
    radio_touch(&s,&v,1090,27,true);
    radio_touch(&s,&v,0,0,false);
    assert(s.paused && v.cursor<121 && !v.moving);
    radio_touch(&s,&v,350,420,true);
    radio_touch(&s,&v,40,420,true);
    assert(!v.channel && v.compare==weather.now-9);
    radio_touch(&s,&v,0,0,false);
    radio_touch(&s,&v,336,390,true);
    radio_touch(&s,&v,336,390,true);
    assert(v.channel==1); /* One step per press. */
    radio_touch(&s,&v,0,0,false);
    radio_touch(&s,&v,74,390,true);
    assert(!v.channel);
    radio_touch(&s,&v,0,0,false);
    /* A subpixel-width channel still contributes its peak. No extrapolation
     * across the 2 MHz hole, or into the entirely missing bin 61. */
    RadioChannel *channels=weather.spectra[0].channels;
    channels[59].khz=channels[60].khz-1;
    channels[61].khz=channels[60].khz+1;
    channels[60].peak[230]=213;
    radio_touch(&s,&v,707,505,true);
    radio_touch(&s,&v,0,0,false);
    assert(v.flat);
    int last=361*RASTER_SCALE-1;
    int narrow=last-7500*250*RASTER_SCALE/26875, hole=last-16000*250*RASTER_SCALE/26875;
    assert(a[narrow*RASTER_W+965*RASTER_SCALE]==fcm_rgb565(fcm_theme(0)->highlight));
    assert(a[narrow*RASTER_W+575*RASTER_SCALE]==fcm_rgb565(fcm_theme(0)->background));
    assert(a[hole*RASTER_W+965*RASTER_SCALE]==fcm_rgb565(fcm_theme(0)->background));
    radio_touch(&s,&v,575,300,true);
    assert(v.cursor==61 && !v.compare);
    radio_touch(&s,&v,1199,0,true);
    assert(v.cursor==299 && v.channel==199);
    radio_touch(&s,&v,0,0,false);
    radio_touch(&s,&v,764,504,true);
    radio_touch(&s,&v,0,0,false);
    assert(v.channel==50 && v.cursor==120 && v.compare);
    weather.flux[HISTORY-1-9]=0;
    radio_touch(&s,&v,0,0,false);
    assert(!v.compare);
    radio_touch(&s,&v,510,507,true);
    assert(v.archive && !v.has_peak && !v.compare && weather.request==(1u<<BURST));
    radio_packet(BURST,1716029100387ULL);
    assert(weather_update(&weather,data,size));
    radio_touch(&s,&v,0,0,false);
    assert(v.has_peak && !v.compare && v.cursor==120);
    radio_touch(&s,&v,1126,425,true);
    assert(s.paused && v.cursor==299);
    radio_touch(&s,&v,0,0,false);
    s.paused=false;
    s.speed=4;
    radio_touch(&s,&v,0,0,false);
    assert(fabs(v.cursor-1)<.001);

    void *state=calloc(1,fcm_app.state_size);
    assert(state);
    s=(FcmStage){0};
    const FcmTouch up={0}, cursor={710,425,true};
    render(&s,state,(FcmTouch){595,30,true});
    render(&s,state,up);
    for (int i=0; i<35; ++i) render(&s,state,cursor);
    assert(s.reused && s.paused && render(&s,state,cursor));
    assert(!render(&s,state,(FcmTouch){840,425,true}));
    fcm_cancel(&s);
    assert(!render(&s,state,up) && render(&s,state,up));
    ++weather.generation;
    assert(!render(&s,state,up) && render(&s,state,up));
    weather.now+=60;
    assert(!render(&s,state,up) && weather.request==((1u<<SPECTRUM)|(1u<<XRAY)));
    render(&s,state,(FcmTouch){470,30,true});
    assert(!s.paused); /* replay hold did not freeze Orbit */
    free(state);
    memset(&weather,0,sizeof weather);
    puts("PASS: radio peaks, receiver channels, UTC, cursor, replay, gaps, archive and retained frames");
}

#ifdef FCM_GLOBE_VULKAN
/* Exercise the native dispatch boundary on a host without a Vulkan driver.
 * Return a recognizable disk, or fail after the CPU has drawn the halo. */
struct GlobeGpu {
    bool pending, fail;
    int layer, submissions;
    uint16_t disk[769*769];
};

bool globe_submit(GlobeGpu *gpu, const GlobeParams *p, const Weather *w,
                  const unsigned char land[static 16384])
{
    if (!gpu) return false;
    assert(!gpu->pending && gpu==w->gpu && land);
    assert(p->radius>0 && p->radius<=384 && fabsf(hypotf(p->sine,p->cosine)-1)<.00001f);
    gpu->layer=p->layer;
    gpu->pending=true;
    ++gpu->submissions;
    return true;
}

const uint16_t *globe_finish(GlobeGpu *gpu)
{
    assert(gpu->pending);
    gpu->pending=false;
    return gpu->fail ? NULL : gpu->disk;
}

static void gpu_globe(void)
{
    static GlobeGpu gpu;
    const Site center={35,-100,true};
    FcmCanvas c;
    memset(&weather,0,sizeof weather);
    memset(a,0,sizeof a);
    memset(b,0,sizeof b);
    assert(fcm_canvas(&c,view_frame(a)));
    site_globe(&c,fcm_theme(0),&weather,center,600,270,150);
    weather.gpu=&gpu;
    gpu.fail=true;
    assert(fcm_canvas(&c,view_frame(b)));
    site_globe(&c,fcm_theme(0),&weather,center,600,270,150);
    assert(!gpu.pending && gpu.submissions==1 && gpu.layer==-1 && !memcmp(a,b,sizeof a));
    gpu.fail=false;
    for (int i=0; i<769*769; ++i) gpu.disk[i]=(uint16_t)i;
    memset(b,0,sizeof b);
    site_globe(&c,fcm_theme(0),&weather,center,600,270,150);
    int r=150*RASTER_SCALE;
    for (int y=-r; y<=r; ++y) {
        for (int x=-r; x<=r; ++x) {
            size_t k=(270*RASTER_SCALE+y)*RASTER_W+600*RASTER_SCALE+x;
            if (x*x+y*y<(r-4)*(r-4)) assert(b[k]==gpu.disk[(r+y)*(2*r+1)+r+x]);
            if (x*x+y*y>r*r) assert(b[k]==a[k]);
        }
    }
    void *state=calloc(1,fcm_app.state_size);
    assert(state);
    FcmStage s={0};
    weather.now=29969454;
    const FcmTouch up={0};
    int prior=gpu.submissions;
    assert(!render(&s,state,up) && gpu.submissions==prior); /* flat map */
    assert(!render(&s,state,(FcmTouch){645,505,true}) && gpu.layer==SURFACE);
    assert(!render(&s,state,up) && gpu.submissions==prior+2);
    assert(!render(&s,state,(FcmTouch){850,30,true}) && gpu.layer==SURFACE); /* unloaded */
    weather.at[AURORA]=weather.at[RADIO]=weather.now;
    ++weather.generation;
    assert(!render(&s,state,up) && gpu.layer==AURORA);
    assert(!render(&s,state,(FcmTouch){215,135,true}) && gpu.layer==RADIO);
    weather.now+=16;
    assert(!render(&s,state,up) && gpu.layer==SURFACE); /* stale */
    for (int i=0; i<30 && !s.reused; ++i) render(&s,state,up);
    int before=gpu.submissions;
    assert(s.reused && render(&s,state,up) && !gpu.pending && gpu.submissions==before);
    assert(!render(&s,state,(FcmTouch){145,30,true}) && gpu.submissions==before+1 && gpu.layer==SURFACE);
    assert(!render(&s,state,up) && weather.request==1u<<LAUNCHES);
    before=gpu.submissions;
    assert(!render(&s,state,(FcmTouch){255,30,true}) && gpu.submissions==before+1 && gpu.layer==SURFACE);
    assert(!render(&s,state,up) && weather.request==1u<<DSN);
    free(state);
    memset(&weather,0,sizeof weather);
    puts("PASS: globe dispatch, halo, CPU retry, weather availability and retained frames");
}
#endif

static void hold_frames(void)
{
    const FcmTouch up={0}, run={1090,30,true};
    weather.now=29972000;
    size_t n=radio_packet(SPECTRUM,(weather.now-15)*60000ULL+500);
    assert(weather_update(&weather,data,n));
    for (int page=0; page<2; ++page) {
        void *state=calloc(1,fcm_app.state_size);
        assert(state);
        FcmStage s={0};
        assert(!render(&s,state,(FcmTouch){(uint16_t)(472+126*page),30,true}));
        assert(!render(&s,state,up));
        if (!page) {
            assert(!render(&s,state,(FcmTouch){645,505,true}));
            assert(!render(&s,state,up));
        }
        assert(!render(&s,state,run) && s.paused);
        assert(!render(&s,state,up));
        for (int i=0; i<30 && !s.reused; ++i) render(&s,state,up);
        assert(s.reused && render(&s,state,up));
        memcpy(b,a,sizeof a);
        s.retained=false;
        assert(!render(&s,state,up) && !memcmp(a,b,sizeof a));
        assert(render(&s,state,up));

        /* Playback is paused, but a fling or a gain change still animates. */
        assert(!render(&s,state,(FcmTouch){710,250,true}));
        assert(!render(&s,state,(FcmTouch){850,160,true}));
        assert(!render(&s,state,(FcmTouch){850,160,false}));
        assert(!render(&s,state,up));
        memcpy(b,a,sizeof a);
        assert(!render(&s,state,up) && memcmp(a,b,sizeof a));
        for (int i=0; i<30 && !s.reused; ++i) render(&s,state,up);
        assert(s.reused);
        s.theme=FCM_APOLLO;
        assert(!render(&s,state,up) && render(&s,state,up));
        assert(!render(&s,state,run) && !s.paused);
        assert(!render(&s,state,up));
        /* The manual globe only advances when UTC does. */
        if (!page) ++weather.second;
        assert(!render(&s,state,up));
        free(state);
    }
    memset(&weather,0,sizeof weather);
    puts("PASS: paused frames, globe inertia, gain motion and playback");
}

static void stationary_frames(void)
{
    const FcmTouch up={0}, drag={690,250,true}, moved={755,270,true};
    for (int map=0; map<=1; ++map) {
        void *state=calloc(1,fcm_app.state_size);
        assert(state);
        FcmStage s={0};
        assert(!render(&s,state,(FcmTouch){map?850:358,30,true}));
        for (int i=0; i<30 && !s.reused; ++i) render(&s,state,up);
        assert(s.reused);
        FcmTouch tap=map ? (FcmTouch){710,257,true} : (FcmTouch){740,279,true};
        memcpy(b,a,sizeof a);
        assert(!render(&s,state,tap));
        unsigned request=weather.request;
        weather.request=0;
        assert(render(&s,state,tap) && weather.request==request);
        fcm_cancel(&s);
        assert(!render(&s,state,up) && !memcmp(a,b,sizeof a));
        assert(!render(&s,state,tap) && render(&s,state,tap));
        tap.pressed=false;
        assert(!render(&s,state,tap) && memcmp(a,b,sizeof a));

        assert(!render(&s,state,drag) && render(&s,state,drag));
        if (map) {
            ++weather.generation;
            assert(!render(&s,state,drag) && render(&s,state,drag));
            ++weather.now;
            assert(!render(&s,state,drag) && render(&s,state,drag));
        }
        /* Resting after motion must damp the fling even on reused frames. */
        assert(!render(&s,state,moved) && render(&s,state,moved));
        assert(!render(&s,state,(FcmTouch){moved.x,moved.y,false}));
        assert(render(&s,state,up));
        assert(!render(&s,state,drag) && render(&s,state,drag));
        assert(!render(&s,state,(FcmTouch){moved.x,moved.y,false}));
        if (map) assert(!render(&s,state,up)); /* Flick on finger-up. */
        /* A theme press changes state after most of the frame was drawn. */
        FcmTouch theme={240,505,true};
        assert(!render(&s,state,theme) && !render(&s,state,theme));
        free(state);
    }
    puts("PASS: stationary Sky and Weather contacts, release, cancellation and data refresh");
}

int main(void)
{
    geometry();
    raster_paths();
    clipping_stress();
    events();
    control_icons();
    retained_frames();
    simulation_time();
    products();
    radio_products();
    mission_products();
    tiles();
    if (RASTER_SCALE==2) native_globe();
    astronomy();
    observer_geometry();
    places();
    spin_gestures();
    map_gestures();
    site_controls();
    sky_layers();
    sky_controls();
    orbital_mechanics();
    orbit_controls();
    entrances();
    scope_controls();
    scope_frames();
    radio_frames();
    scene();
#ifdef FCM_GLOBE_VULKAN
    gpu_globe();
#endif
    hold_frames();
    stationary_frames();
    puts("PASS: canvas, clipping, input, inspection, tile deltas, weather grids and Observatory");
    return 0;
}
