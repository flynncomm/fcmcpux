#ifndef FCM_COMPOSITION_H
#define FCM_COMPOSITION_H

#include "grid.h"
#include <CoreFoundation/CFString.h>

struct GLFWwindow;
/* The Cocoa client owns marked text. The terminal owns committed text only.
 * Publish the insertion point in logical coordinates before dispatching events.
 * Passing a null renderer only updates the input client (no GL required). */
bool composition_update(struct GLFWwindow *window, Type *type, const FcmTermView *view,
                        FcmRect area, bool show);
void composition_set(Type *type, CFStringRef text, CFRange selected, int width);
void composition_draw(Type *type, const FcmTermView *view, FcmRect area);

#endif
