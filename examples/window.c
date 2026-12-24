#include "window.h"
#include <stdio.h>
#ifdef __APPLE__
#include "composition.h"
#include <CoreGraphics/CGDirectDisplay.h>
#include <objc/runtime.h>
#define GLFW_NATIVE_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>

/* Provided by the build-local GLFW Cocoa client in tools/glfw. */
extern CFStringRef fcmCocoaCopyMarkedText(GLFWwindow *handle, double x, double y,
                                         double width, double height, CFRange *selection);

bool composition_update(GLFWwindow *w, Type *type, const FcmTermView *v, FcmRect area, bool show)
{
    int x = v->cursor_col < 0 ? 0 : v->cursor_col;
    int y = v->cursor_row < 0 ? v->rows - 1 : v->cursor_row;
    CFRange selected = {0};
    CFStringRef text = fcmCocoaCopyMarkedText(w, area.x + x * (double)CELL_W / SCALE,
        area.y + y * (double)CELL_H / SCALE, (double)CELL_W / SCALE, (double)CELL_H / SCALE, &selected);
    bool active = text != NULL;
    if (type) composition_set(type, show ? text : NULL, selected, v->columns * CELL_W);
    if (text) CFRelease(text);
    return active;
}
#endif

bool visible(GLFWwindow *w)
{
    return IsWindowReady() && !WindowShouldClose() && !glfwWindowShouldClose(w) &&
           !IsWindowHidden() && !IsWindowMinimized() &&
           glfwGetWindowAttrib(w, GLFW_VISIBLE) && !glfwGetWindowAttrib(w, GLFW_ICONIFIED);
}

bool window_exposed(GLFWwindow *w)
{
    if (!w) return false;
#ifdef __APPLE__
    /* GLFW_VISIBLE can precede the first exposed frame. Resolve this
     * NSWindow's getter via the C runtime. Mixing a direct objc_msgSend
     * import with GLFW's selector stubs makes ld-1167.5 vary between links.
     * NSWindow.h declares NSWindowOcclusionStateVisible as 1UL << 1. */
    id window = glfwGetCocoaWindow(w);
    if (!window) return false;
    SEL selector = sel_registerName("occlusionState");
    Method getter = class_getInstanceMethod(object_getClass(window), selector);
    if (!getter) return false;
    typedef unsigned long (*OcclusionState)(id, SEL);
    OcclusionState state = (OcclusionState)method_getImplementation(getter);
    return state && (state(window, selector) & (1UL << 1)) != 0;
#else
    return true;
#endif
}

bool shell_ready(GLFWwindow *w)
{
    return w && visible(w) && glfwGetWindowAttrib(w, GLFW_FOCUSED) && window_exposed(w);
}

void wait_frame(GLFWwindow *w, double *deadline)
{
    /* Keep the next frame on the same 60 Hz clock after a late wakeup.
     * Rebase after an overrun (e.g. a live window resize). EndDrawing has
     * already advanced raylib's input state once. Dispatch further events
     * without advancing it again or losing a wheel delta or button edge. */
    double now = GetTime();
    *deadline += 1.0 / 60.0;
    if (*deadline <= now) {
        *deadline = now;
        return;
    }
    while (now < *deadline && !WindowShouldClose() && !glfwWindowShouldClose(w)) {
        glfwWaitEventsTimeout(*deadline - now);
        now = GetTime();
    }
}

bool resize(Console *c, FcmSurface **surface, FcmRect r)
{
    int cols, rows;
    grid_dimensions(r, &cols, &rows);
    if (cols == c->cols && rows == c->rows) return true;
    FcmSurface *next = fcm_surface_create_layer(cols, rows, CELL_W, CELL_H);
    if (!next) return false;
    if (!c->term) c->term = fcm_terminal_create(cols, rows, session_queue, &c->session);
    if (!c->term || (c->session.pid && !session_resize(&c->session, cols, rows))) {
        fcm_surface_destroy(next);
        return false;
    }
    if (!fcm_terminal_resize(c->term, cols, rows)) {
        if (c->session.pid && !session_resize(&c->session, c->cols, c->rows))
            perror("PTY resize rollback");
        fcm_surface_destroy(next);
        return false;
    }
    c->selected = c->selecting = false;
    fcm_surface_destroy(*surface);
    *surface = next;
    c->cols = cols;
    c->rows = rows;
    return true;
}
