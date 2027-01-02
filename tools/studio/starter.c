#include "fcmcpux_app.h"
#include <math.h>

typedef struct {
    FcmSpring gain;
    double time;
    float target;
} Meter;

static void draw(FcmStage *stage, Meter *meter)
{
    FcmCanvas *c = &stage->canvas;
    const FcmTheme *theme = fcm_theme(stage->theme);
    float dt = stage->input.seconds;
    meter->time = fcm_advance(stage, meter->time, 6.283185307179586);
    fcm_profile(stage,"Background");
    fcm_box(c,0,0,c->frame.width,c->frame.height,0,theme->panel,theme->background,1);
    int width = c->frame.width, height = c->frame.height;
    bool stacked = width < 900;
    int dial = stacked ? width/2 : 240;
    int cy = stacked ? 50 + height/4 : 260;
    int radius = stacked && height < 720 ? 78 : 105;
    int left = stacked ? (width-384)/2 : 105;
    int buttons = stacked ? height-85 : 434;
    fcm_label(c,(float)left,stacked ? 22 : 62,22,2.5f,2,theme->text,"MY FIRST INSTRUMENT");

    int top = cy-radius-35, span = 2*radius+60;
    if (fcm_region(stage,"Gain",dial-155,top,310,span) & FCM_HIT)
        meter->target = fminf(1, fmaxf(.05f, (float)(top+span-stage->input.touch.y)/(float)span));
    if (meter->target == 0) meter->target = .65f;
    fcm_observe("gain_percent", lroundf(100*meter->target));
    float gain = fcm_spring(&meter->gain,meter->target,17,dt);
    fcm_gauge(c,(float)dial,(float)cy,(float)radius*stage->scale,gain,theme);
    fcm_label(c,(float)dial-51,(float)cy-8,15,2,1,theme->text,"DRAG ME");

    int tx = stacked ? 40 : 431, ty = stacked ? height/2+40 : 110;
    int tw = stacked ? width-80 : width-516, th = stacked ? buttons-ty-24 : 300;
    fcm_region(stage,"Trace",tx,ty,tw,th);
    float samples[320];
    for (int i=0; i<320; ++i) samples[i] = gain*sinf(.067f*i - (float)meter->time*3);
    fcm_scope(c,tx,ty,tw,th,samples,320,theme->accent,1);
    if (fcm_button(stage,"Theme",left,buttons,184,56)) stage->theme = (stage->theme+1)%FCM_THEME_COUNT;
    if (fcm_button(stage,"Run / Hold",left+200,buttons,184,56)) stage->paused = !stage->paused;
#if !defined(FCM_APP_USB_BUTTON) || FCM_APP_USB_BUTTON
    fcm_profile(stage,"Connection");
    fcm_label(c,966,497,12,1.5f,1,theme->muted,stage->input.remote ? "USB / DISCONNECT" :
              stage->input.studio ? "STUDIO / LOCAL" : "USB / STUDIO");
#endif
}

FCM_APPLICATION("Meter", 1, Meter, draw);
