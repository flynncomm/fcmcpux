/* Opt-in macOS console. Only the visible window owns a shell. */
#include "../tests/smoke.h"
#include "window.h"
#include "composition.h"
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
    Smoke test = {0};
    Console c = {.session.master = -1, .smoke = argc > 1, .action = console_action,
                 .copy = SetClipboardText, .clipboard = GetClipboardText};
    if (argc == 2 && !strcmp(argv[1], "--smoke-close")) test.close = true;
    else if (c.smoke) {
        test.wide = !strcmp(argv[1], "--smoke-wide");
        if (argc > 3 || (!test.wide && strcmp(argv[1], "--smoke"))) return 2;
        if (argc == 3) test.path = argv[2];
    }
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI | FLAG_WINDOW_ALWAYS_RUN);
    InitWindow(1360, 850, "FCMCPUx / Main shell");
    if (!IsWindowReady()) return 1;
    SetWindowMinSize(1000, 660);
    SetExitKey(KEY_NULL);
    SetTargetFPS(0);
    GLFWwindow *window = glfwGetCurrentContext();
    FcmUi *ui = fcm_create();
    Directory *dir = directory_open();
    c.directory = dir;
    Type *type = type_create();
    Grid *display = grid_create(type);
    FcmSurface *surface = NULL;
    Session *s = &c.session;
    int result = 1;
    double start = GetTime();
    double last_read=start;
    const char *reason="window closed";
    if (!window || !ui || !display || !dir) {
        reason="initialization";
        fprintf(stderr, "Console: cannot initialize %s\n", !window ? "GLFW context" :
                !ui ? "Clay layout" : !dir ? "directory view" : "Grid renderer");
        goto done;
    }
    glfwSetWindowUserPointer(window, &c);
    input_install(window);
    double deadline = GetTime();
    while (!WindowShouldClose() && !glfwWindowShouldClose(window)) {
        if (c.smoke && GetTime() - start > 12) {
            reason="12 s deadline";
            if (!s->pid) fputs("No stable, visible, focused window; no PTY started\n", stderr);
            break;
        }
        bool focused = visible(window) && glfwGetWindowAttrib(window, GLFW_FOCUSED);
        if (c.smoke && s->pid && !shell_ready(window)) { reason="visibility or focus lost"; break; }
        if (focused != c.focused && s->pid) fcm_terminal_focus(c.term, focused);
        if (!focused && c.focused) input_blur(&c);
        c.focused = focused;
        int w = GetScreenWidth(), h = GetScreenHeight();
        const FcmLayout *layout = fcm_layout(ui, w, h);
        if (!layout) {
            if (!s->pid || c.smoke) { reason="layout unavailable"; break; }
            BeginDrawing();
            ClearBackground(ground);
            label(type, "RESIZE WINDOW", 16, 16, 15, amber);
            EndDrawing();
            wait_frame(window, &deadline);
            continue;
        }
        FcmRect grid = layout->panels[FCM_TERMINAL];
        if (!resize(&c, &surface, grid)) {
            if (!surface || fcm_terminal_failed(c.term) || c.smoke) {
                reason="model or surface resize";
                fputs("Cannot allocate terminal surface or resize model\n", stderr);
                break;
            }
            notice(&c, "RESIZE DEFERRED", true);
        }
        bool active = focused && s->pid && !c.smoke;
        if (active && fcm_panel_at(layout, GetMouseX(), GetMouseY()) == FCM_TERMINAL) {
            float wheel = GetMouseWheelMove();
            if (wheel != 0) {
                c.selected = c.selecting = false;
                fcm_terminal_scroll(c.term, wheel > 0 ? 3 : -3);
            }
        }
        uint64_t before = s->received;
        int state = s->pid ? session_pump(s, c.term) : 0;
        if (state < 0) { reason="PTY pump"; perror("PTY"); break; }
        if (before != s->received) {
            c.activity = GetTime();
            last_read=c.activity;
            c.selected = c.selecting = false;
        }
        if (s->overflow) {
            notice(&c, "INPUT FULL", true);
            s->overflow = false;
        }
        bool blink = c.smoke || !focused || !((int)((GetTime() - c.activity) / 0.6) & 1);
        const FcmTermView *view = fcm_terminal_view(c.term, blink);
        if (!view) { reason="terminal view"; fputs("Cannot resolve terminal view\n", stderr); break; }
        Painter painter = {type, view};
        int painted = fcm_surface_update(surface, view->ids, c.cols*c.rows, paint_cells, &painter);
        if (painted < 0) { reason="surface update"; fputs("Cannot update terminal surface\n", stderr); break; }
        FcmRect dest = grid_area(grid, c.cols, c.rows);
        bool composing = composition_update(window, type, view, dest, active && !c.keyboard.private);
        FcmSpan selected=selection(&c,view,dest,active && !composing);
        directory_terminal(dir,display,layout->panels[FCM_FILES],dest,view,selected,
                           s->reaped?0:s->pid,active && !composing);
        grid_update(display, (GridInfo){
            .cols = c.cols, .rows = c.rows, .painted = painted, .pid = s->pid,
            .received = s->received, .sent = s->sent, .smoke = c.smoke,
            .history = view->history, .offset = view->offset, .alternate = view->alternate,
            .notice = GetTime() < c.until ? c.notice : NULL, .warning = c.warning
        });
        BeginDrawing();
        ClearBackground(ground);
        grid_panels(display, layout, active && !composing);
        files(type, layout->panels[FCM_FILES], dir, active && !composing);
        BeginScissorMode(grid.x + 1, grid.y + 35, grid.width - 2, grid.height - 59);
        grid_present(display, surface, dest, selected);
        composition_draw(type,view,dest);
        EndScissorMode();
        Vector2 click = active && !composing && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)
                        ? GetMousePosition() : (Vector2){-1, -1};
        FcmRect panel = layout->panels[FCM_KEYBOARD], keys = key_area(panel);
        grid_heading(type, panel, "KEYBOARD", "EN-US");
        if (c.smoke && test.stage == DISPLAY)
            click = (Vector2){keys.x + keys.width * 8/32, keys.y + keys.height * 7/10};
        if (c.smoke && test.stage == INSERTED)
            click = (Vector2){keys.x + keys.width * 30/32, keys.y + keys.height / 10};
        int key = keyboard(type, keys, &c.keyboard, click);
        if (key && active && !composing) on_screen(&c, key);
        bool ok = true;
        if (c.smoke && ((test.stage == ERASED && !matches(view, 8, "fc> x")) ||
                        test.stage == REDRAW))
            ok = compare_frame(&test, dest, c.cols);
        EndDrawing();
        wait_frame(window, &deadline);
        if (!ok) { reason="frame comparison"; break; }
        if (state == 1) {
            reason="child exited";
            if (!c.smoke || (test.stage == EXITING && test.pixels))
                result = WIFEXITED(s->status) ? WEXITSTATUS(s->status) : 1;
            break;
        }
        if (!s->pid) {
            /* First swap and event poll completed. Never allocate a PTY for
             * a hidden, closing, minimized or unfocused window. */
            if (!shell_ready(window) ||
                w != GetScreenWidth() || h != GetScreenHeight()) continue;
            if (c.smoke) {
                if (!check_owner(s)) { reason="unexpected child before startup"; break; }
                puts("First exposed frame: visible=1 focused=1 children=0 exposed=1");
            }
            if (!session_start(s, c.cols, c.rows, c.smoke)) { reason="PTY startup"; perror("forkpty"); break; }
            test.pid = s->pid;
            test.master = s->master;
            test.initial_cols = c.cols;
        } else if (c.smoke) {
            if (!shell_ready(window)) { reason="hidden or unfocused after swap"; break; }
            if (!exercise(&c, &test, view, surface, key, painted)) {
                reason="smoke assertion";
                break;
            }
            if (test.close && test.stage == RESIZING) {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
                PollInputEvents();
                if (!WindowShouldClose()) { reason="close event missing"; break; }
                result = 0;
            }
        }
    }
    if (!c.smoke && (WindowShouldClose() || glfwWindowShouldClose(window))) result = 0;
done:
    if (c.smoke && result) smoke_stop(window, &c, &test, reason, start, last_read);
    if (window) glfwSetWindowUserPointer(window, NULL);
    if (!session_close(s)) { perror("PTY shutdown"); result = 1; }
    if (c.smoke) {
        if (!s->reaped || s->master != -1 || s->pid != test.pid || !test.observations ||
            !check_owner(&(Session){.master = -1})) result = 1;
        if (!result) {
            if (test.pixels) printf("PASS: %zu terminal pixels matched a full redraw\n", test.pixels);
            printf("PASS: one visible Bash PTY, %s, child reaped; %d ownership checks\n",
                   test.close ? "window close" : "resize and exit", test.observations);
        }
        else fprintf(stderr, "Terminal smoke failed at stage %d; after cleanup: received=%llu, "
                     "sent=%llu, reaped=%d closed=%d raw_status=%d\n", test.stage,
                     (unsigned long long)s->received, (unsigned long long)s->sent,
                     s->reaped, s->master == -1, s->reaped ? s->status : -1);
    }
    if (test.partial.data) UnloadImage(test.partial);
    fcm_terminal_destroy(c.term);
    fcm_surface_destroy(surface);
    directory_close(dir);
    grid_destroy(display);
    type_destroy(type);
    fcm_destroy(ui);
    CloseWindow();
    return result;
}
