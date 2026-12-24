#ifndef FCM_WINDOW_H
#define FCM_WINDOW_H
#include "input.h"

bool visible(GLFWwindow *window);
/* The OS can report a focused, visible window before its first exposure. */
bool window_exposed(GLFWwindow *window);
/* After swapping a frame, require focus and an exposed window before
 * starting a shell. Covering an interactive window later keeps its PTY. */
bool shell_ready(GLFWwindow *window);
/* After EndDrawing, with raylib's relative frame limiter disabled. */
void wait_frame(GLFWwindow *window, double *deadline);
bool resize(Console *c, FcmSurface **surface, FcmRect r);

#endif
