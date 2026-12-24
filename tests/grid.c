/* Composition at 2x and pixel-to-cell mapping at 1x and 2x. No PTY. */
#include "dashboard.h"
#include <rlgl.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef NDEBUG
#error "The tests require assertions"
#endif

static void layout(void)
{
    FcmUi *ui = fcm_create();
    assert(ui);
    FcmRect area = fcm_layout(ui, 1856, 1130)->panels[FCM_TERMINAL];
    assert((area.width - 16) * SCALE / CELL_W == 145);
    assert((area.height - 66) * SCALE / CELL_H == 33);
    int cols, rows;
    grid_dimensions(fcm_layout(ui, 32768, 32768)->panels[FCM_TERMINAL], &cols, &rows);
    assert(cols <= FCM_MAX_COLS && rows <= FCM_MAX_ROWS &&
           cols * CELL_W <= FCM_SURFACE_MAX && rows * CELL_H <= FCM_SURFACE_MAX);
    FcmRect small = fcm_layout(ui, 1080, 720)->panels[FCM_FILES];
    FcmRect large = fcm_layout(ui, 1360, 850)->panels[FCM_FILES];
    int top = scroll_top(0, 40, small.width/85, (small.height-68)/68, -1);
    assert(top == 5 && large.width/85 == 7);
    assert(scroll_top(top, 40, large.width/85, (large.height-68)/68, 1) == 0);
    int cases = 0;
    for (int n = 0; n <= 100; ++n)
        for (int first = 0; first <= 100; ++first)
            for (int cols = 4; cols <= 10; ++cols)
                for (int rows = 1; rows <= 4; ++rows)
                    for (int step = -1; step <= 1; ++step) {
                        int result = scroll_top(first, n, cols, rows, step);
                        assert(result >= 0 && result <= n && result % cols == 0);
                        assert(!result || result + (rows-1)*cols <= n);
                        ++cases;
                    }
    printf("PASS: 145x33 layout, file offset 0 -> 5 -> 0, %d scroll cases\n", cases);
    fcm_destroy(ui);
}

static void discard(const char *bytes, size_t n, void *user)
{
    (void)bytes; (void)n; (void)user;
}

/* The badge keeps its dark backing. Compare the full 32 x 32 mark against
 * the original PNG on that gradient, independent of the new frame geometry. */
static void branding(Grid *g)
{
    FcmUi *ui = fcm_create();
    Texture2D mark = LoadTexture(TextFormat("%sgrid/flynn-logo.png", GetApplicationDirectory()));
    assert(ui && IsTextureValid(mark) && mark.width == 256 && mark.height == 256);
    GenTextureMipmaps(&mark);
    SetTextureFilter(mark, TEXTURE_FILTER_TRILINEAR);
    const int sizes[][2] = {{920,620}, {1080,720}, {1280,800}, {1360,850}, {1856,1130}};
    int compared = 0;
    for (size_t i = 0; i < sizeof(sizes)/sizeof(*sizes); ++i) {
        const FcmLayout *l = fcm_layout(ui, sizes[i][0], sizes[i][1]);
        assert(l);
        FcmRect r = l->panels[FCM_SYSTEM];
        grid_update(g, (GridInfo){.lab = i == 0 || i == 2});
        BeginDrawing();
        ClearBackground(BLACK);
        grid_panels(g, l, false);
        rlDrawRenderBatchActive();
        Image actual = LoadImageFromScreen();
        DrawRectangleGradientV(r.x,r.y,r.width,r.height,(Color){10,29,40,255},(Color){5,14,22,255});
        DrawTextureEx(mark,(Vector2){r.x+9,r.y+1},0,1.f/8,WHITE);
        rlDrawRenderBatchActive();
        Image expected = LoadImageFromScreen();
        EndDrawing();
        assert(IsImageValid(actual) && IsImageValid(expected));
        assert(actual.width == GetScreenWidth()*SCALE && expected.width == actual.width);
        int cyan_pixels = 0, orange_pixels = 0, letters = 0;
        for (int y = (r.y+1)*SCALE; y < (r.y+33)*SCALE; ++y) {
            for (int x = (r.x+9)*SCALE; x < (r.x+41)*SCALE; ++x) {
                Color a = GetImageColor(actual,x,y), b = GetImageColor(expected,x,y);
                assert(!memcmp(&a,&b,sizeof(a)));
                cyan_pixels += a.b > 180 && a.g > 160 && a.r < 120;
                orange_pixels += a.r > 190 && a.b < 150;
                ++compared;
            }
            /* Exclude the reflective upper rail from the wordmark bounds. */
            if (y < (r.y+7)*SCALE || y >= (r.y+28)*SCALE) continue;
            for (int x = (r.x+42)*SCALE; x < (r.x+r.width)*SCALE; ++x) {
                Color a = GetImageColor(actual,x,y);
                if (a.r > 140 && a.g > 180 && a.b > 180) {
                    assert(x >= (r.x+46)*SCALE && x < (r.x+r.width-6)*SCALE);
                    ++letters;
                }
            }
        }
        assert(cyan_pixels && orange_pixels && letters);
        UnloadImage(actual);
        UnloadImage(expected);
    }
    printf("PASS: FLYNNCOMM logo, %d exact pixels across five layouts\n",compared);
    UnloadTexture(mark);
    fcm_destroy(ui);
}

static bool rgb(Color a, Color b)
{
    return a.r==b.r && a.g==b.g && a.b==b.b;
}

/* Render the chrome alone over a color that cannot be mistaken for glass
 * or a terminal cell. Check the free space before composing the layers. */
static void frames(Type *t, Grid *g)
{
    const Color clear = {73, 15, 71, 255};
    const struct { int width, height; const char *text; bool warning; } cases[] = {
        {920,620,"RESIZE DEFERRED",true},
        {1000,660,"PASTE REJECTED",true},
        {1000,660,"CTRL SHIFT  C V H L P",false},
        {1280,800,"COPIED",false}
    };
    FcmUi *ui=fcm_create();
    assert(ui);
    size_t untouched=0, corners=0;
    for (size_t i=0;i<sizeof(cases)/sizeof(*cases);++i) {
        const FcmLayout *l=fcm_layout(ui,cases[i].width,cases[i].height);
        assert(l && l->width<=GetScreenWidth() && l->height<=GetScreenHeight());
        FcmRect c=l->panels[FCM_TERMINAL];
        int cols,rows;
        grid_dimensions(c,&cols,&rows);
        FcmRect a=grid_area(c,cols,rows);
        const char *text=cases[i].text;
        bool warning=cases[i].warning;
        grid_update(g,(GridInfo){.cols=cols,.rows=rows,.lab=i==0,.notice=text,.warning=warning});
        BeginDrawing();
        ClearBackground(clear);
        grid_panels(g,l,false);
        rlDrawRenderBatchActive();
        Image image=LoadImageFromScreen();
        EndDrawing();
        assert(IsImageValid(image) && image.width==GetScreenWidth()*SCALE &&
               image.height==GetScreenHeight()*SCALE && image.format==PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        const Color *pixels=image.data;
        for (int y=0;y<rows*CELL_H;y++) {
            int at=(a.y*SCALE+y)*image.width+a.x*SCALE;
            for (int x=0;x<cols*CELL_W;x++) assert(rgb(pixels[at+x],clear));
            untouched+=(size_t)cols*CELL_W;
        }
        for (int j=0;j<FCM_PANEL_COUNT;j++) {
            FcmRect p=l->panels[j];
            for (int side=0;side<2;side++) for (int end=0;end<2;end++) {
                int x=p.x+(side ? p.width-2 : 1), y=p.y+(end ? p.height-2 : 1);
                assert(rgb(GetImageColor(image,x*SCALE,y*SCALE),clear));
                ++corners;
            }
            int lights=0;
            for (int x=p.x+15;x<p.x+p.width-15;x++) {
                Color dot=GetImageColor(image,x*SCALE,(p.y+3)*SCALE);
                lights+=dot.g>200 && dot.b>230;
            }
            assert(lights>20);
        }
        /* Each nonspace glyph must have a bright pixel in the right hue
         * inside its own advance. The message must clear the title and GRID. */
        int right=c.x+c.width-96, start=right-12-(int)ceilf(label_width(t,text,14));
        assert(start-30>c.x+245);
        float pen=(float)start;
        for (;*text;text++) {
            char ch[]={*text,0};
            float next=pen+label_width(t,ch,14);
            int lit=0;
            for (int y=(c.y+10)*SCALE;y<(c.y+24)*SCALE;y++) {
                for (int x=(int)(pen*SCALE);x<(int)(next*SCALE);x++) {
                    Color p=pixels[y*image.width+x];
                    lit+=warning ? p.r>190 && p.g>110 && p.b<110 : p.g>160 && p.b>190 && p.r<120;
                }
            }
            assert((*text==' ')==(lit==0));
            pen=next;
        }
        UnloadImage(image);
    }
    printf("PASS: %zu frame corners, %zu untouched terminal pixels, warning and status labels\n",
           corners,untouched);
    fcm_destroy(ui);
}

static Image frame(Grid *g, FcmSurface *s, FcmRect r, FcmSpan selected)
{
    assert(!WindowShouldClose() && !IsWindowHidden() && !IsWindowMinimized());
    BeginDrawing();
    ClearBackground(ground);
    grid_present(g, s, r, selected);
    rlDrawRenderBatchActive();
    Image pixels = LoadImageFromScreen();
    EndDrawing();
    assert(IsImageValid(pixels) && pixels.width == GetRenderWidth() &&
           pixels.height == GetRenderHeight() &&
           pixels.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    return pixels;
}

static void stripes(void *user, FcmRect r, const uint32_t *ids, int n)
{
    (void)user; (void)ids;
    for (int i = 0; i < n; ++i)
        DrawRectangle(r.x + i*CELL_W, r.y, CELL_W, CELL_H, (Color){i,53,39,255});
}

/* Check the default foreground against every background sample, including
 * the reflections at the vanishing point. ANSI colors are application data. */
static double contrast(Image sky, FcmRect r, int width)
{
    double linear[256], brightest = 0;
    for (int i = 0; i < 256; ++i) {
        double c = i / 255.;
        linear[i] = c <= .04045 ? c / 12.92 : pow((c + .055) / 1.055, 2.4);
    }
    for (int y = 0; y < r.height*SCALE; ++y) {
        Color *row = (Color *)sky.data + (r.y*SCALE+y)*sky.width + r.x*SCALE;
        for (int x = 0; x < width; ++x) {
            Color p = row[x];
            double l = .2126*linear[p.r] + .7152*linear[p.g] + .0722*linear[p.b];
            if (l > brightest) brightest = l;
        }
    }
    double fg = .2126*linear[170] + .7152*linear[207] + .0722*linear[209];
    return (fg+.05)/(brightest+.05);
}

static void towers(Grid *g)
{
    assert(grid_height((GridLot){.value=16})==
           grid_height((GridLot){.value=1048576,.bytes=true}));
    assert(grid_height((GridLot){.value=UINT32_MAX})==
           grid_height((GridLot){.value=UINT64_MAX,.bytes=true}));
    FcmRect r=grid_area((FcmRect){0,0,1280,800},99,20);
    grid_update(g,(GridInfo){.cols=99,.rows=20});
    GridLot lots[GRID_TOWERS];
    for (int i=0;i<GRID_TOWERS;++i)
        lots[i]=(GridLot){.value=(1ull<<i)-1,.seed=1177u*i+1,.partial=i==2};
    const int sizes[]={0,1,2,7,GRID_TOWERS};
    size_t samples=0;
    for (size_t i=0;i<sizeof sizes/sizeof *sizes;++i) {
        int n=sizes[i], first=n==GRID_TOWERS ? 9 : 0;
        grid_city(g,lots,first,n+first);
        Image a=frame(g,NULL,r,(FcmSpan){0});
        double city_contrast=contrast(a,r,99*CELL_W);
        assert(city_contrast>=4.5);
        grid_city(g,lots,first,n+first);
        Image b=frame(g,NULL,r,(FcmSpan){0});
        assert(!memcmp(a.data,b.data,(size_t)a.width*a.height*sizeof(Color)));
        UnloadImage(b);
        int found=0, heights[GRID_TOWERS]={0};
        for (int x=r.x;x<r.x+r.width;++x) {
            for (int y=r.y;y<r.y+r.height;++y) {
                int slot=grid_pick(g,r,99,(Vector2){x,y});
                if (slot<0) continue;
                slot-=first;
                assert(slot>=0 && slot<n && (slot==found || slot==found-1));
                if (slot==found) ++found;
                int h=r.y+r.height-y;
                if (h>heights[slot]) heights[slot]=h;
                ++samples;
                break;
            }
        }
        assert(found==n);
        for (int j=1;j<n;++j) assert(heights[j]>heights[j-1]);
        if (n) {
            grid_focus(g,first,"folder",false);
            b=frame(g,NULL,r,(FcmSpan){0});
            assert(memcmp(a.data,b.data,(size_t)a.width*a.height*sizeof(Color)));
            double focused=contrast(b,r,99*CELL_W);
            printf("towers=%d minimum default contrast=%.6f focused=%.6f\n",n,city_contrast,focused);
            assert(focused>=4.5);
            UnloadImage(b);
        }
        if (n==7) {
            /* Same lots, two different overlapping 32-folder ranges. */
            GridLot page[GRID_TOWERS];
            for (int j=0;j<GRID_TOWERS;++j) page[j]=lots[j];
            grid_city(g,page,0,GRID_TOWERS+1);
            Image before=frame(g,NULL,r,(FcmSpan){0});
            page[GRID_TOWERS-1].value=1;
            grid_city(g,page,1,GRID_TOWERS+1);
            Image after=frame(g,NULL,r,(FcmSpan){0});
            for (int y=r.y*SCALE;y<(r.y+r.height)*SCALE;++y)
                assert(!memcmp((Color*)before.data+y*before.width+r.x*SCALE,
                               (Color*)after.data+y*after.width+r.x*SCALE,1500*sizeof(Color)));
            assert(memcmp(before.data,after.data,(size_t)before.width*before.height*sizeof(Color)));
            UnloadImage(before);
            UnloadImage(after);
            puts("PASS: first 1500 columns unchanged when the largest neighbor leaves the range");
        }
        UnloadImage(a);
    }
    printf("PASS: zero, one, two, seven and 32 directories; %zu picked columns in order, "
           "measured heights, stable frames, locator contrast\n",samples);
    grid_city(g,lots,0,7);
}

static void check(Type *t, Grid *g, int cols, int rows, int scale)
{
    FcmSurface *s = fcm_surface_create_layer(cols, rows, CELL_W, CELL_H);
    FcmTerminal *term = fcm_terminal_create(cols, rows, discard, NULL);
    assert(s && term);
    FcmRect r = grid_area((FcmRect){0,0,1280,800}, cols, rows);
    int count = cols*rows;
    const FcmTermView *v = fcm_terminal_view(term, true);
    assert(v && fcm_surface_update(s, v->ids, count, stripes, NULL) == count);
    grid_update(g, (GridInfo){.cols=cols, .rows=rows, .painted=count});
    const FcmSpan none = {0};
    Image pitch = frame(g, s, r, none);
    int width = cols*CELL_W*scale/SCALE;
    for (int x = 0; x < width; ++x) {
        int stripe = (2*x+1)/(scale*CELL_W);
        for (int y = 0; y < r.height*scale; ++y) {
            Vector2 point = {r.x+(x+.5f)/scale, r.y+(y+.5f)/scale};
            assert(GetImageColor(pitch, r.x*scale+x, r.y*scale+y).r == stripe);
            assert(grid_cell(v,r,point) == (2*y+1)/(scale*CELL_H)*cols+stripe);
        }
    }
    for (int i = 0; i < cols; ++i)
        assert(grid_cell(v,r,(Vector2){r.x+i*(float)CELL_W/SCALE,r.y}) == i);
    assert(grid_cell(v,r,(Vector2){r.x-.25f,r.y}) == -1);
    assert(grid_cell(v,r,(Vector2){r.x,r.y-.25f}) == -1);
    assert(grid_cell(v,r,(Vector2){r.x+cols*(float)CELL_W/SCALE,r.y}) == -1);
    assert(grid_cell(v,r,(Vector2){r.x,r.y+r.height}) == -1);
    assert(grid_cell(v,r,(Vector2){NAN,r.y}) == -1);
    assert(rgb(GetImageColor(pitch, r.x*scale+width, r.y*scale+3), ground));
    /* A one-cell highlight must tint precisely the same columns as the
     * corresponding painted stripe at a half-point boundary. */
    Image selection = frame(g, s, r, (FcmSpan){1,2});
    for (int x = 0; x < width; ++x) {
        int px = r.x*scale+x, py = r.y*scale+3;
        Color a = GetImageColor(pitch,px,py), b = GetImageColor(selection,px,py);
        assert((a.g != b.g) == (a.r == 1));
    }
    UnloadImage(selection);
    UnloadImage(pitch);
    printf("PASS: %dx %dx%d pixel centers, selection edges and padding\n",scale,cols,rows);
    if (scale == 1) {
        fcm_surface_destroy(s);
        fcm_terminal_destroy(term);
        return;
    }
    fcm_surface_invalidate(s);
    Image sky = frame(g, NULL, r, none);
    double ratio = contrast(sky, r, cols*CELL_W);
    assert(ratio >= 4.5);
    int top = r.height*SCALE - (cols*CELL_W*5 + 9)/18; /* 640 / 2304 = 5/18 */
    for (int x = 0; x < cols*CELL_W; ++x)
        assert(rgb(GetImageColor(sky,r.x*SCALE+x,r.y*SCALE+(top>0?top:0)), ground));
    for (int y = 0; y < rows*CELL_H; ++y)
        assert(rgb(GetImageColor(sky,r.x*SCALE+cols*CELL_W,r.y*SCALE+y), ground));
    char *filled = malloc((size_t)count + 1);
    assert(filled);
    memset(filled, 'M', count);
    filled[count] = 0;
    const char *steps[] = {
        "fc> Hello, 中\r\n", "\033[999;1Hbottom", "", /* blink off */
        "\033[6 q\033[999;10H", "\033[4 q", "\033[?25l",
        "\033[H\033[2J", filled, "\r\nscroll\r\nnext", NULL, /* history */
        "\033[?1049h\033[Halt\033[999;1H\033[4m   \033[0m",
        "\033[?1049l\033[999;1H\033[48;2;5;8;13mopaque  \033[49m透 \033[7m INVERSE \033[0m"
        "\033[48;2;39;64;73m  True color  \033[0m\033[41m   \033[0m\033[4munder\033[0m",
        "\033[999;1H\033[K\033[?25h\033[2 q", "\033[2J\033[H"
    };
    size_t fixed = 0, protected = 0, redraw = 0, selection_pixels = 0;
    for (size_t i = 0; i < sizeof(steps)/sizeof(*steps); ++i) {
        const char *bytes = steps[i];
        if (bytes) assert(fcm_terminal_feed(term, bytes, strlen(bytes)));
        else fcm_terminal_scroll(term, 1);
        v = fcm_terminal_view(term, i != 2);
        assert(v && (bytes || v->offset));
        if (i == 7) for (int j = 0; j < count; ++j) assert(v->cells[j].chars[0] == 'M');
        if (i == 10) assert(v->alternate && v->cursor_row < 0);
        FcmSpan selected = i == 8 ? (FcmSpan){count-2*cols+1, count-3} : none;
        Painter p = {t, v};
        int painted = fcm_surface_update(s, v->ids, count, paint_cells, &p);
        assert(painted >= 0);
        grid_update(g, (GridInfo){.cols=cols, .rows=rows, .painted=painted,
                                  .alternate=v->alternate, .offset=v->offset});
        Image scene = frame(g, s, r, selected);
        grid_toggle_horizon(g);
        assert(fcm_surface_update(s, v->ids, count, paint_cells, &p) == 0);
        Image plain = frame(g, s, r, selected);
        grid_toggle_horizon(g);
        fcm_surface_invalidate(s);
        assert(fcm_surface_update(s, v->ids, count, paint_cells, &p) == count);
        Image fresh = frame(g, s, r, selected);
        size_t visible = 0;
        for (int y = 0; y < rows*CELL_H; ++y) {
            int start = (r.y*SCALE+y)*scene.width + r.x*SCALE;
            const Color *a = (Color *)scene.data + start, *b = (Color *)plain.data + start;
            const Color *bg = (Color *)sky.data + start;
            assert(!memcmp(a, (Color *)fresh.data+start, cols*CELL_W*sizeof(Color)));
            redraw += cols*CELL_W;
            for (int x = 0; x < cols*CELL_W; ++x) {
                size_t j = y/CELL_H*cols + x/CELL_W;
                const FcmCell *c = &v->cells[j];
                bool marked = j >= selected.first && j < selected.end;
                bool cursor = c->cursor == FCM_CURSOR_BLOCK ||
                    (c->cursor == FCM_CURSOR_LINE && y%CELL_H >= CELL_H-3) ||
                    (c->cursor == FCM_CURSOR_BAR && x%CELL_W < 3);
                if (marked || cursor || !(c->style & FCM_DEFAULT_BG) ||
                    rgb(b[x], (Color){170,207,209,255})) {
                    assert(rgb(a[x], b[x]));
                    if (marked) ++selection_pixels;
                    if (cursor && !c->chars[0]) assert(rgb(a[x], (Color){170,207,209,255}));
                    ++protected;
                } else if (rgb(b[x], ground)) {
                    assert(rgb(a[x], bg[x]));
                    if (!rgb(a[x], ground)) ++visible;
                    ++fixed;
                }
            }
        }
        assert(visible);
        UnloadImage(fresh);
        UnloadImage(scene);
        UnloadImage(plain);
    }
    assert(selection_pixels == (size_t)(2*cols-4)*CELL_W*CELL_H);
    printf("PASS: %dx%d pitch %d px, fixed background %zu, protected %zu (selected %zu), "
           "cached vs full %zu, minimum default contrast %.6f:1\n",
           cols, rows, CELL_W, fixed, protected, selection_pixels, redraw, ratio);
    free(filled);
    UnloadImage(sky);
    fcm_terminal_destroy(term);
    fcm_surface_destroy(s);
}

static void cache(Type *t)
{
    enum { W=145, H=33, N=W*H };
    FcmSurface *s=fcm_surface_create_layer(W,H,CELL_W,CELL_H);
    FcmCell *cells=calloc(N,sizeof(*cells));
    uint32_t *ids=calloc(N,sizeof(*ids));
    assert(s && cells && ids);
    const FcmTermView v={.columns=W,.rows=H,.cells=cells,.ids=ids};
    Painter painter={t,&v};
    /* The first two glyphs used to share a direct-mapped slot. Also
     * exercise the eviction path by cycling more than one atlas of keys. */
    for (int phase=0;phase<4;++phase) {
        int index=0;
        for (int i=0;i<N;++i) {
            int x=i%W;
            if (x==W-1) continue;
            unsigned pair=x%4<2 ? 0x7cfb : 0x96fb;
            cells[i]=(FcmCell){.width=x%2?0:2,.bg=0x05080d,.style=FCM_DEFAULT_BG,
                .chars={phase==0 || phase==3 ? pair : 0x4e00u+(phase-1)*2376u+index/2}};
            ++index;
        }
        for (int pass=0;pass<3;++pass) {
            uint64_t before=type_uploads(t);
            for (int i=0;i<N;++i) { cells[i].fg=pass%2 ? 0x51e6ff : 0xaacfd1; ++ids[i]; }
            assert(fcm_surface_update(s,ids,N,paint_cells,&painter)==N);
            if (pass) assert(type_uploads(t)==before);
        }
    }
    free(cells);
    free(ids);
    fcm_surface_destroy(s);
    puts("PASS: zero warm uploads for 系電 and 2376-glyph sets across eviction");
}

int main(int argc, char **argv)
{
    int scale = argc == 2 && !strcmp(argv[1],"--1x") ? 1 : SCALE;
    if (argc != 1 && scale != 1) return 2;
    layout();
    SetTraceLogLevel(LOG_WARNING);
    if (scale == SCALE) SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(1280,800,"FCMCPUx / grid composition / no shell");
    assert(IsWindowReady());
    assert(GetRenderWidth() == GetScreenWidth()*scale && GetRenderHeight() == GetScreenHeight()*scale);
    Type *t = type_create();
    Grid *g = grid_create(t);
    assert(t && g);
    if (scale == SCALE) {
        branding(g);
        frames(t,g);
        towers(g);
    }
    check(t,g,78,16,scale);
    check(t,g,99,20,scale);
    check(t,g,145,33,scale);
    check(t,g,145,14,scale); /* shorter than the natural panorama height */
    if (scale == SCALE) cache(t);
    grid_destroy(g);
    type_destroy(t);
    CloseWindow();
    return 0;
}
