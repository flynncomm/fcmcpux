/* CelesTrak GP fields consumed by SGP4. Angles in degrees, mean motion
 * in revolutions/day and UTC epoch in fractional Unix seconds. */
#ifndef OBSERVATORY_ELEMENTS_H
#define OBSERVATORY_ELEMENTS_H

#include <math.h>
#include <stdbool.h>

typedef struct {
    double epoch, motion, eccentricity, inclination, node, perigee, anomaly, bstar;
} Elements;

enum { ISS, LANDSAT8, LANDSAT9, HST, NOAA20, GPS78, GOES18, GOES19, SES1, SPACECRAFT };
static const unsigned norad[SPACECRAFT] = {
    25544, 39084, 49260, 20580, 43013, 44506, 51850, 60133, 36516
};

/* This catalog contains only low-eccentricity, non-decaying objects.
 * Keep even malformed replay data away from SGP4's singularities. */
static inline bool elements_valid(Elements e)
{
    return e.epoch>=946684800 && e.epoch<4102444800.0 &&
           e.motion>=.95 && e.motion<=16.5 && e.eccentricity>=0 && e.eccentricity<.02 &&
           e.inclination>=0 && e.inclination<=120 && e.node>=0 && e.node<360 &&
           e.perigee>=0 && e.perigee<360 && e.anomaly>=0 && e.anomaly<360 &&
           fabs(e.bstar)<.1;
}
#endif
