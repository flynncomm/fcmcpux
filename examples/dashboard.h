#ifndef FCM_DASHBOARD_H
#define FCM_DASHBOARD_H

#include "grid.h"

typedef struct {
    bool caps, shift, ctrl, alt, private;
} Keyboard;

typedef struct Directory Directory;
Directory *directory_open(void);
void directory_close(Directory *d);
void directory_toggle(Directory *d, bool dotfiles);
const char *directory_path(const Directory *d);
/* Collect completed work and update the cached city before BeginDrawing.
 * A zero file panel denotes the non-navigating Input Lab. */
void directory_update(Directory *d, Grid *g, FcmRect panel, FcmRect text,
                      int cols, int shell_pid, bool interactive);
/* Use the same selection and resolved cell backgrounds as grid_present. */
void directory_terminal(Directory *d, Grid *g, FcmRect panel, FcmRect area,
                        const FcmTermView *view, FcmSpan selected, int pid, bool active);
bool directory_follows(const Directory *d);
int scroll_top(int top, int count, int cols, int rows, float wheel);
void files(Type *t, FcmRect area, Directory *d, bool interactive);
FcmRect key_area(FcmRect panel);
int keyboard(Type *type, FcmRect area, Keyboard *kb, Vector2 click);

#endif
