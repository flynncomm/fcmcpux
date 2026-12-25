#ifndef OBSERVATORY_OBSERVER_H
#define OBSERVATORY_OBSERVER_H

#include "sky.h"

enum { SITE_BROWSE, SITE_COORDS, SITE_ZIP };
enum { SITE_WORLD, SITE_REGION, SITE_CITY, SITE_CLOSE, SITE_BLOCK };
enum { GLOBE_IDLE, GLOBE_TURN, GLOBE_PICK };
typedef struct {
    int x, y;
    Site origin, point;
    double east, north; /* center velocity in degrees per second */
    bool grabbed, moved, brake, coasting, centered;
} GlobeSpin;

int globe_spin(FcmStage *s, int event, GlobeSpin *spin, Site *center, int cx, int cy, int radius);
void globe_sight(FcmCanvas *c, const FcmTheme *theme, int x, int y, bool centered);

typedef struct {
    char number[2][13], zip[6], label[32], detail[32];
    Site center;
    GlobeSpin spin;
    int field, panel, zoom, filter, press_x, press_y;
    bool open, replace, pending, moved;
    int ticket;
} SiteEditor;

void site_open(SiteEditor *editor, Site site);
void site_fill(SiteEditor *editor, Site center, int zoom, const char *label, const char *detail);
void site_map(FcmStage *s, SiteEditor *editor, const struct Weather *w, bool browse);
void site_globe(FcmCanvas *c, const FcmTheme *t, const struct Weather *w, Site center,
                int x, int y, int radius);
/* True only on an explicit Apply or Clear site. */
bool site_editor(FcmStage *s, SiteEditor *editor, Site *site, Site aim, struct Weather *adapter,
                 Site *preview);

#endif
