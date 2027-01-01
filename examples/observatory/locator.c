/* Touch navigation and rendering for the observer's draft location. */
#include "observer.h"
#include "controls.h"
#include "gazetteer.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAD 0.017453292519943295

enum { CX=550, CY=242, R=151 };
static const int ranges[]={0,200,40,10,2};
static const char *const kinds[]={"","TOWN / CITY","AIRPORT","HELIPORT","RAIL STATION","BUS STOP / STATION"};

static uint32_t color(const FcmTheme *t, int kind)
{
    static const uint32_t colors[]={0,0,0xffc15c,0x84df96,0xc5a1ff,0xff8198};
    return kind==TOWNS ? t->accent : colors[kind];
}

static void text(FcmCanvas *c, float x, float y, float h, uint32_t ink, const char *str)
{
    fcm_label(c,x,y,h,1.4f,1,ink,str);
}

static void turn(Site *center, double east, double north)
{
    center->lon=remainder(center->lon+east,360);
    center->lat=fmax(-90,fmin(90,center->lat+north));
}

/* Follow the grabbed landmark along the line to the crosshair. Solve the
 * orthographic projection for the new center: the point's latitude stays
 * fixed, so its east component determines the longitude difference. */
static Site drag(const GlobeSpin *g, int x, int y, int cx, int cy, int r)
{
    double u=g->x-cx, v=g->y-cy, length=u*u+v*v;
    double dx=x-g->x, dy=y-g->y;
    double along=length>0 ? fmin(1,fmax(0,-(dx*u+dy*v)/length)) : 0;
    Site center=g->origin;
    double lon=remainder(g->point.lon-center.lon,360);
    if (along>0 && fabs(lon)<90) {
        double east=u*(1-along)/r, down=v*(1-along)/r;
        double lat=g->point.lat*RAD, cs=cos(lat);
        double forward=sqrt(fmax(0,cs*cs-east*east));
        double depth=sqrt(fmax(0,1-east*east-down*down));
        center.lon=g->point.lon-atan2(east,forward)/RAD;
        center.lat=(atan2(sin(lat),forward)+atan2(down,depth))/RAD;
    } else {
        /* A point beyond a pole cannot follow that path with north up.
         * Ease across the short longitude arc instead of flipping the map. */
        turn(&center,along*lon,along*(g->point.lat-center.lat));
    }
    /* Travel across that line or past either end still spins the globe,
     * even outside the disc. One radius of travel turns one radian. */
    turn(&center,-(dx+along*u)/(r*RAD),(dy+along*v)/(r*RAD));
    return center;
}

/* Only a real release can turn a drag into a fling. */
int globe_spin(FcmStage *s, int ev, GlobeSpin *g, Site *center, int cx, int cy, int r)
{
    int x=s->input.touch.x, y=s->input.touch.y;
    double dt=(double)s->elapsed;
    if (ev&FCM_PRESS) {
        Site point=place_pick(*center,0,(x-cx)/(double)r,(y-cy)/(double)r);
        *g=(GlobeSpin){.x=x,.y=y,.origin=*center,.point=point,
                       .grabbed=point.active,.brake=g->coasting};
        return GLOBE_IDLE;
    }
    if (!ev) {
        /* Freeze the displayed point before hitting Apply, a city or a keypad.
         * A cancelled contact loses capture without dispatching a release. */
        if (!g->coasting || s->input.touch.pressed || s->inspecting) {
            *g=(GlobeSpin){0};
            return GLOBE_IDLE;
        }
        /* Integrate exponential drag over real time, independent of simulation
         * speed and refresh rate. Finish the subpixel tail in one step. */
        double decay=exp(-5.5*dt);
        if (hypot(g->east,g->north)*decay<1) decay=0;
        double step=(1-decay)/5.5;
        turn(center,g->east*step,g->north*step);
        g->east*=decay;
        g->north*=decay;
        if (fabs(center->lat)==90) g->north=0;
        g->coasting=g->east!=0 || g->north!=0;
        return GLOBE_TURN;
    }
    if (!g->grabbed) return GLOBE_IDLE;
    bool up=(ev&FCM_RELEASE)!=0;
    /* Android can deliver the last motion with finger-up. A positionless
     * release (0,0) is also valid in Studio recordings. */
    if (up && !x && !y) {
        x=s->previous.x;
        y=s->previous.y;
    }
    if (abs(x-g->x)>4 || abs(y-g->y)>4) g->moved=true;
    bool moved=g->moved && (x!=s->previous.x || y!=s->previous.y);
    g->centered=g->moved && hypot(x-cx,y-cy)<=10 && hypot(g->x-cx,g->y-cy)>12;
    if (g->moved && (!up || moved)) {
        Site next=g->centered ? g->point : drag(g,x,y,cx,cy,r);
        double east=remainder(next.lon-center->lon,360), north=next.lat-center->lat;
        *center=next;
        /* A brief hold damps the launch speed, so fine positioning sticks. */
        if (dt>0) {
            double follow=1-exp(-32*dt);
            g->east+=(east/dt-g->east)*follow;
            g->north+=(north/dt-g->north)*follow;
        }
    }
    if (up) {
        g->grabbed=false;
        if (!g->moved && !g->brake) {
            *center=g->point;
            return GLOBE_PICK;
        }
        /* A precise drop into the sight takes priority over momentum. */
        if (g->centered) return GLOBE_TURN;
        double speed=hypot(g->east,g->north);
        if (speed>55 && dt<=.12) {
            double gain=fmin(520,speed-55)/speed;
            g->east*=gain;
            g->north*=gain;
            g->coasting=true;
        }
    }
    return moved ? GLOBE_TURN : GLOBE_IDLE;
}

void globe_sight(FcmCanvas *c, const FcmTheme *t, int x, int y, bool centered)
{
    if (centered) fcm_circle(c,x,y,19,2,t->highlight,1);
    fcm_circle(c,x,y,12,24,t->background,.59f);
    fcm_circle(c,x,y,10,1.7f,t->text,1);
    fcm_circle(c,x,y,3,6,t->highlight,1);
    for (int i=-1; i<=1; i+=2) {
        fcm_line(c,x+6*i,y,x+15*i,y,1.5f,t->text,1);
        fcm_line(c,x,y+6*i,x,y+15*i,1.5f,t->text,1);
    }
}

static void select_place(SiteEditor *edit, const Nearby *row)
{
    bool city=edit->zoom==SITE_WORLD;
    site_fill(edit,place_site(row->place),city ? SITE_CITY : edit->zoom,
              place_name(row->place),city ? "CITY / TAP OR DRAG TO MOVE" : kinds[row->kind]);
}

/* Every local marker is pickable, including places beyond the five rows. */
typedef struct {
    FcmCanvas *canvas;
    const FcmTheme *theme;
    int range;
    float x, y, best;
    Nearby pick;
} Markers;

static void marker(void *context, const Nearby *row)
{
    Markers *map=context;
    float x=CX+R*row->x, y=CY+R*row->y;
    if (!map->canvas) {
        float dx=x-map->x, dy=y-map->y, d=dx*dx+dy*dy;
        if (d<map->best) {
            map->best=d;
            map->pick=*row;
        }
    } else if (map->range>40) {
        fcm_circle(map->canvas,x,y,1.2f,3,color(map->theme,row->kind),.75f);
    } else {
        uint32_t ink=color(map->theme,row->kind);
        fcm_circle(map->canvas,x,y,4,8,ink,.12f);
        fcm_circle(map->canvas,x,y,1.85f,4,ink,.9f);
    }
}

/* The same label placement is used for picking and drawing. Keep the
 * crosshair clear even when several stations share a city block. */
static void captions(Markers *map, const Nearby rows[PLACE_ROWS], int count)
{
    bool used[12]={0};
    for (int i=0; i<count; ++i) {
        const Nearby *row=rows+i;
        float x=CX+R*row->x, y=CY+R*row->y;
        char name[17];
        const char *str=place_name(row->place), *sep=strstr(str," / ");
        int n=sep ? (int)(sep-str) : (int)strlen(str);
        snprintf(name,sizeof name,"%.*s%s",n>16?13:n,str,n>16?"...":"");
        int width=(int)fcm_text_width(name,9,1)+15;
        float best=1e9f;
        int slot=0, left=0, mid=0, port=0;
        for (int j=0; j<12; ++j) {
            if (used[j]) continue;
            int a=j%2 ? 729-width : 371, b=112+j/2*52;
            int edge=j%2 ? a : a+width;
            float dx=edge-x, dy=b-y;
            float score=dx*dx+dy*dy;
            for (int k=0; k<count; ++k) {
                float u=CX+R*rows[k].x, v=CY+R*rows[k].y;
                if (u>=a-4 && u<=a+width+4 && fabsf(v-b)<15) score+=200000;
            }
            if (score<best) { best=score; slot=j; left=a; mid=b; port=edge; }
        }
        used[slot]=true;
        FcmCanvas *c=map->canvas;
        if (!c) {
            if (map->x>=left && map->x<=left+width && fabsf(map->y-mid)<=17) map->pick=*row;
            continue;
        }
        uint32_t ink=color(map->theme,row->kind);
        fcm_line(c,x,y,port,mid,1,ink,.67f);
        fcm_circle(c,x,y,5,1.5f,ink,1);
        fcm_box(c,left,mid-11,width,22,5,map->theme->background,map->theme->background,.95f);
        text(c,left+7,mid-4,9,ink,name);
    }
}

static void move(FcmStage *s, SiteEditor *edit)
{
    int range=ranges[edit->zoom];
    int ev=fcm_region(s,range?"Nearby map":"Location globe",369,82,362,320);
    if (!range) {
        Site center=edit->center;
        if (globe_spin(s,ev,&edit->spin,&center,CX,CY,R)!=GLOBE_IDLE)
            site_fill(edit,center,SITE_WORLD,"MAP AIM","TAP OR DRAG TO MOVE");
        return;
    }
    int x=s->input.touch.x, y=s->input.touch.y;
    if (ev&FCM_PRESS) {
        edit->spin=(GlobeSpin){.origin=edit->center};
        edit->press_x=x;
        edit->press_y=y;
        edit->moved=false;
    } else if (obs_drag_sample(s,ev)) {
        int dx=x-edit->press_x, dy=y-edit->press_y;
        if (edit->moved || abs(dx)>4 || abs(dy)>4) {
            edit->moved=true;
            /* Project once from the press, independent of the sample rate. */
            Site center=place_pan(edit->spin.origin,range,-dx/(double)R,-dy/(double)R);
            site_fill(edit,center,edit->zoom,"MAP AIM","TAP OR DRAG TO MOVE");
        }
    }
    if ((ev&FCM_RELEASE) && !edit->moved) {
        x=edit->press_x;
        y=edit->press_y;
        Markers map={.x=(float)x,.y=(float)y,.best=11*11};
        Nearby rows[PLACE_ROWS];
        int count=place_near(edit->center,range,edit->filter,rows,marker,&map);
        captions(&map,rows,count);
        if (map.pick.place) {
            select_place(edit,&map.pick);
            return;
        }
        Site point=place_pick(edit->center,range,(x-CX)/(double)R,(y-CY)/(double)R);
        if (point.active) site_fill(edit,point,edit->zoom,"MAP AIM","TAP OR DRAG TO MOVE");
    }
}

static void zoom_controls(FcmStage *s, SiteEditor *edit)
{
    if (!edit->zoom) {
        const FcmTheme *t=fcm_theme(s->theme);
        text(&s->canvas,378,425,10,edit->spin.centered?t->highlight:edit->spin.coasting?t->accent:t->muted,
             edit->spin.centered?"ON TARGET":edit->spin.coasting?"TOUCH TO STOP":"DRAG TO SPIN");
        if (obs_action(s,ICON_ZOOM,"Zoom in",521,405,184,50)) {
            if (!edit->number[0][0] && !edit->number[1][0])
                site_fill(edit,edit->center,SITE_REGION,"MAP AIM","TAP OR DRAG TO MOVE");
            edit->zoom=SITE_REGION;
        }
        return;
    }
    if (obs_action(s,ICON_GLOBE,"Globe",380,405,96,50)) edit->zoom=SITE_WORLD;
    if (obs_action(s,ICON_MINUS,"-",485,405,57,50)) --edit->zoom;
    if (edit->zoom<SITE_BLOCK && obs_action(s,ICON_PLUS,"+",663,405,57,50)) ++edit->zoom;
    if (!edit->zoom) edit->filter=ALL_PLACES;
    char value[16];
    snprintf(value,sizeof value,"%d KM",ranges[edit->zoom]);
    text(&s->canvas,602-fcm_text_width(value,12,1)/2,424,12,fcm_theme(s->theme)->accent,value);
}

static void filters(FcmStage *s, SiteEditor *edit)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    if (!edit->zoom) {
        text(c,750,91,15,t->accent,"MAJOR CITIES");
        text(c,1020,95,10,t->muted,"NEAREST FIRST");
        return;
    }
    static const char *const names[]={"All","Towns","Air","Heli","Rail","Bus"};
    for (int i=0; i<PLACE_KINDS; ++i) {
        int x=750+67*i;
        if (fcm_region(s,names[i],x,75,64,48)&FCM_PRESS) edit->filter=i;
        bool on=edit->filter==i;
        uint32_t bg=on?t->accent:t->panel;
        fcm_box(c,x,78,62,42,7,bg,bg,1);
        obs_caption(c,x+31,99,62,10,on?t->background:t->text,ICON_NONE,names[i]);
    }
    if (fcm_region(s,"US ZIP",750,405,230,50)&FCM_PRESS) {
        edit->zip[0]=0;
        edit->panel=SITE_ZIP;
        edit->pending=false;
    }
    fcm_box(c,750,405,230,50,8,t->panel,t->panel,1);
    float h=obs_caption_height(12);
    text(c,765,430-h/2,h,t->text,"US ZIP");
    text(c,857,422,15,t->accent,"-----  >");
}

/* An orthographic offset points along the initial great-circle bearing. */
static const char *direction(FcmCanvas *c, const Nearby *row, int y, uint32_t ink, bool pole)
{
    static const char *const compass[]={"N","NE","E","SE","S","SW","W","NW"};
    fcm_circle(c,773,y,12,1.2f,ink,.56f);
    float length=hypotf(row->x,row->y);
    if (length<1e-7f || pole) {
        fcm_circle(c,773,y,4,8,ink,1);
        return row->km<.001?"AT CENTER":"CITY";
    }
    float x1=row->x/length, y1=row->y/length;
    fcm_line(c,773-6*x1,y-6*y1,773+7*x1,y+7*y1,1.7f,ink,1);
    for (int j=-1; j<=1; j+=2)
        fcm_line(c,773+7*x1,y+7*y1,773+x1+j*5*y1,y+y1-j*5*x1,1.8f,ink,1);
    int sector=(int)roundf(atan2f(x1,-y1)*1.27323954f);
    return compass[(sector+8)%8];
}

static void results(FcmStage *s, SiteEditor *edit, const Nearby rows[PLACE_ROWS], int count)
{
    static const char *const cities[]={"City 1","City 2","City 3","City 4","City 5"};
    static const char *const places[]={"Place 1","Place 2","Place 3","Place 4","Place 5"};
    FcmCanvas *c=&s->canvas;
    const FcmTheme *t=fcm_theme(s->theme);
    bool world=!edit->zoom;
    if (world) text(c,750,425,11,t->muted,"SELECT CITY TO ZOOM");
    if (!count) {
        text(c,751,218,14,t->text,"NO MATCH IN THIS AREA");
        text(c,751,252,11,t->muted,"ZOOM OUT OR MOVE THE MAP");
    }
    for (int i=0; i<count; ++i) {
        int y=130+i*53;
        int ev=fcm_region(s,world?cities[i]:places[i],750,y,400,50);
        const Nearby *row=rows+i;
        uint32_t ink=color(t,row->kind);
        fcm_box(c,750,y,400,48,7,t->panel,t->panel,(ev&FCM_HIT)?1:.69f);
        const char *bearing=direction(c,row,y+23,ink,fabs(edit->center.lat)==90);
        text(c,797,y+8,strlen(place_name(row->place))>28?11:13,t->text,place_name(row->place));
        text(c,797,y+30,9,ink,world?bearing:kinds[row->kind]);
        char distance[24];
        snprintf(distance,sizeof distance,row->km<1?"%.0f M":row->km<100?"%.1f KM":"%.0f KM",
                 row->km<1 ? row->km*1000 : row->km);
        text(c,1110-fcm_text_width(distance,10,1),y+29,10,t->muted,distance);
        text(c,1125,y+18,11,ink,">");
        if (ev&FCM_PRESS) select_place(edit,row);
    }
}

static void local_map(FcmCanvas *c, const FcmTheme *t, Site center, int range)
{
    for (int i=18; i>0; --i) fcm_circle(c,CX,CY,R+i,2,t->secondary,.12f/i);
    fcm_circle(c,CX,CY,R,2*R,t->panel,.69f);
    for (int i=-7; i<=7; ++i) {
        float u=i*R/8.f, v=sqrtf(R*R-u*u);
        fcm_line(c,CX+u,CY-v,CX+u,CY+v,1,t->secondary,.19f);
        fcm_line(c,CX-v,CY+u,CX+v,CY+u,1,t->secondary,.19f);
    }
    place_shores(c,center,range,CX,CY,R,t->accent);
    for (int i=1; i<=4; ++i) fcm_circle(c,CX,CY,i*R*.25f,1.2f,t->accent,i==4?.84f:.22f);
}

void site_map(FcmStage *s, SiteEditor *edit, const struct Weather *w, bool browse)
{
    const FcmTheme *t=fcm_theme(s->theme);
    FcmCanvas *c=&s->canvas;
    if (browse) {
        move(s,edit);
        zoom_controls(s,edit);
        filters(s,edit);
    } else {
        edit->spin=(GlobeSpin){0};
        text(c,518,426,11,t->muted,"PREVIEW");
    }
    int range=ranges[edit->zoom];
    fcm_profile(s,"Observer map");
    if (range) local_map(c,t,edit->center,range);
    else site_globe(c,t,w,edit->center,CX,CY,R);
    for (int i=1; i<120; ++i) {
        float a=i*.052359878f, dx=sinf(a), dy=-cosf(a);
        int end=R+(i%10?8:13);
        fcm_line(c,CX+(R+4)*dx,CY+(R+4)*dy,CX+end*dx,CY+end*dy,1,t->muted,i%10?.38f:1);
    }
    text(c,CX-3,70,10,t->accent,"N");
    Nearby rows[PLACE_ROWS];
    Markers map={.canvas=c,.theme=t,.range=range};
    int count=range ? place_near(edit->center,range,edit->filter,rows,marker,&map) :
                      place_cities(c,edit->center,CX,CY,R,rows);
    if (range) captions(&map,rows,count);
    globe_sight(c,t,CX,CY,edit->spin.centered);
    if (browse) results(s,edit,rows,count);
}
