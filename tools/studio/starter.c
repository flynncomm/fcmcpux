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
    fcm_label(c,105,62,22,2.5f,2,theme->text,"MY FIRST INSTRUMENT");

    if (fcm_region(stage,"Gain",85,120,310,270) & FCM_HIT)
        meter->target = fminf(1, fmaxf(.05f, (390-stage->input.touch.y)/270.f));
    if (meter->target == 0) meter->target = .65f;
    float gain = fcm_spring(&meter->gain,meter->target,17,dt);
    fcm_gauge(c,240,260,105*stage->scale,gain,theme);
    fcm_label(c,189,252,15,2,1,theme->text,"DRAG ME");

    fcm_region(stage,"Trace",431,110,684,300);
    float samples[320];
    for (int i=0; i<320; ++i) samples[i] = gain*sinf(.067f*i - (float)meter->time*3);
    fcm_scope(c,431,110,684,300,samples,320,theme->accent,1);
    if (fcm_button(stage,"Theme",105,434,184,56)) stage->theme = (stage->theme+1)%FCM_THEME_COUNT;
    if (fcm_button(stage,"Run / Hold",305,434,184,56)) stage->paused = !stage->paused;
#if !defined(FCM_APP_USB_BUTTON) || FCM_APP_USB_BUTTON
    fcm_profile(stage,"Connection");
    fcm_label(c,966,497,12,1.5f,1,theme->muted,stage->input.remote ? "USB / DISCONNECT" :
              stage->input.studio ? "STUDIO / LOCAL" : "USB / STUDIO");
#endif
}

FCM_APPLICATION("Meter", 1, Meter, draw);
