#ifndef OBSERVATORY_TRACKING_H
#define OBSERVATORY_TRACKING_H

#include "orbit.h"
#include "weather.h"

enum { TRACK, GLOBE, PASSES, DETAILS, VIEWS };
enum { SAMPLES=180 };
typedef struct {
    Orbit model;
    int satellite, view, mask, frequency;
    bool chooser, archive, valid, paused, sky;
    double at, anchor, period, track_time, pass_time, now, crossing;
    Position current;
    Site site;
    Schedule schedule;
    bool predicted;
    Ground track[2*SAMPLES+1];
    Ground markers[SPACECRAFT];
    bool marked[SPACECRAFT];
    Ground center, origin;
    Scene scene;
    int zoom, press_x, press_y;
    bool moved;
} Tracking;

void tracking_input(FcmStage *s, Tracking *v, Weather *w, Site site);
void tracking_draw(FcmStage *s, Tracking *v, const FcmTheme *t, const Weather *w,
                   const unsigned char land[static 16384]);
void tracking_globe(FcmCanvas *c, const Tracking *v, const FcmTheme *t, Site center,
                    int x, int y, int radius);
void tracking_footer(FcmCanvas *c, const Tracking *v, const FcmTheme *t);
void tracking_header(FcmCanvas *c, const Tracking *v, const FcmTheme *t);
void tracking_sky(FcmStage *s, const Tracking *v, const FcmTheme *t);
#endif
