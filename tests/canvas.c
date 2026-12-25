#include "tiles.h"
#include "weather.h"
#include <assert.h>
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
    assert(c->left == 0 && c->right == 79 && c->top == 4 && c->bottom == 47);
}

static void geometry(void)
{
    enum { W=81, H=53, S=90 };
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
                assert(y>=4 && y<47 && x<79);
                ++changed;
            }
        }
        for (int x=W; x<S; ++x) assert(a[y*S+x] == 0xf81f);
    }
    for (int x=0; x<W; ++x)
        for (int i=H; i<S; ++i) assert(b[x*S+i] == 0xf81f);
    assert(changed>3000);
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
    assert(!a[0] && a[S]==0x8410 && a[2*S]==0xffff);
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
    assert(fcm_begin(&s,f,input));
    for (int i=0;i<=FCM_STAGE_REGIONS;++i) fcm_region(&s,"over",0,0,1,1);
    fcm_end(&s);
    assert(s.overflow && s.count==FCM_STAGE_REGIONS && !s.selected);
}

static uint16_t a[VIEW_PIXELS], b[VIEW_PIXELS];
static uint8_t data[MAX_FRAME];
static Weather weather;

static void put32(uint8_t *p, unsigned n)
{
    for (int i=0; i<4; ++i) p[i]=(uint8_t)(n>>(24-8*i));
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

static void tiles(void)
{
    for (int i=0; i<VIEW_PIXELS; ++i) a[i]=(uint16_t)(i*13);
    size_t n = encode_tiles(data,a,NULL);
    assert(n==MAX_FRAME && apply_tiles(b,data,n,true) && !memcmp(a,b,sizeof a));
    assert(encode_tiles(data,a,b)==MAP_BYTES && apply_tiles(b,data,MAP_BYTES,false));
    assert(!apply_tiles(b,data,MAP_BYTES,true));
    a[0] ^= 1;
    a[VIEW_W*TILE+TILE] ^= 1;
    a[VIEW_PIXELS-1] ^= 1;
    n = encode_tiles(data,a,b);
    assert(n==MAP_BYTES+3*TILE_BYTES);
    assert(!apply_tiles(b,data,n-1,false) && !apply_tiles(b,data,n+1,false));
    assert(!apply_tiles(b,data,n,true) && b[0]==0);
    data[MAP_BYTES-1] |= 128;
    assert(!apply_tiles(b,data,n,false) && b[0]==0);
    data[MAP_BYTES-1] &= 127;
    assert(apply_tiles(b,data,n,false) && !memcmp(a,b,sizeof a));
}

static void scene(void)
{
    assert(fcm_app.abi==APP_ABI && fcm_app.stage_size==sizeof(FcmStage));
    void *state = calloc(1,fcm_app.state_size);
    assert(state);
    FcmStage s = {0};
    const char *const regions[] = {"Earth","Waterfall","Oscilloscope","Weather map"};
    for (unsigned t=0; t<FCM_THEME_COUNT; ++t) {
        s.theme = t;
        for (int page=0; page<4; ++page) {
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
                    if (!strcmp(s.regions[i].id,regions[page])) found = true;
                assert(found);
                size_t n = encode_tiles(data,a,b);
                assert(apply_tiles(b,data,n,false) && !memcmp(a,b,sizeof a));
            }
        }
    }
    free(state);
}

int main(void)
{
    geometry();
    clipping_stress();
    events();
    products();
    tiles();
    scene();
    puts("PASS: canvas, clipping, input, inspection, tile deltas, weather grids and Observatory");
    return 0;
}
