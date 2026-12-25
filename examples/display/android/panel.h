#ifndef FCM_ANDROID_PANEL_H
#define FCM_ANDROID_PANEL_H

#include "scenes.h"

/* Owned by one Activity. Only its UI thread changes the buffers. */
typedef struct {
    uint16_t pixels[2][WIDTH * HEIGHT];
    uint8_t video[VIDEO_BYTES];
    unsigned front;
} Panel;

bool panel_demo(Panel *panel, unsigned mode, FcmTouch touch);
bool panel_receive(Panel *panel, const uint8_t *data, size_t bytes);

#endif
