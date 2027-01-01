/* Captured eDEX-UI xterm.js 6.0.0 profile, EN-US/Tron. All actions
 * go to an in-memory sink. No PTY or user input. Only the hosted macOS
 * runner can opt into an additional system pasteboard check. */
#include "input.h"
#include "require_assert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned char data[128];
static size_t length;
static const char *action;
static FILE *fixture;
static int events;
static char private_text[64];
static void copy(const char *text)
{
    assert(strlen(text)<sizeof(private_text));
    strcpy(private_text,text);
}
static const char *clipboard(void) { return private_text; }
static void capture(Console *c, const char *name)
{
    (void)c;
    assert(!length && !action);
    action = name;
}
static void check(const char *line)
{
    char expected[512];
    assert(fgets(expected,sizeof(expected),fixture));
    if (strcmp(expected,line)) {
        fprintf(stderr,"expected %sgot %s",expected,line);
        exit(EXIT_FAILURE);
    }
    fputs(line, stdout);
    ++events;
}
static void buffer(const char *p, size_t n, void *user)
{
    (void)user;
    assert(length+n<=sizeof(data));
    memcpy(data+length,p,n);
    length+=n;
}
static void report(const char *path, const char *name, int mods)
{
    char bytes[260], line[512];
    assert(!action || !length);
    if (action) snprintf(bytes,sizeof(bytes),"app:%s",action);
    else if (!length) strcpy(bytes,"-");
    else for(size_t i=0;i<length;++i) snprintf(bytes+2*i,3,"%02x",data[i]);
    snprintf(line,sizeof(line),"event %s %s %d %s\n",path,name,mods,bytes);
    check(line);
    action=NULL;
    length=0;
}
static void key(GLFWwindow *w, const char *name, int code, int mods)
{
    on_key(w,code,0,GLFW_PRESS,mods);
    if(action) {
        on_key(w,code,0,GLFW_REPEAT,mods);
        on_key(w,code,0,GLFW_REPEAT,GLFW_MOD_CONTROL);
        if (code>='A' && code<='Z') on_char(w,(unsigned)code+32);
    }
    on_key(w,code,0,GLFW_RELEASE,mods);
    report("glfw",name,mods);
}
static int hit(Type *type, FcmRect rect, Console *c, int row, double unit)
{
    Vector2 xy = {rect.x+rect.width*unit/32,rect.y+rect.height*(row+0.5)/5};
    int k=keyboard(type,rect,&c->keyboard,xy);
    assert(k);
    on_screen(c,k);
    return k;
}
static void click(Type *type, FcmRect rect, Console *c, int row, double unit,
                  const char *name, int mods)
{
    assert(!c->keyboard.shift && !c->keyboard.ctrl && !c->keyboard.alt);
    if (mods&GLFW_MOD_SHIFT) assert(hit(type,rect,c,3,2.5)==GLFW_KEY_LEFT_SHIFT);
    if (mods&GLFW_MOD_CONTROL) assert(hit(type,rect,c,4,2)==GLFW_KEY_LEFT_CONTROL);
    if (mods&GLFW_MOD_ALT) assert(hit(type,rect,c,4,5.5)==GLFW_KEY_LEFT_ALT);
    int k = hit(type,rect,c,row,unit);
    if (!name[1]) assert(k == ((mods & GLFW_MOD_SHIFT) ? name[0]-32 : name[0]));
    report("screen",name,mods);
}
static void palette(FcmTerminal *t)
{
    for (int b=0;b<2;b++) for (int i=0;i<16;i++) {
        char s[64];
        int n=snprintf(s,sizeof(s),"\x1b[H\x1b[0;%d;%dmX",b,i<8?30+i:90+i-8);
        assert(fcm_terminal_feed(t,s,n));
        const FcmCell *cell=fcm_terminal_view(t,true)->cells;
        assert(!!(cell->style & FCM_BOLD)==b);
        snprintf(s,sizeof(s),"palette %d %d %06x\n",b,i,cell->fg);
        check(s);
    }
}
static void panels(FcmUi *ui)
{
    const int sizes[][2]={{1000,660},{1080,720},{1360,850},{1920,1243}};
    for (size_t i=0;i<sizeof(sizes)/sizeof(*sizes);++i) {
        const FcmLayout *l=fcm_layout(ui,sizes[i][0],sizes[i][1]);
        FcmRect dir=l->panels[FCM_FILES],grid=l->panels[FCM_TERMINAL];
        printf("panel %dx%d files=%dx%d columns=%d rows=%d terminal=%dx%d\n",
            l->width,l->height,dir.width,dir.height,dir.width/85,(dir.height-68)/68,
            (grid.width-16)*SCALE/CELL_W,(grid.height-66)*SCALE/CELL_H);
    }
}
static void copy_reflow(void)
{
    /* With 19 hard breaks the soft wrap crosses the live boundary. With
     * 20, both rows are in the wrapper's ring. Check the copied bytes while
     * narrow, before widening can hide a clipped row. */
    char line[121];
    memset(line,'A',78);
    memset(line+78,'B',21);
    memset(line+99,'C',21);
    line[120]=0;
    for (int rows=19;rows<=20;++rows) for (int scroll=0;scroll<=1;++scroll) {
        FcmTerminal *t=fcm_terminal_create(99,20,buffer,NULL);
        assert(t && fcm_terminal_feed(t,line,120));
        for (int i=0;i<rows;++i) {
            char number[8];
            int n=snprintf(number,sizeof(number),"\r\n%02d",i);
            assert(fcm_terminal_feed(t,number,n));
        }
        if (scroll) fcm_terminal_scroll(t,1500);
        const int widths[]={99,78,48,99};
        for (size_t i=0;i<sizeof(widths)/sizeof(*widths);++i) {
            int w=widths[i];
            assert(fcm_terminal_resize(t,w,20));
            const FcmTermView *v=fcm_terminal_view(t,true);
            assert(v && v->history==rows-20+(120+w-1)/w);
            assert(v->offset==(scroll ? v->history : 0));
            if (!scroll) fcm_terminal_scroll(t,1500);
            v=fcm_terminal_view(t,true);
            assert(v && v->cursor_row==-1 && v->cursor_col==-1);
            char *text=selected_text(v,0,119);
            assert(text && !strcmp(text,line));
            free(text);
            if (!scroll) fcm_terminal_scroll(t,-1500);
        }
        fcm_terminal_destroy(t);
    }
    FcmTerminal *t=fcm_terminal_create(8,3,buffer,NULL);
    const char wide[]="12345中e\u0301👩‍💻ab\r\nx\r\ny\r\nz";
    assert(t && fcm_terminal_feed(t,wide,sizeof(wide)-1));
    fcm_terminal_scroll(t,1500);
    assert(fcm_terminal_resize(t,6,3));
    char *text=selected_text(fcm_terminal_view(t,true),0,12);
    assert(text && !strcmp(text,"12345中e\u0301👩‍💻ab"));
    free(text);
    assert(fcm_terminal_resize(t,12,4));
    text=selected_text(fcm_terminal_view(t,true),0,11);
    assert(text && !strcmp(text,"12345中e\u0301👩‍💻ab"));
    free(text);
    fcm_terminal_destroy(t);

    /* A DECDWL row has half the text capacity. Its continuation must
     * stay on separate rows when it moves back onto the live screen. */
    t=fcm_terminal_create(8,3,buffer,NULL);
    const char doublewidth[]="\033#6ABCDxyz1234\r\nx\r\ny\r\nz";
    assert(t && fcm_terminal_feed(t,doublewidth,sizeof(doublewidth)-1));
    fcm_terminal_scroll(t,1500);
    assert(fcm_terminal_resize(t,6,3));
    assert(fcm_terminal_resize(t,12,3));
    for (int h=3;h<=8;h+=5) {
        assert(fcm_terminal_resize(t,12,h));
        const FcmTermView *v=fcm_terminal_view(t,true);
        assert(v && v->continuation[1] && v->cells[12].chars[0]=='x');
        text=selected_text(v,0,18);
        assert(text && !strcmp(text,"ABCDxyz1234"));
        free(text);
    }
    fcm_terminal_destroy(t);
}

static void copy_protected(bool reflow)
{
    /* Double-width rows keep their own geometry under both resize policies.
     * Selective erase must preserve the logical join across any new padding. */
    for (int saved=0;saved<=1;++saved) for (int early=0;early<=1;++early)
        for (int cols=8;cols<=13;++cols) {
            FcmTerminal *t=fcm_terminal_create(8,3,buffer,NULL);
            const char *line=early?"ABC中D":"AB中D";
            const char start[]="\033#6\033[1\"q";
            assert(t && fcm_terminal_feed(t,start,sizeof start-1));
            assert(fcm_terminal_feed(t,line,strlen(line)));
            if (saved) assert(fcm_terminal_feed(t,"\r\nE\r\nF\r\nG",9));
            assert(fcm_terminal_resize(t,cols,saved?5:3));
            for (int pass=0;pass<2;++pass) {
                const char *erase=pass?"\033[H\033[?2J":"\033[H\033[?2K";
                assert(fcm_terminal_feed(t,erase,strlen(erase)));
                const FcmTermView *v=fcm_terminal_view(t,true);
                assert(v && v->continuation[1]);
                char *text=selected_text(v,0,2*cols-1);
                assert(text && !strcmp(text,line));
                free(text);
            }
            fcm_terminal_destroy(t);
        }
    const char *runs[]={
        "\033[1\"qAB中\033[?2J",
        "\033[1\"qAB中\u0301\033[?2J\u0308",
        "\033[1\"qAB中C\033[2\"q\033[1;3HX\033[?2K",
        "\033[1\"qAB中C\033[2\"q\033[1;3HX\033[2K",
        "AB中C\033[1;3H\033[X", "AB中C\033[1;4H\033[X", "AB中C\033[1;3H\033[2X",
    };
    const char *expected[]={"AB中","AB中\u0301\u0308","AB\nC","\nC","AB\nC","AB\nC","AB\nC"};
    for (size_t i=0;i<sizeof(runs)/sizeof(*runs);++i) {
        int cols=i<2 ? 3 : 4;
        FcmTerminal *t=fcm_terminal_create(cols,2,buffer,NULL);
        assert(t && fcm_terminal_feed(t,runs[i],strlen(runs[i])));
        for (int wide=0;wide<=(i<2);++wide) {
            if (wide) {
                assert(fcm_terminal_resize(t,8,2));
                assert(fcm_terminal_feed(t,"\033[?2J",5));
            }
            const FcmTermView *v=fcm_terminal_view(t,true);
            assert(v);
            int end=wide && reflow ? 3 : v->columns+(i<2);
            for (int reverse=0;reverse<2;++reverse) {
                char *text=selected_text(v,reverse ? end : 0,reverse ? 0 : end);
                assert(text && !strcmp(text,expected[i]));
                free(text);
            }
        }
        fcm_terminal_destroy(t);
    }
    if (!reflow) for (int saved=0;saved<=1;++saved) {
        FcmTerminal *t=fcm_terminal_create(4,2,buffer,NULL);
        const char line[]="\033[1\"qAB\033[44m中\033[0mC";
        assert(t && fcm_terminal_feed(t,line,sizeof line-1));
        if (saved) assert(fcm_terminal_feed(t,"\r\nD",3));
        assert(fcm_terminal_resize(t,3,3) && fcm_terminal_feed(t,"\033[H\033[?2K",8));
        char *text=selected_text(fcm_terminal_view(t,true),0,3);
        assert(text && !strcmp(text,"AB\nC"));
        free(text);
        fcm_terminal_destroy(t);
    }
}

static void copy_rows(bool reflow)
{
    Console c={.session.master=-1};
    c.term=fcm_terminal_create(8,3,buffer,NULL);
    assert(c.term && fcm_terminal_feed(c.term,"abcdefghij",10));
    char *text=selected_text(fcm_terminal_view(c.term,true),9,0);
    assert(text && !strcmp(text,"abcdefghij") && paste(&c,text));
    assert(length==10 && !memcmp(data,text,length));
    length=0;
    free(text);
    const char edit[]="\033ca中b\033[2G\033[Pc";
    assert(fcm_terminal_feed(c.term,edit,sizeof edit-1));
    text=selected_text(fcm_terminal_view(c.term,true),0,3);
    assert(text && !strcmp(text,"acb"));
    free(text);
    const char hard[]="\033cabcdefgh\r\nij";
    assert(fcm_terminal_feed(c.term,hard,sizeof hard-1));
    text=selected_text(fcm_terminal_view(c.term,true),0,9);
    assert(text && !strcmp(text,"abcdefgh\nij") && !paste(&c,text));
    free(text);
    /* Both ends of a wrap can be in history, or straddle the live screen.
     * An early wrap before a wide character leaves a padding cell. */
    const char lines[]="\033c1234567中abcdefghi\r\nnext\r\nlast";
    assert(fcm_terminal_feed(c.term,lines,sizeof lines-1));
    fcm_terminal_scroll(c.term,2);
    const FcmTermView *v=fcm_terminal_view(c.term,true);
    assert(v && v->offset==2);
    text=selected_text(v,0,18);
    assert(text && !strcmp(text,"1234567中abcdefghi"));
    free(text);
    assert(fcm_terminal_resize(c.term,10,5));
    /* Reflow packs the same text into two rows instead of three. */
    text=selected_text(fcm_terminal_view(c.term,true),0,reflow ? 17 : 23);
    if (!reflow && text && !strcmp(text,"1234567中abcdefghi\nnext")) {
        free(text);
        fcm_terminal_destroy(c.term);
        fputs("Selection after resize includes the next hard line\n",stderr);
        exit(1);
    }
    assert(text && !strcmp(text,"1234567中abcdefghi"));
    free(text);
    /* Extending the same selection into the next hard line includes
     * exactly one newline in either layout, in both drag directions. */
    int end = reflow ? 23 : 33;
    for (int reverse = 0; reverse <= 1; ++reverse) {
        text=selected_text(fcm_terminal_view(c.term,true),reverse ? end : 0,reverse ? 0 : end);
        assert(text && !strcmp(text,"1234567中abcdefghi\nnext"));
        free(text);
    }
    fcm_terminal_destroy(c.term);
    const char *clear[]={"\033cNEW","\033[2J\033[HNEW","\033[H\033[JNEW","\033[H\033[2KNEW"};
    for(size_t i=0;i<sizeof(clear)/sizeof(*clear);++i) {
        c.term=fcm_terminal_create(6,2,buffer,NULL);
        const char prior[]="abcdefghi\r\nold";
        assert(c.term && fcm_terminal_feed(c.term,prior,sizeof prior-1));
        assert(fcm_terminal_feed(c.term,clear[i],strlen(clear[i])));
        fcm_terminal_scroll(c.term,1);
        text=selected_text(fcm_terminal_view(c.term,true),0,8);
        assert(text && !strcmp(text,"abcdef\nNEW"));
        free(text);
        fcm_terminal_destroy(c.term);
    }
    c.term=fcm_terminal_create(6,2,buffer,NULL);
    const char protected[]="\033[1\"qABCDEFGHIJKL\r\n\033[H\033[?2K";
    assert(c.term && fcm_terminal_feed(c.term,protected,sizeof(protected)-1));
    fcm_terminal_scroll(c.term,1);
    text=selected_text(fcm_terminal_view(c.term,true),0,11);
    assert(text && !strcmp(text,"ABCDEFGHIJKL"));
    free(text);
    fcm_terminal_destroy(c.term);
    copy_protected(reflow);
    if (reflow) copy_reflow();
    puts("PASS: soft wrap copy, explicit breaks, wide characters, history and resize");
}
static void hosted_clipboard(void)
{
    /* The hosted Mac has no accelerated OpenGL pixel format. The pinned
     * GLFW pasteboard APIs need glfwInit but ignore the window parameter. */
    assert(glfwInit());
    Console c={.session.master=-1,.copy=SetClipboardText,.clipboard=GetClipboardText,
               .selected=true,.anchor=0,.end=2};
    c.term=fcm_terminal_create(80,24,buffer,NULL);
    const char start[]="\033[?2004h\033[H中e\u0301";
    assert(c.term && fcm_terminal_feed(c.term,start,sizeof(start)-1));
    console_action(&c,"COPY");
    assert(!c.warning && !strcmp(c.notice,"COPIED"));
    const char *text=GetClipboardText();
    assert(text && !strcmp(text,"中e\u0301"));
    console_action(&c,"PASTE");
    assert(!c.warning && !strcmp(c.notice,"PASTED"));
    assert(length==18 && !memcmp(data,"\033[200~中e\u0301\033[201~",18));
    length=0;
    SetClipboardText("reject\nmultiline");
    console_action(&c,"PASTE");
    assert(!length && c.warning && !strcmp(c.notice,"PASTE REJECTED"));
    fcm_terminal_destroy(c.term);
    glfwTerminate();
    puts("PASS: hosted system clipboard, UTF-8 copy, bracketed paste and multiline rejection");
}
int main(int argc, char **argv)
{
    if (argc==2 && (!strcmp(argv[1],"--copy-rows") || !strcmp(argv[1],"--copy-reflow"))) {
        copy_rows(!strcmp(argv[1],"--copy-reflow"));
        return 0;
    }
    if (argc>2 || (argc==2 && strcmp(argv[1],"--hosted-clipboard"))) return 2;
    if (argc==2) {
        const char *host=getenv("RUNNER_ENVIRONMENT"), *ci=getenv("GITHUB_ACTIONS");
        if (!host || strcmp(host,"github-hosted") || !ci || strcmp(ci,"true")) return 2;
        hosted_clipboard();
        return 0;
    }
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(1080,720,"FCMCPUx / keyboard review (capture only)");
    SetExitKey(KEY_NULL);
    assert(IsWindowReady());
    GLFWwindow *w=glfwGetCurrentContext();
    FcmUi *ui=fcm_create();
    Type *type=type_create();
    assert(w && ui && type);
    panels(ui);
    FcmRect rect=key_area(fcm_layout(ui,1080,720)->panels[FCM_KEYBOARD]);
    fixture=fopen("tests/input.expected","r");
    assert(fixture);
    Console c={.session.master=-1,.cols=78,.rows=16,.action=capture,.focused=true};
    c.term=fcm_terminal_create(c.cols,c.rows,buffer,NULL);
    assert(c.term);
    // Nonzero marker for the input guard only. No session calls with this marker.
    c.session.pid=getpid();
    glfwSetWindowUserPointer(w,&c);
    BeginDrawing();
    ClearBackground((Color){5,8,13,255});
    label(type,"FCMCPUx    /    INPUT TEST    /    NO SHELL",40,24,28,WHITE);
    const char *letters[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
    const int ctrl=GLFW_MOD_CONTROL, shift=GLFW_MOD_SHIFT;
    for (int row=0;row<3;row++) for (int x=0;letters[row][x];x++) {
        char name[]={letters[row][x],0};
        int code=name[0]-32;
        key(w,name,code,ctrl);
        click(type,rect,&c,row+1,4+row+2*x,name,ctrl);
        click(type,rect,&c,row+1,4+row+2*x,name,0);
        click(type,rect,&c,row+1,4+row+2*x,name,shift);
        if (strchr("cvskflhp",name[0])) {
            key(w,name,code,ctrl|shift);
            click(type,rect,&c,row+1,4+row+2*x,name,ctrl|shift);
        }
    }
    for (int d=2;d<=8;d++) {
        char name[]={'0'+d,0};
        key(w,name,name[0],ctrl);
        click(type,rect,&c,0,3+d*2,name,ctrl);
    }
    key(w,"Space",GLFW_KEY_SPACE,ctrl);
    click(type,rect,&c,4,13.5,"Space",ctrl);
    key(w,"F5",GLFW_KEY_F5,ctrl|shift);
    const char *names[]={"Backspace","Tab","Enter","Escape","ArrowLeft","ArrowDown","ArrowUp","ArrowRight"};
    const int ks[]={GLFW_KEY_BACKSPACE,GLFW_KEY_TAB,GLFW_KEY_ENTER,GLFW_KEY_ESCAPE,
                    GLFW_KEY_LEFT,GLFW_KEY_DOWN,GLFW_KEY_UP,GLFW_KEY_RIGHT};
    const double points[][2]={{0,30},{1,1.5},{2,29},{0,1},{4,21.5},{4,24.5},{4,27.5},{4,30.5}};
    const int mods[]={0,shift,ctrl,GLFW_MOD_ALT};
    for(int i=0;i<8;i++) for (int j=0;j<4;j++) {
        key(w,names[i],ks[i],mods[j]);
        click(type,rect,&c,(int)points[i][0],points[i][1],names[i],mods[j]);
    }
    EndDrawing();
    palette(c.term);
    assert(events==233 && fgetc(fixture)==EOF);
    fclose(fixture);
    c.smoke=true;
    on_char(w,'x');
    on_key(w,GLFW_KEY_C,0,GLFW_PRESS,ctrl);
    assert(!length && !action);
    c.smoke=false;
    c.focused=false;
    on_char(w,'x');
    on_key(w,GLFW_KEY_C,0,GLFW_PRESS,ctrl);
    assert(!length && !action);
    c.focused=true;
    on_char(w,0x4e2d);
    assert(length==3 && !memcmp(data,"中",3));
    length=0;
    const char start[]="\033[?2004h\033[H中e\u0301";
    assert(fcm_terminal_feed(c.term,start,sizeof(start)-1));
    char *text=selected_text(fcm_terminal_view(c.term,true),2,1);
    assert(text && !strcmp(text,"中e\u0301"));
    free(text);
    assert(!paste(&c,"x\ny") && !paste(&c,"\033[201~"));
    assert(!paste(&c,"\xc2\x9b") && !paste(&c,"\xf0\x80\x80\x80") && !paste(&c,"\xf0\x9f"));
    assert(!paste(&c,"a\u2028b") && !paste(&c,"\xed\xa0\x80") && !paste(&c,"\xff"));
    assert(!length && paste(&c,"ok"));
    assert(length==14 && !memcmp(data,"\033[200~ok\033[201~",14));
    c.session.pending=sizeof(c.session.queue)-13;
    assert(!paste(&c,"ok") && length==14);
    length=0;
    c.session.pending=0;
    c.copy=copy; c.clipboard=clipboard; c.action=console_action;
    const FcmTermView *view=fcm_terminal_view(c.term,true);
    assert(!selection(&c,view,rect,false).end);
    c.selected=true; c.anchor=0; c.end=0;
    FcmSpan span=selection(&c,view,rect,false);
    assert(span.first==0 && span.end==2);
    c.anchor=2; c.end=1;
    span=selection(&c,view,rect,false);
    assert(span.first==0 && span.end==3);
    c.anchor=1; c.end=2;
    for (int side=0;side<2;++side) {
        int control=side ? GLFW_KEY_RIGHT_CONTROL : GLFW_KEY_LEFT_CONTROL;
        int modifier=side ? GLFW_KEY_RIGHT_SHIFT : GLFW_KEY_LEFT_SHIFT;
        c.session.pending=sizeof(c.session.queue);
        c.session.overflow=false;
        private_text[0]=0;
        on_key(w,control,0,GLFW_PRESS,ctrl);
        on_key(w,modifier,0,GLFW_PRESS,ctrl|shift);
        on_key(w,GLFW_KEY_C,0,GLFW_PRESS,ctrl|shift);
        on_key(w,modifier,0,GLFW_RELEASE,ctrl);
        on_key(w,GLFW_KEY_C,0,GLFW_REPEAT,ctrl);
        on_key(w,control,0,GLFW_RELEASE,0);
        on_key(w,GLFW_KEY_C,0,GLFW_RELEASE,0);
        assert(!c.session.overflow && !length && !strcmp(private_text,"中e\u0301"));
        c.session.pending=0;
    }
    on_key(w,GLFW_KEY_C,0,GLFW_PRESS,ctrl|shift);
    assert(!strcmp(private_text,"中e\u0301") && !length && !c.warning && !strcmp(c.notice,"COPIED"));
    on_key(w,GLFW_KEY_C,0,GLFW_REPEAT,ctrl);
    on_char(w,'C');
    assert(!length);
    on_screen(&c,GLFW_KEY_LEFT_CONTROL);
    input_blur(&c);
    assert(!c.keyboard.ctrl && !c.consumed[GLFW_KEY_C]);
    on_screen(&c,GLFW_KEY_LEFT_CONTROL);
    on_screen(&c,GLFW_KEY_LEFT_SHIFT);
    on_screen(&c,'V');
    assert(!c.selected && length==18 && !memcmp(data,"\033[200~中e\u0301\033[201~",18));
    assert(!c.warning && !strcmp(c.notice,"PASTED"));
    length=0;
    copy("no\nexecute");
    on_key(w,GLFW_KEY_V,0,GLFW_PRESS,ctrl|shift);
    assert(!length && c.warning && !strcmp(c.notice,"PASTE REJECTED"));
    on_key(w,GLFW_KEY_C,0,GLFW_PRESS,GLFW_MOD_SUPER);
    assert(!length);
    on_key(w,GLFW_KEY_F,0,GLFW_PRESS,ctrl|shift);
    assert(!length && c.warning && !strcmp(c.notice,"UNAVAILABLE"));
    on_key(w,GLFW_KEY_P,0,GLFW_PRESS,ctrl|shift);
    assert(!length && c.keyboard.private && !c.warning);
    on_screen(&c,GLFW_KEY_CAPS_LOCK);
    assert(c.keyboard.caps);
    on_key(w,GLFW_KEY_UP,0,GLFW_PRESS,0);
    assert(length==3 && !memcmp(data,"\033[A",3));
    length=0;
    const char modes[]="\033[?1h\033[?2004l";
    assert(fcm_terminal_feed(c.term,modes,sizeof(modes)-1));
    on_key(w,GLFW_KEY_UP,0,GLFW_PRESS,0);
    assert(length==3 && !memcmp(data,"\033OA",3));
    length=0;
    assert(paste(&c,"ok") && length==2 && !memcmp(data,"ok",2));
    length=0;
    assert(paste(&c,"👋") && length==4 && !memcmp(data,"👋",4));
    FcmTerminal *queued=fcm_terminal_create(8,4,session_queue,&c.session);
    assert(queued && fcm_terminal_feed(queued,"\033[?2004h",8));
    fcm_terminal_destroy(c.term);
    c.term=queued;
    char line[sizeof(c.session.queue)-10];
    memset(line,'Z',sizeof(line));
    line[sizeof(line)-1]=0;
    assert(!paste(&c,line) && !c.session.pending);
    line[sizeof(line)-2]=0;
    assert(paste(&c,line) && c.session.pending==sizeof(c.session.queue));
    assert(!memcmp(c.session.queue,"\033[200~",6));
    assert(!memcmp(c.session.queue+6,line,strlen(line)));
    assert(!memcmp(c.session.queue+6+strlen(line),"\033[201~",6));
    assert(!paste(&c,"X") && c.session.overflow && c.session.pending==sizeof(c.session.queue));
    puts("PASS: 201 keyboard events, 32 foreground colors, callbacks, selection and bounded paste");
    glfwSetWindowUserPointer(w,NULL);
    c.session.pid=0;
    fcm_terminal_destroy(c.term);
    fcm_destroy(ui);
    type_destroy(type);
    CloseWindow();
    return 0;
}
