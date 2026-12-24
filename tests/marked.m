/* Exercise the pinned GLFW NSTextInputClient directly. No GL context,
 * external events, clipboard, child or PTY. Only committed text may reach
 * the terminal's in-memory input queue. */
#import <AppKit/AppKit.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include "input.h"
#include <GLFW/glfw3native.h>
#include <assert.h>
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
    [client setMarkedText:@"x" selectedRange:NSMakeRange(1, NSUIntegerMax) replacementRange:none];
    check_range(client.selectedRange, none, "out-of-bounds selection");
    [client setMarkedText:@"" selectedRange:NSMakeRange(0, 0) replacementRange:none];
    check_range(client.markedRange, none, "empty mark");
    check_range(client.selectedRange, none, "empty selection");
    assert(!client.hasMarkedText && c->session.pending == 18);
    /* An IME uses Return to confirm a candidate. Passing that same key
     * to Bash before interpretKeyEvents: can submit a command. */
    glfwSetKeyCallback(w, on_key);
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
}

int main(void)
{
    @autoreleasepool {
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
        glfwSetCharCallback(w, on_char);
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
