/* A local ASCII scratch pad. The terminal model never starts a shell. */
#include <fcmcpux_raylib.h>
#include <fcmcpux_terminal.h>
#include <raylib.h>
#include <stdio.h>
#include <string.h>

enum { COLS = 46, ROWS = 10, W = 14, H = 24 };
static const Color ink = {139, 235, 223, 255}, paper = {12, 24, 36, 255};

/* A real transport would copy replies into its outgoing queue here. */
static void discard(const char *bytes, size_t count, void *user)
{
    (void)bytes; (void)count; (void)user;
}

/* The surface asks for only the changed part of a row. */
static void paint(void *user, FcmRect span, const uint32_t *ids, int count)
{
    const FcmTermView *view = user;
    (void)ids;
    const FcmCell *cells = view->cells + (span.y / H) * COLS + span.x / W;
    DrawRectangle(span.x, span.y, span.width, span.height, paper);
    for (int i = 0; i < count; ++i) {
        int x = span.x + i * W;
        if (cells[i].cursor) DrawRectangle(x, span.y + H - 3, W, 2, ink);
        if (cells[i].chars[0])
            DrawTextCodepoint(GetFontDefault(), (int)cells[i].chars[0],
                              (Vector2){x, span.y + 2}, 16, RAYWHITE);
    }
}

static void line(FcmRect r, int row, const char *label, const char *value)
{
    int y = r.y + 78 + row * 38;
    DrawText(label, r.x + 16, y, 16, ink);
    DrawText(value, r.x + 158, y, 16, RAYWHITE);
}

/* Replace these sample panels with your own data and controls. */
static void panels(const FcmLayout *layout, FcmPanel hover, int painted)
{
    static const char *names[] = {"WINDOW", "CONSOLE", "CACHE", "PROJECT", "KEYBOARD"};
    for (int i = 0; i < FCM_PANEL_COUNT; ++i) {
        FcmRect r = layout->panels[i];
        Color accent = i == hover ? GOLD : ink;
        DrawRectangle(r.x, r.y, r.width, r.height, paper);
        DrawRectangle(r.x, r.y, r.width, 2, accent);
        DrawText(names[i], r.x + 16, r.y + 14, 20, accent);
        DrawText(TextFormat("%d x %d", r.width, r.height), r.x + 16, r.y + 42, 16, GRAY);
    }
    FcmRect window = layout->panels[FCM_SYSTEM], cache = layout->panels[FCM_NETWORK];
    DrawText("Pointer over", window.x + 16, window.y + 80, 16, RAYWHITE);
    DrawText(hover == FCM_NONE ? "-" : names[hover], window.x + 16, window.y + 110, 18, GOLD);
    DrawText("Cells repainted", cache.x + 16, cache.y + 80, 16, RAYWHITE);
    DrawText(TextFormat("%d / %d", painted, COLS * ROWS), cache.x + 16, cache.y + 110, 18, ink);
    FcmRect files = layout->panels[FCM_FILES], keys = layout->panels[FCM_KEYBOARD];
    line(files, 0, "main.c", "Change this console");
    line(files, 1, "Makefile", "Build, check and run");
    line(files, 2, "Info.plist", "Name your Mac app");
    line(keys, 0, "Enter", "Start a new line");
    line(keys, 1, "Backspace", "Erase a character");
    line(keys, 2, "Esc", "Close this window");
}

static bool frame(FcmUi *ui, FcmTerminal *term, FcmSurface *surface)
{
    const FcmLayout *layout = fcm_layout(ui, GetScreenWidth(), GetScreenHeight());
    if (!layout) return false;
    FcmPanel hover = fcm_panel_at(layout, GetMouseX(), GetMouseY());

    for (int key; (key = GetCharPressed()) != 0;) {
        char c = (char)key;
        if (key >= 32 && key <= 126 && !fcm_terminal_feed(term, &c, 1)) return false;
    }
    if (IsKeyPressed(KEY_ENTER) && !fcm_terminal_feed(term, "\r\n", 2)) return false;
    if (IsKeyPressed(KEY_BACKSPACE) && !fcm_terminal_feed(term, "\b \b", 3)) return false;

    const FcmTermView *view = fcm_terminal_view(term, true);
    if (!view) return false;
    int painted = fcm_surface_update(surface, view->ids, COLS * ROWS, paint, (void *)view);
    if (painted < 0) return false;
    BeginDrawing();
    ClearBackground((Color){5, 11, 17, 255});
    panels(layout, hover, painted);
    FcmRect center = layout->panels[FCM_TERMINAL];
    fcm_surface_draw(surface, center.x + (center.width - COLS * W) / 2, center.y + 76);
    EndDrawing();
    return true;
}

int main(int argc, char **argv)
{
    bool check = argc == 2 && !strcmp(argv[1], "--check");
    bool smoke = argc == 2 && !strcmp(argv[1], "--smoke");
    if (argc > 1 && !check && !smoke) return 2;
    FcmUi *ui = fcm_create();
    FcmTerminal *term = fcm_terminal_create(COLS, ROWS, discard, NULL);
    const char hello[] = "FCMCPUx is ready.\r\nType here. Your text stays in this window.\r\n\r\n> ";
    bool ok = ui && term;
    if (ok && check) {
        ok = fcm_terminal_feed(term, "OK", 2);
        const FcmTermView *v = fcm_terminal_view(term, true);
        const FcmLayout *l = fcm_layout(ui, 1120, 720);
        ok = ok && v && v->cells[1].chars[0] == 'K' && fcm_panel_at(l, 560, 200) == FCM_TERMINAL;
        if (ok) puts("PASS: FCMCPUx layout and terminal, no window or shell");
    } else if (ok) {
        SetTraceLogLevel(LOG_WARNING);
        SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
        InitWindow(1120, 720, "FCMCPUx / Console");
        ok = IsWindowReady();
        if (ok) {
            SetWindowMinSize(1060, 600);
            SetTargetFPS(60);
            FcmSurface *surface = fcm_surface_create(COLS, ROWS, W, H);
            ok = surface && fcm_terminal_feed(term, hello, sizeof(hello) - 1);
            while (ok && !WindowShouldClose()) {
                ok = frame(ui, term, surface);
                if (smoke) break;
            }
            fcm_surface_destroy(surface);
            CloseWindow();
        }
    }
    fcm_terminal_destroy(term);
    fcm_destroy(ui);
    if (!ok) fputs("Console initialization or render failed\n", stderr);
    return ok ? 0 : 1;
}
