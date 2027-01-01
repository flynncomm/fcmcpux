/* Fixed-size, single-activity host for a Studio project. */
#include "surface.h"
#include <stdlib.h>

#define METHOD(name) JNICALL Java_com_flynncomm_fcmcpux_studio_StudioActivity_##name

typedef struct {
    FcmStage stage;
    FcmFrame frame;
    void *state;
    bool posted;
} View;

JNIEXPORT jboolean METHOD(usbButton)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    return FCM_APP_USB_BUTTON;
}

JNIEXPORT jlong METHOD(create)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    if (!fcm_application_valid(&fcm_app)) return 0;
    View *v = calloc(1, sizeof *v);
    if (!v) return 0;
    v->state = calloc(1, fcm_app.state_size);
    uint16_t *pixels = calloc(RASTER_PIXELS, sizeof *pixels);
    if (!v->state || !pixels) {
        free(pixels);
        free(v->state);
        free(v);
        return 0;
    }
    v->frame = view_frame(pixels);
    return (jlong)(uintptr_t)v;
}

JNIEXPORT void METHOD(destroy)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (v) {
        free(v->frame.pixels);
        free(v->state);
        free(v);
    }
}

JNIEXPORT void METHOD(invalidate)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (v) {
        fcm_cancel(&v->stage);
        v->posted = v->stage.retained = false;
    }
}

JNIEXPORT jboolean METHOD(draw)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                               jfloat seconds, jint touch)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v) return false;
    if (touch == INT32_MAX) {
        fcm_cancel(&v->stage);
        touch = 0;
    }
    FcmInput input = {.seconds = seconds, .cpu = -1, .ram = -1,
                      .touch = {(touch >> 16) & 32767, (uint16_t)touch, touch < 0}};
    if (!fcm_begin(&v->stage, v->frame, input)) return false;
    fcm_app.frame(&v->stage, v->state, NULL);
    fcm_end(&v->stage);
    if (!v->stage.reused) v->posted = present(env, surface, v->frame);
    v->stage.retained = v->posted && !v->stage.inspecting && !v->stage.overflow;
    return v->stage.reused;
}

JNIEXPORT jboolean METHOD(receive)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                                   jbyteArray buffer, jint length, jboolean first)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || !receive_tiles(env, v->frame, buffer, length, first)) return false;
    v->stage.retained = false;
    if (!v->posted || length != MAP_BYTES) v->posted = present(env, surface, v->frame);
    return v->posted;
}
