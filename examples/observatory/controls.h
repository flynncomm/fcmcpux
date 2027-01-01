#ifndef OBSERVATORY_CONTROLS_H
#define OBSERVATORY_CONTROLS_H

#include "fcmcpux_stage.h"

/* Center the navigation panel on row 31 without changing touch regions. */
enum { OBS_HEADER_TOP=3, OBS_HEADER_BOTTOM=60, OBS_HEADER_HEIGHT=OBS_HEADER_BOTTOM-OBS_HEADER_TOP };

typedef enum {
    ICON_NONE, ICON_ROCKET, ICON_DISH, ICON_STARS, ICON_SATELLITE, ICON_SIGNAL,
    ICON_TRACE, ICON_WEATHER, ICON_PIN, ICON_TRACK, ICON_GLOBE, ICON_PASS,
    ICON_INFO, ICON_LIST, ICON_CLOCK, ICON_PLAY, ICON_PAUSE, ICON_RESET,
    ICON_SPIN, ICON_TARGET, ICON_FIND, ICON_ZOOM, ICON_MINUS, ICON_PLUS,
    ICON_PREV, ICON_NEXT, ICON_UP, ICON_DOWN, ICON_SUN, ICON_CLOSE, ICON_BACKSPACE,
    ICON_CHECK, ICON_LAYERS, ICON_BOLT, ICON_PEAK
} ObsIcon;

typedef struct {
    const char *name;
    ObsIcon icon;
} ObsChoice;

/* Apply after fitting the label. Icons and button geometry use the design size. */
static inline float obs_caption_height(float size) { return size-2; }

/* The last drag sample can arrive with finger-up. Older recordings use
 * (0,0) for a release without coordinates. Do not apply a position twice. */
static inline bool obs_drag_sample(const FcmStage *s, int event)
{
    FcmStageTouch t=s->input.touch;
    return (event&FCM_HIT) || ((event&FCM_RELEASE) && (t.x || t.y) &&
                               (t.x!=s->previous.x || t.y!=s->previous.y));
}

/* Center the symbol and label as one unit. The caller owns the background
 * and hit region, including the translucent panels on the star chart. */
void obs_caption(FcmCanvas *c, float cx, float cy, int width, int size, uint32_t ink,
                 ObsIcon icon, const char *label);
void obs_button(FcmCanvas *c, const FcmTheme *t, int x, int y, int w, int h,
                ObsIcon icon, const char *label, bool active);

/* Immediate buttons retain the label and call site for Studio inspection. */
bool obs_action_at(FcmStage *s, ObsIcon icon, const char *label, int x, int y, int w, int h,
                   const char *file, int line);
#define obs_action(s,...) obs_action_at(s,__VA_ARGS__,__FILE__,__LINE__)

#endif
