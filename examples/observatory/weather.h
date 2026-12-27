/* Observatory adapter data. The app never owns a network connection. */
#ifndef OBSERVATORY_WEATHER_H
#define OBSERVATORY_WEATHER_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "mission_data.h"

/* Keep the original weather and GP packet numbers stable for replay. */
enum { AURORA, RADIO, SURFACE, KP, SCALES, XRAY, GP, WIND=GP+SPACECRAFT, IMF, FLARES,
       SPECTRUM, BURST, LAUNCHES, DSN, FLEET, BOOSTER, PRODUCTS };
enum { HISTORY=360, GAP=65535, BZ_ZERO=30000, MAX_FLARES=256 };
enum { OTHER, RAIN, SNOW, THUNDER, FOG, CONDITIONS };
enum { STATIONS = 8192, REPORT_BYTES = 16, MAX_UPDATE = 5 + STATIONS * REPORT_BYTES };
enum { NO_PAUSE=1, NO_SPEED=2, NO_SCALE=4, BOOSTER_RATE=8, RADIO_RATE=16 };

typedef struct {
    float lat, lon;
    unsigned minute;
    char id[5];
    int temp, wind, gust, condition;
} Station;

typedef struct {
    unsigned minute;
    char band;
    unsigned tenths;
} Flare;

enum { RADIO_CHANNELS=200, RADIO_BINS=300, RECEIVER_BYTES=24 };
typedef struct {
    unsigned khz;
    int median;
    uint8_t peak[RADIO_BINS], offset[RADIO_BINS]; /* raw counts and quarter seconds */
} RadioChannel;

typedef struct {
    uint64_t start_ms;
    char receiver[RECEIVER_BYTES];
    int bins, count, strongest;
    float activity[RADIO_BINS]; /* mean positive excess across channels */
    RadioChannel channels[RADIO_CHANNELS];
} Spectrum;

typedef struct Weather {
    unsigned now, request, failed, at[PRODUCTS], forecast, generation;
    unsigned second;
    int launch_retry; /* Android: seconds until retry, -1 during retry, 0 otherwise. */
    bool launch_limited;
    Elements elements[SPACECRAFT];
    /* Observer editor ↔ adapter. Only a chosen coordinate pair crosses this
     * boundary. Echo the prompt for one frame, negated on dismissal. */
    int place_prompt, place_reply;
    double place_lat, place_lon;
    int webcast; /* One-frame request for a video chooser, launch index + 1. */
    unsigned controls; /* Studio controls supported by the current view. */
    bool reduce_motion; /* Local adapter preference for decorative transitions. */
    uint8_t oval[181*360], kp[HISTORY], scales[3];
    uint16_t radio[90*90]; /* tenths of MHz */
    unsigned max_radio;
    uint32_t flux[HISTORY]; /* GOES 0.1-0.8 nm, nW/m²; zero for missing minutes */
    /* Each series ends at its own at[kind]. GAP is missing, including at L1. */
    uint16_t wind[HISTORY], bz[HISTORY]; /* 0.1 km/s, 0.01 nT + BZ_ZERO */
    Flare flares[MAX_FLARES];
    int flare_count;
    Spectrum spectra[2]; /* recent and catalogued observations stay separate */
    Missions missions;
    Station stations[STATIONS];
    int count;
#ifdef FCM_GLOBE_VULKAN
    /* Per-view Android adapter resource, outside the replayable scene state. */
    struct GlobeGpu *gpu;
#endif
} Weather;

/* Great-circle distance in km. All coordinates are degrees, east positive. */
static inline float weather_distance(const Station *p, float lon, float lat)
{
    const float rad=.017453292519943295f;
    float a=sinf((p->lat-lat)*rad*.5f), b=sinf((p->lon-lon)*rad*.5f);
    float h=a*a+cosf(lat*rad)*cosf(p->lat*rad)*b*b;
    return 12742*asinf(sqrtf(fminf(1,fmaxf(0,h))));
}

/* A 3 s bin stores the largest of twelve sweeps and its index. No partially
 * observed bins. Check every channel before overwriting the cached file. */
static inline bool spectrum_update(Spectrum *r, const uint8_t *p, size_t size, unsigned at, bool archive)
{
    if (size<11+RECEIVER_BYTES) return false;
    uint64_t start=((uint64_t)weather_u32(p)<<32) | weather_u32(p+4);
    int bins=(int)weather_u16(p+8), count=p[10];
    size_t stride=5+2*(size_t)bins;
    if (bins<290 || bins>RADIO_BINS || count<32 || count>RADIO_CHANNELS ||
        size!=11+RECEIVER_BYTES+count*stride || !start || start>at*60000ULL ||
        (start+bins*3000u-250)/60000!=at || start<r->start_ms) return false;
    const uint8_t *name=p+11;
    if (!name[0] || name[RECEIVER_BYTES-1]) return false;
    for (int i=0; i<RECEIVER_BYTES; ++i) {
        int c=name[i];
        if (c && ((i && !name[i-1]) || (!(c>='a' && c<='z') && !(c>='A' && c<='Z') &&
            !(c>='0' && c<='9') && c!='-' && c!=' '))) return false;
    }
    if (archive && (start/1000!=1716029100 || strcmp((const char *)name,"BIR 01"))) return false;
    p=name+RECEIVER_BYTES;
    unsigned previous=0;
    for (int j=0; j<count; ++j) {
        const uint8_t *q=p+j*stride;
        unsigned khz=weather_u32(q);
        if (khz<=previous || khz<1000 || khz>2000000 || !q[4] || q[4]==255) return false;
        previous=khz;
        bool any=false;
        for (int i=0; i<bins; ++i) {
            int value=q[5+i*2], offset=q[6+i*2];
            if (value==255 || offset>=12 || (!value && offset)) return false;
            if (value) any=true;
        }
        if (!any) return false;
    }
    r->start_ms=start;
    r->bins=bins;
    r->count=count;
    memcpy(r->receiver,name,RECEIVER_BYTES);
    int sum[RADIO_BINS]={0}, seen[RADIO_BINS]={0};
    for (int j=0; j<count; ++j,p+=stride) {
        RadioChannel *ch=&r->channels[j];
        ch->khz=weather_u32(p);
        ch->median=p[4];
        for (int i=0; i<bins; ++i) {
            ch->peak[i]=p[5+2*i];
            ch->offset[i]=p[6+2*i];
            if (ch->peak[i]) ++seen[i];
            if (ch->peak[i]>ch->median) sum[i]+=ch->peak[i]-ch->median;
        }
    }
    r->strongest=-1;
    for (int i=0; i<bins; ++i) {
        r->activity[i]=seen[i]*2>=count ? (float)sum[i]/seen[i] : -1;
        if (r->activity[i]>=0 && (r->strongest<0 || r->activity[i]>r->activity[r->strongest]))
            r->strongest=i;
    }
    return true;
}

/* Studio and Android normalize products off the draw thread. Each update
 * starts with a product byte and a big-endian UTC Unix minute. Validate an
 * entire product before replacing the previous snapshot, including on replay. */
static inline bool weather_update(Weather *w, const uint8_t *p, size_t size)
{
    if (size < 5 || size > MAX_UPDATE || *p >= PRODUCTS) return false;
    unsigned kind = *p, at = weather_u32(p+1);
    if (!at || at > w->now+5 || at < w->at[kind]) return false;
    p += 5;
    size -= 5;
    switch (kind) {
    case AURORA:
        if (size != 4 + sizeof w->oval || weather_u32(p) < at || weather_u32(p) > at+180)
            return false;
        for (size_t i=4; i<size; ++i) if (p[i] > 100) return false;
        w->forecast = weather_u32(p);
        memcpy(w->oval,p+4,sizeof w->oval);
        break;
    case RADIO:
        if (size != sizeof w->radio) return false;
        for (size_t i=0; i<size; i+=2) if (weather_u16(p+i) > 1000) return false;
        w->max_radio = 0;
        for (size_t i=0; i<size; i+=2) {
            w->radio[i/2] = (uint16_t)weather_u16(p+i);
            if (w->radio[i/2]>w->max_radio) w->max_radio=w->radio[i/2];
        }
        break;
    case SURFACE:
        if (!size || size % REPORT_BYTES) return false;
        for (size_t i=0; i<size; i+=REPORT_BYTES) {
            const uint8_t *r = p+i;
            for (int j=0; j<4; ++j)
                if (!(r[j]>='A' && r[j]<='Z') && !(r[j]>='0' && r[j]<='9')) return false;
            if (weather_u32(r+4)>at || weather_u16(r+8)>18000 ||
                weather_u16(r+10)>36000 || r[15]>=CONDITIONS) return false;
        }
        w->count = (int)(size / REPORT_BYTES);
        for (int i=0; i<w->count; ++i, p+=REPORT_BYTES) {
            Station *r = &w->stations[i];
            memcpy(r->id,p,4);
            r->id[4] = 0;
            r->minute = weather_u32(p+4);
            r->lat = ((int)weather_u16(p+8)-9000)*.01f;
            r->lon = ((int)weather_u16(p+10)-18000)*.01f;
            r->temp = (int)p[12]-100;
            r->wind = p[13];
            r->gust = p[14];
            r->condition = p[15];
        }
        break;
    case KP:
        /* 360 one-minute samples, in thirds of a Kp unit. 255 means a gap. */
        if (size != sizeof w->kp || p[size-1] > 27) return false;
        for (size_t i=0; i<size; ++i) if (p[i]>27 && p[i]!=255) return false;
        memcpy(w->kp,p,size);
        break;
    case SCALES:
        if (size != 3 || p[0]>5 || p[1]>5 || p[2]>5) return false;
        memcpy(w->scales,p,size);
        break;
    case XRAY:
        if (size != sizeof w->flux || !weather_u32(p+size-4)) return false;
        for (size_t i=0; i<size; i+=4) if (weather_u32(p+i)>1000000000) return false;
        for (size_t i=0; i<size; i+=4) w->flux[i/4] = weather_u32(p+i);
        break;
    case WIND:
    case IMF: {
        if (size!=2*HISTORY || weather_u16(p+size-2)==GAP) return false;
        for (size_t i=0; i<size; i+=2) {
            unsigned v=weather_u16(p+i);
            if (v!=GAP && (kind==WIND ? v<1 || v>40000 : v>2*BZ_ZERO)) return false;
        }
        uint16_t *dest=kind==WIND ? w->wind : w->bz;
        for (size_t i=0; i<size; i+=2) dest[i/2]=(uint16_t)weather_u16(p+i);
        break;
    }
    case FLARES:
        /* The event list has no publication time. 'at' is the fetch minute;
         * an empty report is valid. Each peak has its own UTC and NOAA class. */
        if (size%7 || size>7*MAX_FLARES) return false;
        for (size_t i=0; i<size; i+=7) {
            unsigned t=weather_u32(p+i);
            if (!t || t>at+5 || (i && t<=weather_u32(p+i-7)) ||
                !memchr("ABCMX",p[i+4],5) || weather_u16(p+i+5)>9999) return false;
        }
        w->flare_count=(int)(size/7);
        for (int i=0; i<w->flare_count; ++i,p+=7)
            w->flares[i]=(Flare){weather_u32(p),(char)p[4],weather_u16(p+5)};
        break;
    case SPECTRUM:
    case BURST:
        if (!spectrum_update(&w->spectra[kind-SPECTRUM],p,size,at,kind==BURST)) return false;
        break;
    case LAUNCHES:
        if (!launch_update(&w->missions,p,size,at)) return false;
        break;
    case DSN:
        if (!network_update(&w->missions,p,size,at)) return false;
        break;
    case FLEET:
        if (!fleet_update(&w->missions,p,size,at)) return false;
        break;
    case BOOSTER:
        if (!booster_update(&w->missions,p,size,at)) return false;
        break;
    default: {
        unsigned i=kind-GP;
        if (i>=SPACECRAFT || size!=68 || weather_u32(p)!=norad[i]) return false;
        Elements e=weather_elements(p+4);
        if (!elements_valid(e) || (unsigned)(e.epoch/60)!=at ||
            e.epoch<w->elements[i].epoch) return false;
        w->elements[i]=e;
        break;
    }
    }
    w->at[kind] = at;
    ++w->generation; /* A correction can carry the same observation time. */
    return true;
}

static inline unsigned weather_age(const Weather *w, int kind)
{
    return w->now > w->at[kind] ? w->now - w->at[kind] : 0;
}

static inline bool weather_stale(const Weather *w, int kind)
{
    if (kind==BURST || kind==BOOSTER) return false; /* dated historical replay */
    if (kind==DSN) {
        uint64_t now=w->now*60ULL+w->second, at=w->missions.timestamp;
        return at>now+5 || now>at+45;
    }
    if (kind==FLEET || kind==LAUNCHES)
        return !w->now || w->at[kind]>w->now+5 || weather_age(w,kind)>1440;
    return !w->now || w->at[kind] > w->now+5 ||
           weather_age(w,kind) > (kind==SURFACE ? 30u : kind==SPECTRUM ? 60u : 15u) ||
           (kind==AURORA && w->forecast > w->at[AURORA] && w->forecast < w->now);
}

static inline const char *weather_status(const Weather *w, int kind)
{
    bool failed=(w->failed & (1u<<kind))!=0;
    if (kind==LAUNCHES && (!w->at[kind] || weather_stale(w,kind))) {
        if (w->launch_retry<0) return "RETRYING";
        if (w->launch_limited && w->launch_retry>0) return "RATE LIMITED";
    }
    if (!w->at[kind]) return failed ? "UNAVAILABLE" : "LOADING";
    if (weather_stale(w,kind)) return "STALE";
    if (kind==LAUNCHES && weather_age(w,kind)>=20) return "CACHED";
    return failed ? "CACHED" : NULL;
}

static inline bool weather_available(const Weather *w, int kind)
{
    return w->at[kind] && !weather_stale(w,kind);
}

/* Instantaneous level in the GOES long band. NOAA reports flare events
 * separately; a local maximum alone does not establish an event. */
static inline unsigned xray_unit(unsigned flux, char *letter)
{
    unsigned unit=10, band=0;
    while (band<4 && flux>=10*unit) { unit*=10; ++band; }
    *letter="ABCMX"[band];
    return unit;
}

/* Bilinear interpolation between grid samples. NOAA's OVATION grid runs
 * east from Greenwich; D-RAP cell centers start at 178 W, 89 N. */
static inline float weather_sample(const Weather *w, int kind, float lon, float lat)
{
    int width = kind==AURORA ? 360 : 90;
    float x = kind==AURORA ? lon : (lon+178)*.25f;
    float y = kind==AURORA ? 90-lat : (89-lat)*.5f;
    y = fmaxf(0,fminf(kind==AURORA ? 180 : 89,y));
    int i = (int)floorf(x), j = (int)y;
    float dx = x-i, dy = y-j;
    int a = (i%width+width)%width, b = (a+1)%width;
    float value = 0;
    for (int row=0; row<2; ++row) {
        if (row && dy==0) break;
        int k = (j+row)*width;
        float v = kind==AURORA ? w->oval[k+a]*(1-dx)+w->oval[k+b]*dx :
                                 (w->radio[k+a]*(1-dx)+w->radio[k+b]*dx)*.1f;
        value += v * (row ? dy : 1-dy);
    }
    return value;
}

/* Low-precision solar ephemeris: mean anomaly and ecliptic longitude
 * relative to J2000, then right ascension minus Greenwich sidereal time.
 * Both returned angles are radians, longitude positive east. */
static inline void subsolar(double minute, float *lon, float *lat)
{
    const double rad = .017453292519943295;
    double d = minute/1440.0 - 10957.5;
    double g = (357.529 + .98560028*d)*rad;
    double e = (23.439 - .00000036*d)*rad;
    double l = (280.459 + .98564736*d + 1.915*sin(g) + .020*sin(2*g))*rad;
    double ra = atan2(cos(e)*sin(l),cos(l));
    *lon = (float)remainder(ra-(280.46061837+360.98564736629*d)*rad,360*rad);
    *lat = (float)asin(sin(e)*sin(l));
}

#endif
