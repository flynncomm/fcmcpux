#ifndef OBSERVATORY_ANDROID_GLOBE_H
#define OBSERVATORY_ANDROID_GLOBE_H

#include "../weather.h"

typedef struct GlobeGpu GlobeGpu;

/* Scalar push constants shared with globe.comp. Radius is in physical pixels.
 * Layer -1 uses Orbit lighting; SURFACE draws daylight without a model grid. */
typedef struct {
    int32_t radius, layer;
    float longitude, sine, cosine, east, north, forward;
    uint32_t water, coast, secondary, accent, background;
} GlobeParams;

GlobeGpu *globe_create(void);
void globe_destroy(GlobeGpu *gpu);

/* One submission at a time. Draw the CPU halo before waiting for the disk.
 * NULL from finish selects the software path. A successful result is a
 * (2*radius+1) square of RGB565, valid inside the disk until the next submit. */
bool globe_submit(GlobeGpu *gpu, const GlobeParams *params, const Weather *weather,
                  const unsigned char land[static 16384]);
const uint16_t *globe_finish(GlobeGpu *gpu);

#endif
