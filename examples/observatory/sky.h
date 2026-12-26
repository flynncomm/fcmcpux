#ifndef OBSERVATORY_SKY_H
#define OBSERVATORY_SKY_H

#include "app.h"

/* Example data contract. The separately licensed table is described in SKY.md.
 * J2000 RA/Dec and orientations in degrees; missing measurements are NaN.
 * PA increases north through east. Inclination is zero for a face-on disk. */
enum { OPEN_NGC=1, HYG=2, CS4G=4, VDM=8, IR_AXIS=16, HUBBLE=32, CLOUDS=64, KRAUSE=128 };
typedef struct {
    char id[24], name[28], kind[7], subtype[16], constellation[4];
    unsigned char messier, source;
    char band;
    float ra, dec, pc, mag, bv, rv, redshift; /* parsecs, apparent mag, B-V, km/s, z */
    float major, minor, pa, incl;           /* full axes in arcmin, then degrees */
    float image_pa; /* angle of the apparent ellipse; disk PA can differ */
} SkyObject;

extern const SkyObject sky_objects[];
extern const int sky_count;

typedef struct { float x, y, z; } SkyVector;
typedef struct { SkyVector east, north, sight; } SkyBasis;
typedef struct { float x, y; } SkyPoint;
typedef struct { double lat, lon; bool active; } Site;
/* Horizontal frame in catalog coordinates. The sight vector is the zenith.
 * Meridian points to the equator at the upper transit. */
typedef struct {
    SkyBasis axes;
    SkyVector meridian, pole, sun;
    Site site;
    unsigned utc; /* Unix minutes */
} Horizon;
typedef struct {
    float alt, az; /* geometric degrees; azimuth clockwise from true north or NaN */
    int rise, transit, set; /* minutes until next event, -1 if none */
} SkyLook;
enum { MILKY_WAY, ECLIPTIC, SOLAR_EQUATOR, SKY_PLANES };
enum { ALL_SKY, STARS, NEBULAE, CLUSTERS, GALAXIES, DISKS, SKY_FILTERS };
enum { SKY_RESULTS=6 };

SkyBasis sky_basis(float ra, float dec);
SkyVector sky_pole(int plane);
SkyVector sky_disk(const SkyObject *object, bool flip);
float sky_angle(SkyVector a, SkyVector b);
/* Stereographic chart, origin at center. North up, east left at the center.
 * scale = half chart width / tan(horizontal field of view / 4). */
bool sky_project(SkyBasis view, SkyVector ray, float scale, SkyPoint *point);
SkyPoint sky_axis(SkyBasis view, const SkyObject *object);
bool sky_matches(const SkyObject *object, int filter);
int sky_find(const char *query, int offset, int results[SKY_RESULTS]);
Horizon sky_horizon(Site site, unsigned utc);
SkyLook sky_look(const Horizon *h, SkyVector ray);

typedef struct { int x, y, w, index; } SkyCaption;
typedef struct {
    float ra, dec, yaw, pitch;
    int selected, zoom, filter, press_x, press_y, offset;
    bool compare, flip, moved, panned, search, guide, catalog, hidden[SKY_PLANES];
    char query[28];
    SkyCaption captions[10];
    int caption_count;
} SkyView;

void sky_reset(SkyView *view);
#define SKY_CHART_REGION "Star chart"
/* Shared by Sky and the application's footer controls. */
void sky_panel(FcmCanvas *c, const FcmTheme *t, int x, int y, int w, int h, int radius, uint32_t fill);
void sky_view(FcmStage *stage, SkyView *view, const FcmTheme *theme, const Horizon *local);

#endif
