#ifndef OBSERVATORY_MOTION_H
#define OBSERVATORY_MOTION_H

#include "app.h"

/* Each bit describes a distinct presentation, never a specific observation. */
typedef enum {
    STILL_VIEW, GROUND_VIEW, EARTH_VIEW, PASS_VIEW, CHART_VIEW, PLANE_VIEW,
    SIGNAL_WAIT, WATERFALL_VIEW, SPECTRUM_VIEW, DOPPLER_VIEW, SOLAR_VIEW, WIND_VIEW,
    WEATHER_VIEW, KP_VIEW, XRAY_VIEW, PAD_VIEW, PLAN_VIEW, FLEET_VIEW, FLIGHT_VIEW,
    NETWORK_VIEW, DISH_VIEW, SITE_VIEW, PASSES_VIEW, DETAILS_VIEW, SCALES_VIEW,
    BRIEF_VIEW, SCOPE_WAIT, HISTORY_WAIT, FLIGHT_WAIT, PLAN_EMPTY, VIEW_COUNT
} Instrument;

typedef struct {
    uint32_t seen;
    Instrument active;
    float seconds, focus;
    bool docking;
} Motion;

bool motion_intro(FcmStage *s, Motion *m, const FcmTheme *t, bool disabled);
bool motion_reveal(FcmStage *s, Motion *m, const FcmTheme *t, Instrument view, bool disabled);

#endif
