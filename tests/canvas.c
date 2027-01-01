#include "tiles.h"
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

int main(void)
{
    geometry();
    raster_paths();
    clipping_stress();
    events();
    retained_frames();
    simulation_time();
    tiles();
    puts("PASS: canvas, clipping, input, inspection, frame reuse and Studio tiles");
    return 0;
}
