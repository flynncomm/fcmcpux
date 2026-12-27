#ifndef OBSERVATORY_MISSIONS_H
#define OBSERVATORY_MISSIONS_H

#include "observer.h"
#include "tracking.h"

enum { LAUNCH_PAGE=4, NETWORK_PAGE=5 };
enum { PADS, PLAN, OBJECTS, REPLAY };
typedef struct {
    Site center, aim;
    GlobeSpin spin;
    bool rotate, seeking, paused;
} MissionGlobe;

typedef struct {
    MissionGlobe globe;
    uint8_t id[16];
    int mode, event, page, index, speed;
    unsigned catalog;
    double cursor;
    bool selected, stopped, brief;
    int report, history_page, text_page;
    unsigned report_at;
} LaunchView;

typedef struct {
    MissionGlobe globe;
    Link selected;
    int station, index;
    bool detail, still;
    double phase, yaw;
} NetworkView;

bool mission_track(FcmStage *s, const LaunchView *v, const Weather *w, Tracking *tracking);
void launch_view(FcmStage *s, LaunchView *v, const FcmTheme *t, Weather *w, Site site);
void network_view(FcmStage *s, NetworkView *v, const FcmTheme *t, Weather *w, Site site);
void mission_footer(FcmCanvas *c, const FcmTheme *t, const LaunchView *v, const NetworkView *d);
bool mission_still(const LaunchView *v, const NetworkView *d);
#endif
