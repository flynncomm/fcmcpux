#include "../tiles.h"
#include "../weather.h"
#include <android/native_window_jni.h>
#include <stdlib.h>

#define METHOD(name) JNICALL Java_com_flynncomm_fcmcpux_observatory_ObservatoryActivity_##name

/* Only the activity thread touches the stage, frame and native surface. */
typedef struct {
    FcmStage stage;
    Weather weather;
    uint16_t pixels[VIEW_PIXELS];
    void *state;
} View;

JNIEXPORT jlong METHOD(create)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    View *v = calloc(1, sizeof *v);
    if (v && !(v->state = calloc(1, fcm_app.state_size))) {
        free(v);
        return 0;
    }
    return (jlong)(uintptr_t)v;
}

JNIEXPORT void METHOD(destroy)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (v) free(v->state);
    free(v);
}

static bool present(JNIEnv *env, jobject surface, const uint16_t *pixels)
{
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return false;
    ANativeWindow_Buffer b;
    bool ok = ANativeWindow_lock(window, &b, NULL) == 0;
    if (ok) {
        ok = b.width == VIEW_W && b.height == VIEW_H && b.stride >= VIEW_W;
        if (ok && b.format == WINDOW_FORMAT_RGB_565) {
            for (int y = 0; y < VIEW_H; ++y)
                memcpy((uint16_t *)b.bits + y*b.stride, pixels + y*VIEW_W, VIEW_W*2);
        } else if (ok && (b.format == WINDOW_FORMAT_RGBA_8888 || b.format == WINDOW_FORMAT_RGBX_8888)) {
            for (int y = 0; y < VIEW_H; ++y) {
                uint32_t *line = (uint32_t *)b.bits + y*b.stride;
                for (int x = 0; x < VIEW_W; ++x) {
                    unsigned p = *pixels++;
                    line[x] = 0xff000000u | ((p & 31)*255/31 << 16)
                        | (((p >> 5) & 63)*255/63 << 8) | ((p >> 11)*255/31);
                }
            }
        } else ok = false;
        if (ANativeWindow_unlockAndPost(window) != 0) ok = false;
    }
    ANativeWindow_release(window);
    return ok;
}

JNIEXPORT jboolean METHOD(update)(JNIEnv *env, jclass cls, jlong handle, jint utc, jbyteArray data)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || !data) return false;
    jsize size = (*env)->GetArrayLength(env,data);
    if (size > MAX_UPDATE) return false;
    jbyte *bytes = (*env)->GetByteArrayElements(env,data,NULL);
    if (!bytes) return false;
    v->weather.now = (unsigned)utc;
    bool ok = weather_update(&v->weather,(const uint8_t *)bytes,(size_t)size);
    (*env)->ReleaseByteArrayElements(env,data,bytes,JNI_ABORT);
    return ok;
}

JNIEXPORT jint METHOD(draw)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                            jfloat seconds, jint touch, jint utc, jint failed)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v) return false;
    FcmInput input = {.seconds=seconds, .cpu=-1, .ram=-1,
                      .touch={(uint16_t)((touch>>16)&32767), (uint16_t)touch, touch<0}};
    if (!fcm_begin(&v->stage, view_frame(v->pixels), input)) return false;
    v->weather.now = (unsigned)utc;
    v->weather.failed = (unsigned)failed;
    v->weather.request = 0;
    fcm_app.frame(&v->stage, v->state, &v->weather);
    fcm_end(&v->stage);
    return present(env, surface, v->pixels) ? (jint)v->weather.request : 0;
}

JNIEXPORT jboolean METHOD(receive)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                                   jbyteArray buffer, jint length, jboolean first)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || length < MAP_BYTES || length > (*env)->GetArrayLength(env, buffer)) return false;
    jbyte *data = (*env)->GetByteArrayElements(env, buffer, NULL);
    if (!data) return false;
    bool ok = apply_tiles(v->pixels, (const uint8_t *)data, (size_t)length, first != 0);
    (*env)->ReleaseByteArrayElements(env, buffer, data, JNI_ABORT);
    return ok && (length == MAP_BYTES || present(env, surface, v->pixels));
}
