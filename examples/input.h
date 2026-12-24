#ifndef FCM_INPUT_H
#define FCM_INPUT_H

#include "dashboard.h"
#include "session.h"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

typedef struct Console Console;
struct Console {
    FcmTerminal *term;
    Session session;
    Keyboard keyboard;
    int cols, rows;
    bool smoke, focused;
    bool consumed[GLFW_KEY_LAST + 1];
    double activity;
    void (*action)(Console *, const char *);
    void (*copy)(const char *);
    const char *(*clipboard)(void);
    const char *notice;
    bool warning;
    double until;
    Directory *directory;
    int anchor, end;
    bool selecting, selected;
};

/* Install after setting the Console as the window's user pointer. */
void input_install(GLFWwindow *window);
void on_key(GLFWwindow *window, int key, int scan, int action, int mods);
void on_char(GLFWwindow *window, unsigned code);
void input_blur(Console *c);
void on_screen(Console *c, int key);
void special(Console *c, int key, unsigned mods);
void console_action(Console *c, const char *action);
FcmSpan selection(Console *c, const FcmTermView *v, FcmRect area, bool active);
char *selected_text(const FcmTermView *v, int first, int last);
bool paste(Console *c, const char *text);
void notice(Console *c, const char *text, bool warning);

#endif
