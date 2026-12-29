/* Small line drawings in logical canvas units, shared by Studio and Android. */
#include "controls.h"
#include <math.h>

typedef struct {
    FcmCanvas *canvas;
    float x, y, scale;
    uint32_t ink;
} Pen;

static void line(Pen p, float x, float y, float u, float v)
{
    float k=p.scale;
    fcm_line(p.canvas,p.x+x*k,p.y+y*k,p.x+u*k,p.y+v*k,1.55f*k,p.ink,1);
}

static void circle(Pen p, float x, float y, float r, bool solid)
{
    float k=p.scale;
    fcm_circle(p.canvas,p.x+x*k,p.y+y*k,r*k,(solid?2*r:1.5f)*k,p.ink,1);
}

static void arc(Pen p, float x, float y, float r, float start, float sweep)
{
    const float rad=.017453293f;
    float k=p.scale;
    fcm_arc(p.canvas,p.x+x*k,p.y+y*k,r*k,start*rad,sweep*rad,1.45f*k,p.ink,1);
}

/* The pen origin is the optical center of a 16 by 16 symbol. */
static void draw(Pen p, ObsIcon icon)
{
    switch (icon) {
    case ICON_NONE: break;
    case ICON_ROCKET:
        line(p,-4,1,1,-5); line(p,1,-5,7,-7); line(p,7,-7,5,-1);
        line(p,5,-1,-1,4); line(p,-1,4,-4,1);
        line(p,-2,-1,-5,-1); line(p,-5,-1,-7,2); line(p,-7,2,-4,1);
        line(p,1,2,1,5); line(p,1,5,-2,7); line(p,-2,7,-1,4);
        circle(p,2,-2,1.3f,true); line(p,-4,4,-6.5f,6.5f);
        break;
    case ICON_DISH:
        arc(p,0,-2,7,45,180); line(p,-5,-7,5,3);
        line(p,0,-2,3,-5); circle(p,3,-5,1.4f,true);
        line(p,-3,4,-5,7); line(p,-5,7,2,7); line(p,2,7,0,5);
        arc(p,3,-5,3.5f,-35,70);
        break;
    case ICON_STARS:
        line(p,-2,-6,0,-1); line(p,0,-1,4,1); line(p,4,1,0,3);
        line(p,0,3,-2,8); line(p,-2,8,-4,3); line(p,-4,3,-8,1);
        line(p,-8,1,-4,-1); line(p,-4,-1,-2,-6);
        line(p,5,-8,5,-3); line(p,2.5f,-5.5f,7.5f,-5.5f);
        circle(p,6,6,1.1f,true);
        break;
    case ICON_SATELLITE:
        for (int i=-1; i<=1; i+=2) {
            line(p,0,4*i,4*i,0); line(p,0,4*i,-4*i,0);
            line(p,2*i,2*i,4*i,4*i);
            line(p,2*i,6*i,6*i,2*i); line(p,6*i,2*i,8*i,4*i);
            line(p,8*i,4*i,4*i,8*i); line(p,4*i,8*i,2*i,6*i);
        }
        line(p,2,-2,5,-5); circle(p,5,-5,1.4f,true);
        arc(p,-3,3,4,90,90);
        break;
    case ICON_SIGNAL:
        circle(p,0,0,1.7f,true);
        for (int i=0; i<=180; i+=180) {
            arc(p,0,0,4.5f,i-48,96);
            arc(p,0,0,8,i-48,96);
        }
        break;
    case ICON_TRACE:
        line(p,-8,1,-5,1); line(p,-5,1,-2,-7); line(p,-2,-7,1,7);
        line(p,1,7,4,-3); line(p,4,-3,6,1); line(p,6,1,8,1);
        break;
    case ICON_WEATHER:
        arc(p,-3,-3,3,145,167); line(p,-3,-8,-3,-7); line(p,-8,-3,-7,-3);
        line(p,-7,-7,-6,-6); line(p,0,-6,1,-7);
        arc(p,1,1,4.5f,185,167); arc(p,5,3,3,-87,177);
        line(p,5,6,-4,6); arc(p,-4,3,3,90,188);
        break;
    case ICON_PIN:
        arc(p,0,-2,5.5f,145,250);
        line(p,-4.5f,1,0,7.5f); line(p,0,7.5f,4.5f,1);
        circle(p,0,-2,1.8f,true);
        break;
    case ICON_TRACK:
        circle(p,-5,5,2,false); circle(p,5,-5,2,false);
        line(p,-3,5,3,5); arc(p,3,2.5f,2.5f,-90,180);
        line(p,3,0,-3,0); arc(p,-3,-2.5f,2.5f,90,180); line(p,-3,-5,3,-5);
        break;
    case ICON_GLOBE:
        circle(p,0,0,7,false); line(p,-7,0,7,0);
        arc(p,7,0,10,135,90); arc(p,-7,0,10,-45,90);
        break;
    case ICON_PASS:
        line(p,-8,5,8,5); arc(p,0,2,7,180,180);
        circle(p,4,-4,2.4f,true);
        break;
    case ICON_INFO:
        circle(p,0,0,7,false); circle(p,0,-3,1,true);
        line(p,0,0,0,3.5f);
        break;
    case ICON_LIST:
        for (int i=-4; i<=4; i+=4) {
            circle(p,-6,i,1,true); line(p,-2,i,7,i);
        }
        break;
    case ICON_CLOCK:
        circle(p,0,0,7,false); line(p,0,-4,0,0); line(p,0,0,3,2);
        break;
    case ICON_PLAY:
        for (int i=0; i<=10; ++i) line(p,6-i,-.6f*i,6-i,.6f*i);
        break;
    case ICON_PAUSE:
        for (int i=-3; i<=3; i+=6)
            fcm_line(p.canvas,p.x+i*p.scale,p.y-5*p.scale,p.x+i*p.scale,p.y+5*p.scale,
                     3*p.scale,p.ink,1);
        break;
    case ICON_RESET:
        arc(p,0,0,6,160,-310); line(p,-6,-7,-6,-2); line(p,-6,-2,-1,-2);
        break;
    case ICON_SPIN:
        arc(p,0,0,6,-155,130); arc(p,0,0,6,25,130);
        line(p,6,-6,6,-2); line(p,6,-2,2,-2);
        line(p,-6,6,-6,2); line(p,-6,2,-2,2);
        break;
    case ICON_TARGET:
        circle(p,0,0,5.5f,false); circle(p,0,0,1.3f,true);
        for (int i=-1; i<=1; i+=2) {
            line(p,i*5,0,i*8,0); line(p,0,i*5,0,i*8);
        }
        break;
    case ICON_FIND: case ICON_ZOOM:
        circle(p,-1.5f,-1.5f,5.5f,false); line(p,2.5f,2.5f,7,7);
        if (icon==ICON_ZOOM) {
            line(p,-4,-1.5f,1,-1.5f); line(p,-1.5f,-4,-1.5f,1);
        }
        break;
    case ICON_MINUS: case ICON_PLUS:
        line(p,-6,0,6,0);
        if (icon==ICON_PLUS) line(p,0,-6,0,6);
        break;
    case ICON_PREV: case ICON_NEXT: {
        int x=icon==ICON_PREV ? 3 : -3;
        line(p,x,-6,-x,0); line(p,-x,0,x,6);
        break;
    }
    case ICON_UP: case ICON_DOWN: {
        int y=icon==ICON_UP ? -6 : 6;
        line(p,0,-y,0,y); line(p,-5,0,0,y); line(p,0,y,5,0);
        break;
    }
    case ICON_SUN:
        circle(p,0,0,3.5f,false);
        for (int i=-1; i<=1; i+=2) {
            line(p,0,6*i,0,8*i); line(p,6*i,0,8*i,0);
            line(p,4*i,4,5.5f*i,5.5f); line(p,4*i,-4,5.5f*i,-5.5f);
        }
        break;
    case ICON_CLOSE:
        line(p,-5,-5,5,5); line(p,-5,5,5,-5);
        break;
    case ICON_BACKSPACE:
        line(p,-8,0,-3,-6); line(p,-3,-6,7,-6); line(p,7,-6,7,6);
        line(p,7,6,-3,6); line(p,-3,6,-8,0);
        line(p,-1,-2.5f,4,2.5f); line(p,-1,2.5f,4,-2.5f);
        break;
    case ICON_CHECK:
        line(p,-6,0,-2,4); line(p,-2,4,6,-5);
        break;
    case ICON_LAYERS:
        line(p,-7,-3,0,-7); line(p,0,-7,7,-3);
        line(p,7,-3,0,1); line(p,0,1,-7,-3);
        line(p,-7,2,0,6); line(p,0,6,7,2);
        break;
    case ICON_BOLT:
        line(p,1,-7,-5,1); line(p,-5,1,0,1); line(p,0,1,-1,7);
        line(p,-1,7,5,-1); line(p,5,-1,0,-1); line(p,0,-1,1,-7);
        break;
    case ICON_PEAK:
        line(p,-7,5,0,-5); line(p,0,-5,7,5); circle(p,0,-5,2.3f,true);
        break;
    }
}

void obs_caption(FcmCanvas *c, float cx, float cy, int width, int size, uint32_t ink,
                 ObsIcon icon, const char *label)
{
    float k=size/11.f;
    /* The zoom signs replace their single-character labels. */
    if (icon==ICON_PLUS || icon==ICON_MINUS || !*label) {
        draw((Pen){c,cx,cy,k,ink},icon);
        return;
    }
    float symbol=icon==ICON_PREV || icon==ICON_NEXT ? 8 :
                 icon==ICON_PIN || icon==ICON_PLAY || icon==ICON_PAUSE || icon==ICON_CLOSE ? 12 : 16;
    /* Limit the gap on compact buttons such as Dish. Leave six units on
     * each side and keep the symbol at full size when fitting long labels. */
    float gap=fminf(7*k,width*.07f), space=icon==ICON_NONE ? 0 : symbol*k+gap;
    float room=width-space-12, h=size;
    float tracking=icon!=ICON_NONE && size==12 ? 1.6f : 1;
    while (fcm_text_width(label,h,tracking)>room) {
        if (tracking>1) tracking=1;
        else if (h>10) h-=.5f;
        else if (tracking>.5f) tracking=.5f;
        else break;
    }
    h=obs_caption_height(h);
    float text=fcm_text_width(label,h,tracking);
    int side=icon==ICON_NEXT ? 1 : -1;
    if (icon!=ICON_NONE) draw((Pen){c,cx+side*(text+gap)/2,cy,k,ink},icon);
    fcm_label(c,cx-(text+side*space)/2,cy-h/2,h,fmaxf(1.35f,h*.125f),tracking,ink,label);
}

void obs_button(FcmCanvas *c, const FcmTheme *t, int x, int y, int w, int h,
                ObsIcon icon, const char *label, bool active)
{
    uint32_t fill=active?t->accent:t->panel;
    fcm_box(c,x,y,w,h,7,fill,fill,1);
    obs_caption(c,x+w*.5f,y+h*.5f,w,11,active?t->background:t->text,icon,label);
}

bool obs_action_at(FcmStage *s, ObsIcon icon, const char *label, int x, int y, int w, int h,
                   const char *file, int line_number)
{
    int ev=fcm_region_at(s,label,x,y,w,h,file,line_number);
    const FcmTheme *t=fcm_theme(s->theme);
    uint32_t fill=ev&FCM_HIT ? t->accent : t->panel;
    fcm_box(&s->canvas,x,y,w,h,8,fill,fill,1);
    obs_caption(&s->canvas,x+w*.5f,y+h*.5f,w,12,ev&FCM_HIT?t->background:t->text,icon,label);
    return (ev&FCM_PRESS)!=0;
}
