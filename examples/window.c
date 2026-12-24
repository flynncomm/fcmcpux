#include "window.h"
#include <stdio.h>
#ifdef __APPLE__
#include <CoreGraphics/CGDirectDisplay.h>
#include <objc/message.h>
#include <objc/runtime.h>
#define GLFW_NATIVE_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>
#endif

bool visible(GLFWwindow *w)
{
    return IsWindowReady() && !WindowShouldClose() && !glfwWindowShouldClose(w) &&
           !IsWindowHidden() && !IsWindowMinimized() &&
           glfwGetWindowAttrib(w, GLFW_VISIBLE) && !glfwGetWindowAttrib(w, GLFW_ICONIFIED);
}

bool shell_ready(GLFWwindow *w)
{
    if (!w || !visible(w) || !glfwGetWindowAttrib(w, GLFW_FOCUSED)) return false;
#ifdef __APPLE__
    /* GLFW_VISIBLE can precede the first exposed frame on macOS. Query
     * this NSWindow's NSUInteger occlusionState using the C runtime API.
     * NSWindow.h declares NSWindowOcclusionStateVisible as 1UL << 1. */
    id window = glfwGetCocoaWindow(w);
    unsigned long (*state)(id, SEL) = (unsigned long (*)(id, SEL))objc_msgSend;
    return window && (state(window, sel_registerName("occlusionState")) & (1UL << 1)) != 0;
#else
    return true;
#endif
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
