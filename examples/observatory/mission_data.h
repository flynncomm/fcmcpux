/* Bounded, pointer-free snapshots for Studio recordings and Android.
 * Every decoder validates the whole packet before publishing any row. */
#ifndef OBSERVATORY_MISSION_DATA_H
#define OBSERVATORY_MISSION_DATA_H

#include "elements.h"
#include <stdint.h>
#include <string.h>

enum { MAX_LAUNCHES=32, MAX_EVENTS=40, MAX_LINKS=96, MAX_OBJECTS=1024, FLIGHT_SECONDS=427,
       MAX_VIDEOS=3, MAX_REPORTS=25, VIDEO_URL=96 };
enum { GO=1, TBD, SUCCESS, FAILURE, HOLD, IN_FLIGHT, PARTIAL, TBC, DEPLOYED };
enum { IDLE, DOWNLINK, UPLINK };

typedef struct { int offset; char name[32]; } Milestone;
typedef struct { char url[VIDEO_URL], title[64]; } Webcast;
typedef struct { unsigned at; char text[201]; } LaunchReport;
typedef struct {
    uint8_t id[16];
    unsigned net, start, end, edited, reported;
    int status, precision, webcast, count;
    bool located;
    double lat, lon;
    char designator[9], name[64], vehicle[32], provider[24], orbit[12], country[4];
    char site[64], pad[48], note[112];
    Milestone plan[MAX_EVENTS];
    int videos, reports;
    Webcast video[MAX_VIDEOS];
    char description[1281];
    LaunchReport history[MAX_REPORTS];
} Launch;

typedef struct {
    int station, dish, direction;
    double az, el, rate, power, km;
    char craft[12], band[5];
    char activity[64];
    int wind; /* tenths of km/h, -1 if unavailable */
} Link;

typedef struct {
    unsigned catalog;
    Elements elements;
    char designator[13], name[28];
} OrbitalObject;

typedef struct {
    Launch launches[MAX_LAUNCHES];
    Link links[MAX_LINKS];
    OrbitalObject objects[MAX_OBJECTS];
    int count, signals, satellites;
    unsigned timestamp;
    uint16_t height[FLIGHT_SECONDS], speed[FLIGHT_SECONDS];
} Missions;

static inline unsigned weather_u16(const uint8_t *p)
{
    return (unsigned)p[0]*256 + p[1];
}

static inline unsigned weather_u32(const uint8_t *p)
{
    return weather_u16(p)*65536 + weather_u16(p+2);
}

static inline double weather_double(const uint8_t *p)
{
    uint64_t bits=(uint64_t)weather_u32(p)<<32 | weather_u32(p+4);
    double result;
    memcpy(&result,&bits,sizeof result);
    return result;
}

static inline Elements weather_elements(const uint8_t *p)
{
    double v[8];
    for (int j=0; j<8; ++j) v[j]=weather_double(p+8*j);
    return (Elements){v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7]};
}

static inline bool mission_field(char *out, const uint8_t *p, size_t n)
{
    if (p[n-1]) return false;
    for (size_t i=0; i<n; ++i)
        if (p[i] && (p[i]<32 || p[i]>126 || (i && !p[i-1]))) return false;
    memcpy(out,p,n);
    return true;
}

static inline bool mission_id(const char *s, bool object)
{
    if (!*s) return !object;
    for (int i=0; i<8; ++i)
        if (i==4 ? s[i]!='-' : s[i]<'0' || s[i]>'9') return false;
    if (object && !s[8]) return false;
    for (int i=8; s[i]; ++i) if (s[i]<'A' || s[i]>'Z') return false;
    return true;
}

/* Provider text and replay bytes must never choose a URL scheme or host. */
static inline bool webcast_url(char out[VIDEO_URL], unsigned service, const uint8_t *p)
{
    static const char *const prefix[]={"https://www.youtube.com/watch?v=",
        "https://x.com/i/broadcasts/","https://weibo.com/l/wblive/p/show/1022:"};
    char key[40];
    if (service<1 || service>3 || !mission_field(key,p,sizeof key) || !*key ||
        (service==1 && strlen(key)!=11)) return false;
    for (int j=0; key[j]; ++j) {
        int c=key[j];
        if (c>='0' && c<='9') continue;
        if (service!=3 && ((c>='A' && c<='Z') || (c>='a' && c<='z'))) continue;
        if (service!=1 || (c!='-' && c!='_')) return false;
    }
    strcpy(out,prefix[service-1]);
    strcat(out,key);
    return true;
}

static inline bool mission_line(char *out, size_t capacity, const uint8_t **p, const uint8_t *end)
{
    size_t n=0;
    while (n<capacity && *p<end) {
        uint8_t c=*(*p)++;
        if (c && (c<32 || c>126)) return false;
        out[n++]=(char)c;
        if (!c) return true;
    }
    return false;
}

static inline bool launch_update(Missions *m, const uint8_t *data, size_t size, unsigned at)
{
    if (!size) return false;
    int count=*data&127;
    if (!count || count>MAX_LAUNCHES) return false;
    const uint8_t *ids[MAX_LAUNCHES], *end=data+size;
    for (int pass=0; pass<2; ++pass) {
        const uint8_t *p=data+1;
        for (int i=0; i<count; ++i) {
            if (end-p<47) return false;
            Launch a={0};
            ids[i]=p;
            for (int j=0; j<i; ++j) if (!memcmp(ids[j],p,16)) return false;
            memcpy(a.id,p,16);
            a.net=weather_u32(p+16);
            a.start=weather_u32(p+20);
            a.end=weather_u32(p+24);
            a.edited=weather_u32(p+28);
            a.reported=weather_u32(p+32);
            a.status=p[36];
            a.precision=p[37];
            a.webcast=p[38];
            unsigned lat=weather_u32(p+39), lon=weather_u32(p+43);
            a.located=lat!=UINT32_MAX || lon!=UINT32_MAX;
            if ((a.located && (lat>18000000 || lon>36000000)) ||
                a.net<946684800 || a.net>=4102444800u || (a.start && a.end && a.start>a.end) ||
                a.edited<946684800 || a.edited>(at+6)*60ULL || a.reported>(at+6)*60ULL ||
                a.status<GO || a.status>DEPLOYED || a.webcast>2) return false;
            a.lat=lat/100000.0-90;
            a.lon=lon/100000.0-180;
            p+=47;
#define READ_FIELD(x) do { \
    if ((size_t)(end-p)<sizeof(x) || !mission_field(x,p,sizeof(x))) return false; \
    p+=sizeof(x); \
} while (0)
            READ_FIELD(a.designator);
            READ_FIELD(a.name);
            READ_FIELD(a.vehicle);
            READ_FIELD(a.provider);
            READ_FIELD(a.orbit);
            READ_FIELD(a.country);
            READ_FIELD(a.site);
            READ_FIELD(a.pad);
            READ_FIELD(a.note);
            if (p==end || !a.name[0] || !mission_id(a.designator,false)) return false;
            a.count=*p++;
            if (a.count>MAX_EVENTS) return false;
            for (int j=0; j<a.count; ++j) {
                if (end-p<4 || weather_u32(p)>2*604800u) return false;
                a.plan[j].offset=(int)weather_u32(p)-604800;
                if (j && a.plan[j].offset<a.plan[j-1].offset) return false;
                p+=4;
                READ_FIELD(a.plan[j].name);
                if (!a.plan[j].name[0]) return false;
            }
            /* The original recordings have no high bit or detail fields.
             * Each extended row adds up to 316 video bytes and 1800 text bytes. */
            if (*data&128) {
                if (p==end || *p>MAX_VIDEOS) return false;
                a.videos=*p++;
                for (int j=0; j<a.videos; ++j) {
                    if (end-p<41 || !webcast_url(a.video[j].url,*p,p+1)) return false;
                    p+=41;
                    READ_FIELD(a.video[j].title);
                }
                const uint8_t *limit=end-p>1800 ? p+1800 : end;
                if (!mission_line(a.description,sizeof a.description,&p,limit) ||
                    p==limit || *p>MAX_REPORTS) return false;
                a.reports=*p++;
                for (int j=0; j<a.reports; ++j) {
                    LaunchReport *r=&a.history[j];
                    if (limit-p<4) return false;
                    r->at=weather_u32(p);
                    p+=4;
                    if (r->at<946684800 || r->at>(at+6)*60ULL ||
                        !mission_line(r->text,sizeof r->text,&p,limit) || !*r->text) return false;
                }
            }
#undef READ_FIELD
            if (pass) m->launches[i]=a;
        }
        if (p!=end) return false;
    }
    m->count=count;
    return true;
}

static inline bool network_update(Missions *m, const uint8_t *p, size_t size, unsigned at)
{
    if (size<52) return false;
    unsigned stamp=weather_u32(p);
    if (stamp<946684800 || stamp>=4102444800u || stamp/60!=at || stamp<m->timestamp) return false;
    bool extended=p[4]==255;
    size_t header=extended?5:4, stride=extended?114:48;
    if ((size-header)%stride || (size-header)/stride>MAX_LINKS) return false;
    int count=(int)((size-header)/stride);
    Link links[MAX_LINKS];
    p+=header;
    for (int i=0; i<count; ++i,p+=stride) {
        int az=(int)weather_u16(p+3), el=(int)weather_u16(p+5);
        Link a={.station=p[0],.dish=p[1],.direction=p[2],.az=az==65535?-1:az/10.0,
                .el=el==65535?-1:el/10.0,.rate=weather_double(p+24),
                .power=weather_double(p+32),.km=weather_double(p+40),.wind=-1};
        if (extended) {
            unsigned wind=weather_u16(p+48);
            if ((wind>10000 && wind!=65535) || !mission_field(a.activity,p+50,sizeof a.activity))
                return false;
            if (wind!=65535) a.wind=(int)wind;
        }
        if (a.station>2 || a.dish<10 || a.dish>99 || a.direction>UPLINK ||
            a.az>360 || a.el>90 || !(a.rate>=-1 && a.rate<=1e12 && a.power>=-1000 &&
            a.power<=10000 && a.km>=0 && a.km<1e11) ||
            !mission_field(a.craft,p+7,12) || !mission_field(a.band,p+19,5) ||
            (a.direction!=IDLE)!=!!a.craft[0] ||
            (a.direction==IDLE && (*a.band || a.rate!=-1 || a.power!=-1000 || a.km!=0))) return false;
        links[i]=a;
    }
    memcpy(m->links,links,(size_t)count*sizeof *links);
    m->signals=count;
    m->timestamp=stamp;
    return true;
}

static inline bool fleet_update(Missions *m, const uint8_t *data, size_t size, unsigned at)
{
    if (!size || size%109 || size/109>MAX_OBJECTS) return false;
    int count=(int)(size/109);
    for (int pass=0; pass<2; ++pass) {
        unsigned previous=0;
        const uint8_t *p=data;
        for (int i=0; i<count; ++i,p+=109) {
            OrbitalObject a={.catalog=weather_u32(p),.elements=weather_elements(p+4)};
            if (a.catalog<=previous || a.catalog>=1000000000 || !elements_valid(a.elements) ||
                a.elements.epoch/60>=at+6 ||
                !mission_field(a.designator,p+68,13) || !mission_id(a.designator,true) ||
                !mission_field(a.name,p+81,28) || !a.name[0]) return false;
            previous=a.catalog;
            if (pass) m->objects[i]=a;
        }
    }
    m->satellites=count;
    return true;
}

static inline bool booster_update(Missions *m, const uint8_t *p, size_t size, unsigned at)
{
    if (at!=25787011 || size!=4*FLIGHT_SECONDS) return false;
    int valid=0;
    for (int i=0; i<FLIGHT_SECONDS; ++i) {
        unsigned h=weather_u16(p+4*i), v=weather_u16(p+4*i+2);
        if (h==65535 && v==65535) continue;
        if (h>1200 || v>25000) return false;
        ++valid;
    }
    if (valid<400) return false;
    for (int i=0; i<FLIGHT_SECONDS; ++i) {
        m->height[i]=(uint16_t)weather_u16(p+4*i);
        m->speed[i]=(uint16_t)weather_u16(p+4*i+2);
    }
    return true;
}
#endif
