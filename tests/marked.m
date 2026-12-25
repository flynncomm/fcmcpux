/* Exercise the pinned GLFW NSTextInputClient directly. Only the optional
 * pixel checks require GL. No external events, clipboard, child or PTY. */
#import <AppKit/AppKit.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include "input.h"
#include "composition.h"
#include <GLFW/glfw3native.h>
#include <rlgl.h>
#include "require_assert.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int failures;

static void check_range(NSRange actual, NSRange expected, const char *what)
{
    if (!NSEqualRanges(actual, expected)) {
        fprintf(stderr, "%s: got {%lu,%lu}, expected {%lu,%lu}\n", what,
                (unsigned long)actual.location, (unsigned long)actual.length,
                (unsigned long)expected.location, (unsigned long)expected.length);
        ++failures;
    }
}

static void check_client(GLFWwindow *w, Console *c)
{
    NSWindow *window = glfwGetCocoaWindow(w);
    NSView *view = window.contentView;
    assert([view conformsToProtocol:@protocol(NSTextInputClient)]);
    id<NSTextInputClient> client = (id<NSTextInputClient>)view;
    const FcmRect area = {17,24,170,126};
    FcmTermView v = {.columns=20, .rows=6, .cursor_row=2, .cursor_col=7};
    /* A 17-pixel pitch puts odd columns on half-points. Convert the screen
     * rectangle back through AppKit independently after each window move. */
    assert(!composition_update(w, NULL, &v, area, false));
    [client setMarkedText:@"にほん" selectedRange:NSMakeRange(3, 0)
         replacementRange:NSMakeRange(NSNotFound, 0)];
    for (int i = 0; i < 4; ++i) {
        [window setFrameOrigin:NSMakePoint(50+29*i, 100+32*i)];
        if (i == 2) {
            [window setContentSize:NSMakeSize(440,300)];
            v.cursor_row = 4;
            v.cursor_col = 18;
        }
        if (i == 3) v.cursor_row = v.cursor_col = -1;
        assert(composition_update(w, NULL, &v, area, false));
        NSRange located = NSMakeRange(NSNotFound, 0);
        NSRect rect = [client firstRectForCharacterRange:NSMakeRange(0, 0) actualRange:&located];
        NSRect local = [view convertRect:[window convertRectFromScreen:rect] fromView:nil];
        check_range(located, NSMakeRange(0,0), "candidate anchor");
        CGFloat x = i < 2 ? 76.5 : i == 2 ? 170 : 17;
        CGFloat y = i < 2 ? 66 : i == 2 ? 108 : 129;
        assert(NSEqualRects(local,NSMakeRect(x,NSHeight(view.bounds)-y-21,8.5,21)));
    }
    [client unmarkText];
    assert(!composition_update(w, NULL, &v, area, false) && !c->session.pending);
    puts("PASS: Cocoa insertion rectangle in screen points after movement, resize and hidden cursor");
    NSArray *marks = @[@"´", @"e", @"にほん", @"zhong", @"🙂", @"cancel"];
    NSArray *commits = @[@"é", @"e\u0301", @"日本", @"中", @"🙂", @""];
    NSRange none = NSMakeRange(NSNotFound, 0);
    for (NSUInteger i = 0; i < marks.count; ++i) {
        NSString *s = marks[i], *commit = commits[i];
        NSRange selection = i % 2 ? NSMakeRange(0, s.length) : NSMakeRange(s.length, 0);
        size_t n = c->session.pending;
        [client setMarkedText:@"x" selectedRange:NSMakeRange(1, 0) replacementRange:none];
        id mark = i % 2 ? [[NSAttributedString alloc] initWithString:s] : s;
        [client setMarkedText:mark selectedRange:selection replacementRange:none];
        assert(client.hasMarkedText && c->session.pending == n);
        check_range(client.markedRange, NSMakeRange(0, s.length), "mark");
        check_range(client.selectedRange, selection, "selection");
        if (commit.length) {
            id text = i % 2 ? commit : [[NSAttributedString alloc] initWithString:commit];
            [client insertText:text replacementRange:none];
        } else [client unmarkText];
        check_range(client.markedRange, none, "after commit or cancel");
        check_range(client.selectedRange, none, "selection after commit or cancel");
        if (client.hasMarkedText) {
            ++failures;
            [client unmarkText];
        }
        assert(c->session.pending == n + strlen(commit.UTF8String));
        assert(!memcmp(c->session.queue + n, commit.UTF8String, c->session.pending - n));
    }
    assert(!c->session.overflow && c->session.master == -1 && c->session.pending == 18);
    /* An unpaired surrogate made Foundation return the same remaining range
     * indefinitely. Reject the whole commit, even after a valid prefix. */
    for (NSUInteger i = 0; i < 2; ++i) {
        unichar bad[] = {'a', i ? 0xdc00 : 0xd800, 'z'};
        [client setMarkedText:@"a" selectedRange:NSMakeRange(1,0) replacementRange:none];
        alarm(5);
        [client insertText:[NSString stringWithCharacters:bad length:3] replacementRange:none];
        alarm(0);
        assert(!client.hasMarkedText && c->session.pending == 18);
    }
    puts("PASS: rejected both unpaired surrogates without emitting the prefix");
    [client setMarkedText:@"x" selectedRange:NSMakeRange(1, NSUIntegerMax) replacementRange:none];
    check_range(client.selectedRange, none, "out-of-bounds selection");
    [client setMarkedText:@"" selectedRange:NSMakeRange(0, 0) replacementRange:none];
    check_range(client.markedRange, none, "empty mark");
    check_range(client.selectedRange, none, "empty selection");
    assert(!client.hasMarkedText && c->session.pending == 18);
    for (NSString *word in @[@"x\ry", @"x\xc2\x85y", @"x\uf700y"]) {
        [client setMarkedText:@"x" selectedRange:NSMakeRange(1,0) replacementRange:none];
        [client insertText:word replacementRange:none];
        assert(!client.hasMarkedText && c->session.pending == 18);
    }
    /* A shortcut chord may be held while the input method confirms a
     * candidate. Ordinary char events must remain suppressed on both sides
     * of the commit, including a shortcut letter within the candidate. */
    const int keys[] = {GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL,
                        GLFW_KEY_LEFT_SUPER, GLFW_KEY_RIGHT_SUPER};
    const unsigned short codes[] = {59, 62, 55, 54};
    for (int i = 0; i < 4; ++i) {
        NSEventModifierFlags flag = i < 2 ? NSEventModifierFlagControl : NSEventModifierFlagCommand;
        for (int down = 1; down >= 0; --down) {
            NSEvent *flags = [NSEvent keyEventWithType:NSEventTypeFlagsChanged
                location:NSZeroPoint modifierFlags:down ? flag : 0
                timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber
                context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO
                keyCode:codes[i]];
            [view flagsChanged:flags];
            assert(glfwGetKey(w,keys[i]) == (down ? GLFW_PRESS : GLFW_RELEASE));
            if (!down) continue;
            c->consumed[GLFW_KEY_C] = true;
            for (NSString *word in @[@"中", @"aC日本", @"e\u0301"]) {
                size_t n = c->session.pending, len = strlen(word.UTF8String);
                [client insertText:@"x" replacementRange:none];
                [client setMarkedText:@"x" selectedRange:NSMakeRange(1,0) replacementRange:none];
                [client insertText:word replacementRange:none];
                [client insertText:@"x" replacementRange:none];
                assert(!client.hasMarkedText && c->session.pending == n + len);
                assert(!memcmp(c->session.queue+n, word.UTF8String, len));
            }
            c->consumed[GLFW_KEY_C] = false;
        }
    }
    c->focused = false;
    size_t before = c->session.pending;
    [client setMarkedText:@"x" selectedRange:NSMakeRange(1,0) replacementRange:none];
    [client insertText:@"ignored" replacementRange:none];
    assert(!client.hasMarkedText && c->session.pending == before);
    c->focused = true;
    puts("PASS: marked commits with Control or Command held, ordinary shortcuts and focus guards");
    /* An IME uses Return to confirm a candidate. Passing that same key
     * to Bash before interpretKeyEvents: can submit a command. */
    for (int composing = 1; composing >= 0; --composing) {
        if (composing)
            [client setMarkedText:@"x" selectedRange:NSMakeRange(1, 0) replacementRange:none];
        size_t n = c->session.pending;
        for (int up = 0; up < 2; ++up) {
            NSEvent *e = [NSEvent keyEventWithType:up ? NSEventTypeKeyUp : NSEventTypeKeyDown
                location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                windowNumber:window.windowNumber context:nil characters:@"\r"
                charactersIgnoringModifiers:@"\r" isARepeat:NO keyCode:36];
            if (up) [view keyUp:e];
            else [view keyDown:e];
        }
        if (composing && memchr(c->session.queue + n, '\r', c->session.pending - n)) {
            fputs("Return reached the terminal during composition\n", stderr);
            ++failures;
        }
        if (!composing) assert(c->session.pending == n + 1 && c->session.queue[n] == '\r');
        [client unmarkText];
    }
    size_t pending = c->session.pending;
    [client setMarkedText:@"保留" selectedRange:NSMakeRange(1,0) replacementRange:none];
    [window.delegate windowDidResignKey:[NSNotification
        notificationWithName:NSWindowDidResignKeyNotification object:window]];
    if (client.hasMarkedText || c->session.pending != pending) {
        fputs("Composition survived focus loss or emitted text\n", stderr);
        ++failures;
        [client unmarkText];
    }
    /* A Cocoa commit can deliver several scalars through successive GLFW
     * callbacks. The queue must accept the whole string or none of it. */
    Session *s = &c->session;
    for (NSString *word in @[@"日本", @"a🙂界b", @"e\u0301", @"abc"]) {
        const char *bytes = word.UTF8String;
        size_t len = strlen(bytes);
        for (size_t free = 0; free <= len + 3; ++free) {
            size_t start = sizeof(s->queue) - free;
            s->pending = start;
            s->joined = s->overflow = false;
            [client setMarkedText:@"x" selectedRange:NSMakeRange(1,0) replacementRange:none];
            [client insertText:word replacementRange:none];
            bool fits = free >= len;
            if (s->pending != start + (fits ? len : 0) || s->overflow == fits ||
                (fits && memcmp(s->queue + start, bytes, len)) || (!fits && s->joined)) {
                fprintf(stderr, "commit bytes=%zu space=%zu delivered=%zu overflow=%d\n",
                        len, free, s->pending-start, s->overflow);
                ++failures;
            }
            assert(!client.hasMarkedText);
        }
    }
    s->pending = pending;
    s->joined = s->overflow = false;
    if (!failures) puts("PASS: focus loss cancels preedit; whole UTF-8 commits at every queue boundary");
}

/* Render only the composition layer; the live shell and clipboard stay closed.
 * Exercise the same Cocoa client, terminal view and Core Text cache as console. */
static Image render_mark(GLFWwindow *w, Type *t, const FcmTermView *v, FcmRect area,
                         bool marked, bool show, bool caret)
{
    assert(composition_update(w,t,v,area,show) == marked);
    BeginDrawing();
    ClearBackground(wire);
    composition_draw(t,v,area);
    rlDrawRenderBatchActive();
    Image image = LoadImageFromScreen();
    EndDrawing();
    int scale = GetRenderWidth() / GetScreenWidth();
    assert((scale == 1 || scale == 2) && IsImageValid(image));
    assert(image.width == 640*scale && image.height == 360*scale);
    assert(image.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    int height = CELL_H * scale / SCALE;
    int top = area.y*scale + (v->cursor_row < 0 ? v->rows-1 : v->cursor_row)*height;
    int covered = 0, bright = 0, selection = 0, first = image.width, last = -1;
    for (int y=0; y<image.height; ++y) for (int x=0; x<image.width; ++x) {
        Color p = ((Color *)image.data)[y*image.width+x];
        if (!memcmp(&p,&wire,3)) continue;
        assert(marked && show && y>=top && y<top+height);
        assert(x>=area.x*scale && x<area.x*scale+v->columns*CELL_W*scale/SCALE);
        if (x<first) first=x;
        if (x>last) last=x;
        ++covered;
        if (p.r>100 && p.g>150 && p.b>150) ++bright;
        if (!memcmp(&p,&amber,3)) {
            if (!caret) assert(y>=top+height-2*scale);
            ++selection;
        }
    }
    if (marked && show) {
        assert(covered && bright && selection);
        if (caret) assert(selection == scale*height);
        if (v->cursor_col>=0) {
            int anchor=area.x*scale+v->cursor_col*CELL_W*scale/SCALE;
            assert(first<=anchor && last>=anchor);
        }
        printf("mark: x=%d..%d y=%d pixels=%d ink=%d selection=%d\n",first,last,top,covered,bright,selection);
    } else assert(!covered);
    return image;
}

static void pixels(int scale)
{
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN|FLAG_WINDOW_ALWAYS_RUN|(scale==2 ? FLAG_WINDOW_HIGHDPI : 0));
    InitWindow(640,360,"FCMCPUx / marked text pixels / no shell");
    assert(IsWindowReady() && GetRenderWidth() == 640*scale);
    GLFWwindow *w=glfwGetCurrentContext();
    Type *t=type_create();
    Console c={.session={.pid=getpid(),.master=-1},.focused=true};
    c.term=fcm_terminal_create(20,6,session_queue,&c.session);
    assert(t && w && c.term);
    glfwSetWindowUserPointer(w,&c);
    input_install(w);
    id<NSTextInputClient> client=glfwGetCocoaView(w);
    NSRange none=NSMakeRange(NSNotFound,0);
    FcmRect area={17,24,170,126};
    NSArray *strings=@[@"にほん",@"e\u0301",@"中🙂",[@"候補" stringByPaddingToLength:128
                       withString:@"文字" startingAtIndex:0]];
    const char *moves[]={"\033[3;8H","\033[4;10H","\033[5;20H","\033[?25l"};
    for (int i=0;i<4;++i) {
        assert(fcm_terminal_feed(c.term,moves[i],strlen(moves[i])));
        const FcmTermView *v=fcm_terminal_view(c.term,false);
        assert(v);
        uint32_t ids[120];
        memcpy(ids,v->ids,sizeof(ids));
        NSString *text=strings[i];
        NSRange selection= i%2 ? NSMakeRange(text.length,0) : NSMakeRange(0,1);
        [client setMarkedText:text selectedRange:selection replacementRange:none];
        Image first=render_mark(w,t,v,area,true,true,i%2);
        Image same=render_mark(w,t,v,area,true,true,i%2);
        assert(!memcmp(first.data,same.data,(size_t)first.width*first.height*sizeof(Color)));
        UnloadImage(first);
        UnloadImage(same);
        console_action(&c,"KB_PASSMODE");
        assert(c.keyboard.private);
        UnloadImage(render_mark(w,t,v,area,true,!c.keyboard.private,false));
        console_action(&c,"KB_PASSMODE");
        [client unmarkText];
        UnloadImage(render_mark(w,t,v,area,false,true,false));
        assert(!c.session.pending && !memcmp(ids,fcm_terminal_view(c.term,false)->ids,sizeof(ids)));
    }
    const char lines[]="\033[?25h\033[6;1H1\r\n2\r\n3\r\n4";
    assert(fcm_terminal_feed(c.term,lines,sizeof(lines)-1));
    [client setMarkedText:@"日本" selectedRange:NSMakeRange(2,0) replacementRange:none];
    fcm_terminal_scroll(c.term,2);
    const FcmTermView *v=fcm_terminal_view(c.term,true);
    assert(v && v->offset==2 && v->cursor_col==-1 && v->cursor_row==-1);
    UnloadImage(render_mark(w,t,v,area,true,true,true));
    assert(fcm_terminal_resize(c.term,9,4));
    v=fcm_terminal_view(c.term,false);
    assert(v && v->columns==9 && v->rows==4);
    area=grid_area((FcmRect){0,0,260,220},9,4);
    UnloadImage(render_mark(w,t,v,area,true,true,true));
    assert(!c.session.pending);
    [client insertText:@"日本" replacementRange:none];
    v=fcm_terminal_view(c.term,true);
    assert(v && !v->offset && c.session.pending==6 && !memcmp(c.session.queue,"日本",6));
    UnloadImage(render_mark(w,t,v,area,false,true,false));
    glfwSetWindowUserPointer(w,NULL);
    fcm_terminal_destroy(c.term);
    type_destroy(t);
    CloseWindow();
    printf("PASS: %dx marked glyphs, caret, selection, clipping, private mode, cancellation, scroll, resize and commit\n", scale);
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc==2 && !strcmp(argv[1],"--pixels")) { pixels(2); return 0; }
        if (argc==2 && !strcmp(argv[1],"--1x")) { pixels(1); return 0; }
        if (argc!=1) return 2;
        glfwInitHint(GLFW_COCOA_MENUBAR, GLFW_FALSE);
        assert(glfwInit());
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        GLFWwindow *w = glfwCreateWindow(320, 240, "FCMCPUx text client test", NULL, NULL);
        assert(w);
        Console c = {.session = {.pid = getpid(), .master = -1}, .focused = true};
        c.term = fcm_terminal_create(80, 24, session_queue, &c.session);
        assert(c.term);
        glfwSetWindowUserPointer(w, &c);
        input_install(w);
        check_client(w, &c);
        glfwSetWindowUserPointer(w, NULL);
        fcm_terminal_destroy(c.term);
        glfwDestroyWindow(w);
        glfwTerminate();
        if (failures) {
            fprintf(stderr, "FAIL: %d marked text checks\n", failures);
            return 1;
        }
        puts("PASS: Cocoa UTF-16 ranges, five commits (18 UTF-8 bytes), cancellation, Return during and after composition");
        return 0;
    }
}
