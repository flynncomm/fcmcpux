#ifndef FCM_SMOKE_H
#define FCM_SMOKE_H
#include "../examples/input.h"

enum Stage {
    PROMPT, TTY, RESIZING, CONFIRM_SIZE, STREAM, DISPLAY, INSERTED, ERASED, REDRAW, EXITING
};

typedef struct {
    enum Stage stage;
    int initial_cols, master, verified, observations;
    pid_t pid;
    bool close, wide;
    const char *path;
    Image partial;
    size_t pixels;
} Smoke;

bool check_owner(const Session *s);
void smoke_stop(GLFWwindow *window, const Console *c, const Smoke *test,
                const char *reason, double start, double last_read);
bool matches(const FcmTermView *v, int row, const char *text);
bool contains(const FcmTermView *v, const char *text);
void send_line(Console *c, const char *text);
bool exercise(Console *c, Smoke *test, const FcmTermView *v, FcmSurface *surface,
                     int key, int painted);
bool compare_frame(Smoke *test, FcmRect r, int columns);

#endif
