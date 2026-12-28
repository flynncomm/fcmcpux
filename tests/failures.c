/* Exercise the renderer's own cleanup and retry paths on a real context.
 * No shell or PTY. Fail one API at a time, without changing raylib. */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#include <CoreText/CoreText.h>
#include "require_assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "window.h"
#include <rlgl.h>

enum Fault { OK, FONT_DATA, DESCRIPTOR, FONT, CONTEXT, ATLAS, LABELS, STRING,
             ATTRS, LINE, LAND, LOGO, SHADER, FBO, COLOR, INCOMPLETE,
             QUADS, VAO, VBO, STORAGE };
static enum Fault fault;
static unsigned int framebuffer, texture, map_id, logo_id;
static int loads;
static bool fail_surface, fail_surface_target;
static int surface_targets, surface_allocs;
static size_t surface_bytes;
static RenderTexture2D last_surface_target;
static unsigned panel_array, panel_buffer;
static int panel_uploads, panel_draws;

static unsigned checked_buffer(const void *data, int size, bool dynamic)
{
    if (fault==VBO) return 0;
    if (fault==STORAGE) return panel_buffer=rlLoadVertexBuffer(NULL,0,dynamic);
    ++panel_uploads;
    return rlLoadVertexBuffer(data,size,dynamic);
}

static unsigned int checked_texture(const void *data, int w, int h, int format, int levels)
{
    ++loads;
    if (fault==COLOR || (fault==ATLAS && loads==1) || (fault==LABELS && loads==2)) return 0;
    return texture=rlLoadTexture(data,w,h,format,levels);
}

#define CFDataCreate(...) (fault==FONT_DATA ? NULL : CFDataCreate(__VA_ARGS__))
#define CTFontManagerCreateFontDescriptorFromData(...) (fault==DESCRIPTOR ? NULL : CTFontManagerCreateFontDescriptorFromData(__VA_ARGS__))
#define CTFontCreateWithFontDescriptor(...) (fault==FONT ? NULL : CTFontCreateWithFontDescriptor(__VA_ARGS__))
#define CGBitmapContextCreate(...) (fault==CONTEXT ? NULL : CGBitmapContextCreate(__VA_ARGS__))
#define CFStringCreateWithCharacters(...) (fault==STRING ? NULL : CFStringCreateWithCharacters(__VA_ARGS__))
#define CFDictionaryCreate(...) (fault==ATTRS ? NULL : CFDictionaryCreate(__VA_ARGS__))
#define CTLineCreateWithAttributedString(...) (fault==LINE ? NULL : CTLineCreateWithAttributedString(__VA_ARGS__))
static Texture2D load_asset(const char *path)
{
    bool mark = strstr(path, "/flynn-logo.png") != NULL;
    if (fault == (mark ? LOGO : LAND)) return (Texture2D){0};
    Texture2D image = LoadTexture(path);
    assert(IsTextureValid(image));
    if (mark) logo_id = image.id;
    else map_id = image.id;
    return image;
}
#define LoadTexture load_asset
#define LoadShader(v,f) (fault==SHADER ? (Shader){0} : LoadShader(v,f))
#define rlLoadTexture checked_texture
#define rlLoadFramebuffer() (fault==FBO ? 0 : (framebuffer=rlLoadFramebuffer()))
#define rlFramebufferComplete(id) (fault!=INCOMPLETE && rlFramebufferComplete(id))
#include "examples/type.c"
#define malloc(n) (fault==QUADS ? NULL : malloc(n))
#define rlLoadVertexArray() (fault==VAO ? 0 : (panel_array=rlLoadVertexArray()))
#define rlLoadVertexBuffer checked_buffer
#define rlDrawVertexArray(i,n) (++panel_draws,rlDrawVertexArray(i,n))
#include "examples/grid.c"
#undef rlDrawVertexArray
#undef rlLoadVertexBuffer
#undef rlLoadVertexArray
#undef malloc
static void *surface_malloc(size_t size)
{
    ++surface_allocs;
    surface_bytes=size;
    return fail_surface ? NULL : malloc(size);
}
static RenderTexture2D surface_target(int width, int height)
{
    ++surface_targets;
    if (fail_surface_target) return (RenderTexture2D){0};
    last_surface_target=fcm_target(width,height);
    return last_surface_target;
}
#define fcm_target surface_target
#define malloc(n) surface_malloc(n)
#include "src/surface.c"
#undef malloc
#undef fcm_target
static double frame_time;
static int wakes, closing;
/* Compiled into failure-window.o in place of the four platform calls. */
double test_time(void) { return frame_time; }
bool test_closing(void) { return closing==1; }
int test_glfw_closing(GLFWwindow *w) { (void)w; return closing==2; }
void test_wake(double timeout)
{
    assert(timeout>0 && timeout<=0.017);
    ++wakes;
    frame_time+=wakes==1 ? .002 : timeout;
}

static void pacing(void)
{
    double deadline=0;
    wait_frame(NULL,&deadline);
    assert(wakes==2 && frame_time==deadline && deadline==1./60);
    frame_time+=.003;
    wait_frame(NULL,&deadline);
    assert(wakes==3 && frame_time==deadline && deadline==2./60);
    frame_time+=1;
    wait_frame(NULL,&deadline);
    assert(wakes==3 && frame_time==deadline);
    for(closing=1;closing<=2;++closing) {
        deadline=frame_time;
        wait_frame(NULL,&deadline);
        assert(wakes==3);
    }
    closing=0;
    assert(!shell_ready(NULL));
    GLFWwindow *w=glfwGetCurrentContext();
    assert(w);
    for (closing=1;closing<=2;++closing) assert(!shell_ready(w));
    closing=0;
    puts("PASS: missing and closing windows cannot start a shell");
    puts("PASS: frame deadline survives early and late wakes, rebases on overrun and honors both close flags");
}

static void telemetry(void)
{
    struct if_msghdr2 msgs[3]={0};
    for (int i=0;i<3;++i) {
        msgs[i].ifm_msglen=sizeof(msgs[i]);
        msgs[i].ifm_version=RTM_VERSION;
        msgs[i].ifm_type=RTM_IFINFO2;
        msgs[i].ifm_index=(unsigned short)(200+i);
        msgs[i].ifm_data.ifi_type=IFT_ETHER;
        msgs[i].ifm_flags=IFF_UP|IFF_RUNNING;
        msgs[i].ifm_data.ifi_ibytes=(1ull<<40)+i;
    }
    msgs[1].ifm_flags=IFF_UP;
    Grid g={0};
    assert(links(&g.previous,(unsigned char *)msgs,sizeof(msgs)) && g.previous.count==2);
    assert(g.previous.links[1].index==202);
    Counters current=g.previous;
    current.time=2;
    current.links[0].rx+=4096;
    current.links[1].rx+=2048;
    current.links[1].tx=70;
    assert(link_rates(&g,&current) && g.rx_rate==3072 && g.tx_rate==35);
    assert(!strcmp(rate(g.rx_rate),"3.0 KiB/s") && !strcmp(rate(g.tx_rate),"35 B/s"));
    current.links[0].rx=1;
    assert(!link_rates(&g,&current));
    current=g.previous;
    current.time=1;
    current.links[0].index++;
    assert(!link_rates(&g,&current));
    --current.count;
    assert(!link_rates(&g,&current));
    assert(!links(&(Counters){0},(unsigned char *)msgs,sizeof(msgs)-1));
    msgs[0].ifm_msglen=0;
    assert(!links(&(Counters){0},(unsigned char *)msgs,sizeof(msgs)));
    assert(process_count()>0);
    puts("PASS: live PID count, 64-bit link deltas, down link, reset, interface change and malformed records");
}

static void check_name(CTFontRef face, CFStringRef expected)
{
    CFStringRef name=CTFontCopyPostScriptName(face);
    assert(name && CFEqual(name,expected));
    CFRelease(name);
}

static void fonts(Type *t)
{
    CFStringRef name=caption_text("A\xff" "B");
    assert(name && CFEqual(name,CFSTR("A\\xFFB")));
    CFRelease(name);
    name=caption_text("a\nb\u202Etxt\\c\u2066");
    assert(name && CFEqual(name,CFSTR("a\\u000Ab\\u202Etxt\\\\c\\u2066")));
    CFRelease(name);
    char path[1024];
    memset(path,'M',sizeof(path)-1);
    path[sizeof(path)-1]=0;
    Caption *detail=caption_for(t,path,FCM_SURFACE_MAX);
    assert(detail && detail->texture.width==FCM_SURFACE_MAX);
    Image first=LoadImageFromTexture(detail->texture);
    path[sizeof(path)-2]='W';
    detail=caption_for(t,path,FCM_SURFACE_MAX);
    assert(detail && detail->texture.width==FCM_SURFACE_MAX);
    Image second=LoadImageFromTexture(detail->texture);
    assert(IsImageValid(first) && IsImageValid(second));
    int different=0;
    for (int x=FCM_SURFACE_MAX-32; x<FCM_SURFACE_MAX; ++x)
        for (int y=0; y<TILE_H; ++y)
            different+=GetImageColor(first,x,y).a!=GetImageColor(second,x,y).a;
    assert(different);
    UnloadImage(first);
    UnloadImage(second);
    puts("PASS: visible filename controls, invalid UTF-8 bytes and bounded long path textures");
    check_name(t->ui,CFSTR("ShareTech-Regular"));
    check_name(t->text,CFSTR("Share-Regular"));
    check_name(t->mono,CFSTR("ShareTechMono-Regular"));
    check_name(t->symbols,CFSTR("FuraMonoNer-Regular"));
    assert(!raster(t,&(Glyph){.width=1},UI));
    double pitch=0;
    for(UniChar c=32;c<127;++c) {
        CGGlyph g;
        assert(terminal_face(t,&c)==t->mono && t->advances[c]>0);
        assert(CTFontGetGlyphsForCharacters(t->mono,&c,&g,1));
        CGSize advance;
        CTFontGetAdvancesForGlyphs(t->mono,kCTFontOrientationHorizontal,&g,&advance,1);
        if(c==' ') pitch=advance.width;
        assert(advance.width==pitch && pitch>0 && pitch<=CELL_W);
        assert(raster(t,&(Glyph){.chars={c},.width=1},UI+c-32));
        int ink=0;
        for(int y=0;y<TILE_H;++y) for(int x=0;x<TILE_W;++x) {
            if(!t->mask[y*TILE_W+x]) continue;
            assert(x<CELL_W && y>0 && y<TILE_H-1);
            ++ink;
        }
        assert((ink>0)==(c!=' '));
    }
    upload(t);
    int icons=0;
    for(UniChar c=0xe000;c<=0xf8ff;++c) {
        CGGlyph g;
        if(!CTFontGetGlyphsForCharacters(t->symbols,&c,&g,1)) continue;
        assert(terminal_face(t,&c)==t->symbols);
        ++icons;
    }
    assert(icons==2600);
    unsigned char composed[sizeof(t->mask)];
    assert(raster(t,&(Glyph){.chars={0xe9},.width=1},UI));
    memcpy(composed,t->mask,sizeof(composed));
    assert(raster(t,&(Glyph){.chars={'e',0x301},.width=1},UI+1));
    assert(!memcmp(t->mask,composed,sizeof(composed)));
    assert(raster(t,&(Glyph){.chars={'e'},.width=1},UI+2));
    assert(memcmp(t->mask,composed,sizeof(composed)));
    upload(t);
    printf("PASS: Share, Share Tech, Share Tech Mono; 95 ASCII cells, advance=%.3f, %d private-use symbols\n",
           pitch,icons);
    puts("PASS: composed and decomposed acute accents match and differ from plain e");
}

static void styles(Type *t)
{
    const FcmCell normal={.width=1,.fg=0xffffff,.bg=0,.chars={'I'}};
    FcmCell cells[]={normal,normal,normal,normal,normal};
    cells[1].style=FCM_DIM;
    cells[2].style=FCM_BLINK;
    cells[3].underline=2;
    cells[4].underline=3;
    uint32_t ids[5]={0};
    FcmTermView view={.columns=5,.rows=1,.cells=cells,.ids=ids};
    FcmSurface *s=fcm_surface_create(5,1,CELL_W,CELL_H);
    assert(s && fcm_surface_update(s,ids,5,paint_cells,&(Painter){t,&view})==5);
    Image img=LoadImageFromTexture(s->target.texture);
    assert(IsImageValid(img));
    int lit=0,diff=0;
    for(int y=0;y<CELL_H;++y) for(int x=0;x<CELL_W;++x) {
        int a=GetImageColor(img,x,y).r, b=GetImageColor(img,x+CELL_W,y).r;
        assert(GetImageColor(img,x+2*CELL_W,y).r==a);
        assert(abs(2*b-a)<=2);
        lit+=a>200;
        diff+=GetImageColor(img,x+3*CELL_W,y).r!=GetImageColor(img,x+4*CELL_W,y).r;
    }
    assert(lit && diff);
    printf("PASS: normal and blink match, half-intensity mask, lit=%d underline differences=%d\n",lit,diff);
    UnloadImage(img);
    fcm_surface_destroy(s);
}

static void paint_alpha(void *opaque, FcmRect r, const uint32_t *ids, int count)
{
    if (opaque) DrawRectangle(r.x,r.y,r.width,r.height,BLACK);
    for (int i=0;i<count;++i)
        if (ids[i]) DrawRectangle(r.x+4*i,r.y,4,4,(Color){255,0,0,128});
}

static void alpha_mode(void)
{
    GLint src, dst;
    glGetIntegerv(GL_BLEND_SRC_RGB,&src);
    glGetIntegerv(GL_BLEND_DST_RGB,&dst);
    assert(glIsEnabled(GL_BLEND) && src==GL_SRC_ALPHA && dst==GL_ONE_MINUS_SRC_ALPHA);
}

static void surface_order(void)
{
    surface_targets=surface_allocs=0;
    surface_bytes=0;
    fail_surface_target=true;
    assert(!fcm_surface_create(16384,16384,1,1));
    fail_surface_target=false;
    assert(surface_targets==1 && surface_allocs==0 && surface_bytes==0);

    surface_targets=surface_allocs=0;
    last_surface_target=(RenderTexture2D){0};
    fail_surface=true;
    assert(!fcm_surface_create(4,3,2,2));
    fail_surface=false;
    assert(surface_targets==1 && surface_allocs==1 && surface_bytes);
    assert(last_surface_target.id && last_surface_target.texture.id);
    assert(!glIsFramebuffer(last_surface_target.id));
    assert(!glIsTexture(last_surface_target.texture.id));
    printf("PASS: target rejection allocates 0 surface bytes; allocation failure releases target\n");
}

static void surface_state(void)
{
    for (int layer=0;layer<2;++layer) {
        FcmSurface *s=layer ? fcm_surface_create_layer(2,2,4,4) : fcm_surface_create(2,2,4,4);
        RenderTexture2D dst=fcm_target(8,8);
        assert(s && dst.id);
        uint32_t ids[]={1,1,1,1};
        for (int step=0;step<3;++step) {
            if (step==2) ids[1]=0;
            BeginBlendMode(BLEND_ADDITIVE);
            rlDisableColorBlend();
            rlEnableScissorTest();
            rlScissor(0,0,1,1);
            int n=fcm_surface_update(s,ids,4,paint_alpha,layer ? NULL : s);
            if (step==1) {
                assert(!n && glIsEnabled(GL_SCISSOR_TEST) && !glIsEnabled(GL_BLEND));
                continue;
            }
            assert(n==(step==0 ? 4 : 1) && !glIsEnabled(GL_SCISSOR_TEST));
            alpha_mode();
            Image img=LoadImageFromTexture(s->target.texture);
            assert(IsImageValid(img));
            for (int y=0;y<8;++y) for (int x=0;x<8;++x) {
                Color p=GetImageColor(img,x,y);
                int red=ids[2*(y<4)+x/4] ? 128 : 0;
                assert(p.r==red && !p.g && !p.b && p.a==(layer ? red : 255));
            }
            UnloadImage(img);
        }
        BeginTextureMode(dst);
        ClearBackground((Color){0,0,255,255});
        BeginBlendMode(BLEND_ADDITIVE);
        rlEnableScissorTest();
        rlScissor(0,0,4,8);
        fcm_surface_draw(s,0,0);
        rlDrawRenderBatchActive();
        alpha_mode();
        assert(glIsEnabled(GL_SCISSOR_TEST));
        rlDisableScissorTest();
        EndTextureMode();
        Image img=LoadImageFromTexture(dst.texture);
        assert(IsImageValid(img));
        for (int y=0;y<8;++y) for (int x=0;x<8;++x) {
            Color p=GetImageColor(img,x,y);
            if (x>=4) assert(!p.r && p.b==255);
            else assert(p.r==128 && (layer ? p.b==127 : !p.b));
        }
        UnloadImage(img);
        UnloadRenderTexture(dst);
        fcm_surface_destroy(s);
    }
    puts("PASS: opaque and transparent updates, partial clears, no-op state and destination clipping");
}

static Image panel_image(RenderTexture2D dst, const FcmLayout *l, PanelMesh *mesh, int scale)
{
    BeginTextureMode(dst);
    ClearBackground(ground);
    rlScalef(scale,scale,1);
    DrawRectangle(0,0,64,64,amber); /* Pending draw must stay behind the panels. */
    if (mesh) {
        draw_plates(mesh,l);
        GLint array, shader, texture_id;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&array);
        glGetIntegerv(GL_CURRENT_PROGRAM,&shader);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture_id);
        assert(!array && !shader && !texture_id && glGetError()==GL_NO_ERROR);
    } else plates(NULL,l);
    DrawRectangle(27,16,4,5,cyan);
    EndTextureMode();
    Image image=LoadImageFromTexture(dst.texture);
    assert(IsImageValid(image) && image.format==PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    return image;
}

static void panel_cache(Type *t)
{
    Texture2D saved=GetShapesTexture();
    Rectangle source=GetShapesTextureRectangle();
    Grid *g=grid_create(t);
    FcmUi *ui=fcm_create();
    RenderTexture2D dst=fcm_target(2720,1700);
    assert(g && ui && dst.id && GetShapesTexture().id==rlGetTextureIdDefault());
    const FcmLayout *l=fcm_layout(ui,1360,850);
    assert(l);
    Image ref=panel_image(dst,l,NULL,2);
    size_t bytes=(size_t)ref.width*ref.height*4;
    for (fault=QUADS;fault<=STORAGE;++fault) {
        Image fallback=panel_image(dst,l,&g->mesh,2);
        assert(!memcmp(ref.data,fallback.data,bytes));
        assert(!g->mesh.vao && !g->mesh.vbo && !panel_uploads && !panel_draws);
        if (fault>=VBO) assert(panel_array && !glIsVertexArray(panel_array));
        if (fault==STORAGE) assert(panel_buffer && !glIsBuffer(panel_buffer));
        UnloadImage(fallback);
    }
    fault=OK;
    for (int pass=0;pass<3;++pass) {
        if (pass==2) {
            UnloadImage(ref);
            ref=panel_image(dst,l,NULL,1);
        }
        Image actual=panel_image(dst,l,&g->mesh,pass==2 ? 1 : 2);
        assert(!memcmp(ref.data,actual.data,bytes));
        assert(panel_uploads==1 && panel_draws==pass+1);
        UnloadImage(actual);
    }
    UnloadImage(ref);
    /* The same layout pointer is reused. Exercise the real application
     * entry point, including a layout larger than the first vertex buffer. */
    const FcmLayout *next=fcm_layout(ui,1856,1130);
    assert(next);
    grid_update(g,(GridInfo){.cols=145,.rows=33,.lab=true});
    for (int pass=0;pass<2;++pass) {
        BeginTextureMode(dst);
        ClearBackground(ground);
        grid_panels(g,next,false);
        EndTextureMode();
        assert(panel_uploads==2 && panel_draws==4+pass);
    }
    next=fcm_layout(ui,8192,4096);
    assert(next);
    ref=panel_image(dst,next,NULL,1);
    Image large=panel_image(dst,next,&g->mesh,1);
    assert(g->mesh.vertices>1024*6 && !memcmp(ref.data,large.data,bytes));
    UnloadImage(large);
    UnloadImage(ref);
    unsigned vao=g->mesh.vao, vbo=g->mesh.vbo;
    assert(glIsVertexArray(vao) && glIsBuffer(vbo));
    grid_destroy(g);
    assert(!glIsVertexArray(vao) && !glIsBuffer(vbo));
    Rectangle restored=GetShapesTextureRectangle();
    assert(GetShapesTexture().id==saved.id && !memcmp(&restored,&source,sizeof(source)));
    UnloadRenderTexture(dst);
    fcm_destroy(ui);
    puts("PASS: panel pixels, one draw per frame, one upload per layout, fallback, retry and cleanup");
}

/* Compare cached coverage against drawing the glyph masks straight onto the
 * destination. Allow one unit of RGB rounding for the 8-bit intermediate. */
static void layers(Type *t)
{
    enum { N=6, W=N*CELL_W };
    fail_surface=true;
    assert(!fcm_surface_create_layer(N,1,CELL_W,CELL_H));
    fail_surface=false;
    FcmSurface *s=fcm_surface_create_layer(N,1,CELL_W,CELL_H);
    RenderTexture2D dst=fcm_target(W,2*CELL_H);
    assert(s && dst.id);
    FcmCell cells[N];
    for (int i=0;i<N;i++) cells[i]=(FcmCell){.width=1,.chars={'M'},.fg=0xaacfd1,
                                              .bg=0x05080d,.style=FCM_DEFAULT_BG};
    cells[1].style|=FCM_DIM;
    cells[2].style=0;
    cells[3].style=FCM_BOLD;
    cells[3].bg=0x274049;
    cells[4].cursor=FCM_CURSOR_BLOCK;
    cells[5].underline=3;
    uint32_t ids[N]={0};
    FcmTermView v={.columns=N,.rows=1,.cells=cells,.ids=ids};
    Painter p={t,&v};
    assert(fcm_surface_update(s,ids,N,paint_cells,&p)==N);
    Image layer=LoadImageFromTexture(s->target.texture);
    assert(IsImageValid(layer));
    int clear=0, edges=0, ink=0, peak=0;
    for (int y=0;y<CELL_H;y++) for (int x=0;x<W;x++) {
        Color pixel=GetImageColor(layer,x,y);
        if (x/CELL_W>=2 && x/CELL_W<=4) assert(pixel.a==255);
        if (!pixel.a) {
            assert(!pixel.r && !pixel.g && !pixel.b);
            ++clear;
        } else if (pixel.a<255) {
            assert(pixel.r<=pixel.a && pixel.g<=pixel.a && pixel.b<=pixel.a);
            ++edges;
        } else if (x<CELL_W) ++ink;
    }
    UnloadImage(layer);
    assert(clear && ink && edges);
    Color backgrounds[]={ground, {16,59,88,255}, {201,100,10,255}};
    for (size_t i=0;i<sizeof(backgrounds)/sizeof(*backgrounds);++i) {
        BeginTextureMode(dst);
        ClearBackground(backgrounds[i]);
        fcm_surface_draw(s,0,0);
        paint_cells(&p,(FcmRect){0,CELL_H,W,CELL_H},ids,N);
        EndTextureMode();
        Image img=LoadImageFromTexture(dst.texture);
        assert(IsImageValid(img));
        for (int y=0;y<CELL_H;y++) for (int x=0;x<W;x++) {
            Color a=GetImageColor(img,x,y), b=GetImageColor(img,x,y+CELL_H);
            int diff[]={abs(a.r-b.r),abs(a.g-b.g),abs(a.b-b.b)};
            for (int k=0;k<3;k++) {
                if (diff[k]>peak) peak=diff[k];
                assert(diff[k]<=1);
            }
        }
        UnloadImage(img);
    }
    printf("PASS: layer allocations, transparent=%d edges=%d, %d direct glyph comparisons, max RGB delta=%d\n",
           clear,edges,3*W*CELL_H,peak);
    UnloadRenderTexture(dst);
    fcm_surface_destroy(s);
}

int main(void)
{
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(640,320,"FCMCPUx / expected initialization errors / no shell");
    assert(IsWindowReady() && !grid_create(NULL));
    for(fault=FONT_DATA;fault<=LABELS;fault++) {
        loads=0; texture=0;
        assert(!type_create());
        assert(!texture || !glIsTexture(texture));
    }
    fault=OK;
    Type *t=type_create();
    assert(t);
    FcmCell cell={.width=1,.chars={'T'}};
    for(fault=STRING;fault<=LINE;fault++)
        assert(!glyph(t,&cell).width && !type_uploads(t));
    for(fault=LAND;fault<=INCOMPLETE;fault++) {
        framebuffer=texture=map_id=logo_id=0;
        assert(!grid_create(t));
        assert((fault==LAND || map_id) && (fault==LOGO || logo_id));
        assert(!glIsTexture(map_id) && !glIsTexture(logo_id));
        assert((!framebuffer || !glIsFramebuffer(framebuffer)) && (!texture || !glIsTexture(texture)));
    }
    fault=OK;
    fonts(t);
    telemetry();
    pacing();
    Console c={.session.master=-1};
    FcmSurface *s=NULL;
    FcmRect panel={0,0,512,256};
    assert(resize(&c,&s,panel) && fcm_terminal_feed(c.term,"T",1));
    FcmSurface *previous=s;
    panel.width+=64;
    for(fault=FBO;fault<=INCOMPLETE;fault++) {
        assert(!resize(&c,&s,panel) && s==previous && !fcm_terminal_failed(c.term));
        assert(fcm_terminal_view(c.term,true)->cells[0].chars[0]=='T');
    }
    fault=OK;
    assert(resize(&c,&s,panel) && s!=previous);
    fcm_surface_destroy(s);
    fcm_terminal_destroy(c.term);
    styles(t);
    surface_order();
    surface_state();
    layers(t);
    panel_cache(t);
    type_destroy(t);
    CloseWindow();
    puts("PASS: font, mask, rasterizer, asset, shader and framebuffer failures; successful resize retry");
}
