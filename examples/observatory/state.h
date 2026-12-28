#ifndef OBSERVATORY_STATE_H
#define OBSERVATORY_STATE_H

#include "app.h"
#include "gazetteer.h"
#include "missions.h"
#include "motion.h"
#include "observer.h"
#include "scope.h"
#include "solar_radio.h"
#include "weather.h"

typedef struct {
    float lon, lat;
    int layer;
    bool pinned;
    GlobeSpin spin;
} MapView;

typedef struct {
    SolarRadio signal;
    Site earth;
    GlobeSpin spin;
    int page;
    Tracking tracking;
    float orbit_speed;
    Scope scope;
    WeatherDetail detail;
    LaunchView launch;
    NetworkView network;
    bool ready, manual;
    FcmSpring tab;
    MapView map;
    SkyView chart;
    Site site;
    SiteEditor editor;
    Motion motion;
    /* Previous static frame. Never persist a framebuffer or service pointer. */
    bool settled, remote, studio;
    unsigned theme, minute, second, generation, failed, request, controls;
    float scale;
} Observatory;

void observatory_init(Observatory *o, float speed);
float tab_position(int page);
void aim_at(MapView *m, Site site);

#endif
