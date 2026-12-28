#include "../tiles.h"
#include "../weather.h"
#ifdef OBSERVATORY_RELEASE
#include "../preferences.h"
#endif
#ifdef FCM_GLOBE_VULKAN
#include "globe.h"
#endif
#include <android/native_window_jni.h>
#include <stdlib.h>

#define METHOD(name) JNICALL Java_com_flynncomm_fcmcpux_observatory_ObservatoryActivity_##name

enum { REUSED = 1<<24, WEBCAST = 1<<25 };
_Static_assert(PRODUCTS<=24, "product flags overlap REUSED");

/* Only the activity thread touches the stage, frame and native surface. */
typedef struct {
    FcmStage stage;
    Weather *weather;
    FcmFrame frame;
    void *state;
    bool posted, pending;
} View;

JNIEXPORT jint METHOD(options)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    int options = FCM_APP_WEATHER | (FCM_APP_USB_BUTTON << 1) | ((RASTER_SCALE == 2) << 2);
#ifdef FCM_GLOBE_VULKAN
    options |= 1 << 3;
#endif
#ifdef OBSERVATORY_RELEASE
    options |= 1 << 4;
#endif
    return options;
}

JNIEXPORT jlong METHOD(create)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    if (!fcm_application_valid(&fcm_app)) return 0;
    View *v = calloc(1, sizeof *v);
    if (!v) return 0;
    v->state = calloc(1, fcm_app.state_size);
    if (FCM_APP_WEATHER) v->weather = calloc(1, sizeof *v->weather);
#ifndef OBSERVATORY_RELEASE
    uint16_t *pixels=calloc(RASTER_PIXELS,sizeof *pixels);
    if (pixels) v->frame=view_frame(pixels);
#endif
    if (!v->state || (FCM_APP_WEATHER && !v->weather)
#ifndef OBSERVATORY_RELEASE
        || !v->frame.pixels
#endif
    ) {
        free(v->frame.pixels);
        free(v->state);
        free(v->weather);
        free(v);
        return 0;
    }
#ifdef FCM_GLOBE_VULKAN
    v->weather->gpu = globe_create();
#endif
    return (jlong)(uintptr_t)v;
}

JNIEXPORT void METHOD(destroy)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (v) {
#ifdef FCM_GLOBE_VULKAN
        globe_destroy(v->weather->gpu);
#endif
        free(v->state);
        free(v->weather);
        free(v->frame.pixels);
    }
    free(v);
}

JNIEXPORT void METHOD(invalidate)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (v) {
        fcm_cancel(&v->stage);
        v->posted = v->pending = false;
    }
}

#ifdef OBSERVATORY_RELEASE
JNIEXPORT jboolean METHOD(resize)(JNIEnv *env, jclass cls, jlong handle, jint width, jint height)
{
    View *v=(View *)(uintptr_t)handle;
    if (!v || !view_size(width,height)) return false;
    METHOD(invalidate)(env,cls,handle);
    if (width==v->frame.width && height==v->frame.height) return true;
    size_t count=(size_t)width*height;
    uint16_t *pixels=calloc(count,sizeof *pixels);
    if (!pixels) return false;
    v->stage.canvas=(FcmCanvas){0};
    free(v->frame.pixels);
    v->frame=(FcmFrame){pixels,count,(size_t)width,(uint16_t)width,(uint16_t)height,false};
    return true;
}

JNIEXPORT jboolean METHOD(restore)(JNIEnv *env, jclass cls, jlong handle, jdoubleArray values)
{
    (void)cls;
    View *v=(View *)(uintptr_t)handle;
    if (!v || !values) return false;
    jsize count=(*env)->GetArrayLength(env,values);
    if (count!=PREF_V1_COUNT && count!=PREF_COUNT) return false;
    double p[PREF_COUNT]={0};
    (*env)->GetDoubleArrayRegion(env,values,0,count,p);
    if ((*env)->ExceptionCheck(env) || p[PREF_SCHEMA]!=(count==PREF_V1_COUNT ? 1 : 2)) return false;
    return observatory_restore(&v->stage,v->state,p);
}

JNIEXPORT jdoubleArray METHOD(snapshot)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)cls;
    View *v=(View *)(uintptr_t)handle;
    double p[PREF_COUNT];
    if (!v || !observatory_save(&v->stage,v->state,p)) return NULL;
    jdoubleArray values=(*env)->NewDoubleArray(env,PREF_COUNT);
    if (values) (*env)->SetDoubleArrayRegion(env,values,0,PREF_COUNT,p);
    return values;
}
#endif

static bool present(JNIEnv *env, jobject surface, FcmFrame frame)
{
    const uint16_t *pixels=frame.pixels;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return false;
    ANativeWindow_Buffer b;
    bool ok = ANativeWindow_lock(window, &b, NULL) == 0;
    if (ok) {
        ok = b.width == frame.width && b.height == frame.height && b.stride >= frame.width;
        if (ok && b.format == WINDOW_FORMAT_RGB_565) {
            for (int y = 0; y < b.height; ++y)
                memcpy((uint16_t *)b.bits + y*b.stride, pixels + y*frame.stride, b.width*2);
        } else if (ok && (b.format == WINDOW_FORMAT_RGBA_8888 || b.format == WINDOW_FORMAT_RGBX_8888)) {
            for (int y = 0; y < b.height; ++y) {
                uint32_t *line = (uint32_t *)b.bits + y*b.stride;
                for (int x = 0; x < b.width; ++x) {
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
    if (!v || !v->weather || !data) return false;
    jsize size = (*env)->GetArrayLength(env,data);
    if (size > MAX_UPDATE) return false;
    jbyte *bytes = (*env)->GetByteArrayElements(env,data,NULL);
    if (!bytes) return false;
    v->weather->now = (unsigned)utc;
    bool ok = weather_update(v->weather,(const uint8_t *)bytes,(size_t)size);
    (*env)->ReleaseByteArrayElements(env,data,bytes,JNI_ABORT);
    return ok;
}

JNIEXPORT void METHOD(place)(JNIEnv *env, jclass cls, jlong handle, jint ticket, jdouble lat, jdouble lon)
{
    (void)env;
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || !v->weather || !v->weather->place_prompt) return;
    int prompt = v->weather->place_prompt;
    if (ticket != prompt && ticket != -prompt) return;
    v->weather->place_reply = ticket;
    v->weather->place_lat = lat;
    v->weather->place_lon = lon;
}

JNIEXPORT jobjectArray METHOD(videos)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)cls;
    View *v=(View *)(uintptr_t)handle;
    Weather *w=v ? v->weather : NULL;
    if (!w || w->webcast<=0 || w->webcast>w->missions.count) return NULL;
    const Launch *launch=&w->missions.launches[w->webcast-1];
    jclass string=(*env)->FindClass(env,"java/lang/String");
    if (!string) return NULL;
    jobjectArray pairs=(*env)->NewObjectArray(env,2*launch->videos,string,NULL);
    if (!pairs) return NULL;
    for (int i=0; i<2*launch->videos; ++i) {
        const Webcast *item=&launch->video[i/2];
        jstring text=(*env)->NewStringUTF(env,i%2 ? item->url : item->title);
        if (!text) return NULL;
        (*env)->SetObjectArrayElement(env,pairs,i,text);
        if ((*env)->ExceptionCheck(env)) return NULL;
    }
    return pairs;
}

JNIEXPORT jlong METHOD(draw)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                             jfloat seconds, jint touch, jint utc, jint second, jint failed,
                             jint launch_retry, jboolean launch_limited, jboolean paced,
                             jboolean reduce_motion, jint shift)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || !v->frame.pixels) return false;
    /* Post the finished image on the refresh beat, before drawing over it.
     * Input supersedes it; a discarded or failed post requires a redraw. */
    if (v->pending) {
        v->posted = paced && present(env, surface, v->frame);
        v->pending = false;
        if (!v->posted) v->stage.retained = false;
    }
    if (touch == INT32_MAX) {
        fcm_cancel(&v->stage);
        touch = 0;
    }
    int x=(touch>>16)&32767;
#ifdef OBSERVATORY_RELEASE
    if (x>=16384) x-=32768; /* Signed chart position left of the controls. */
#endif
    FcmInput input = {.seconds=seconds, .cpu=-1, .ram=-1,
                      .touch={x, (uint16_t)touch, touch<0}};
    if (!fcm_begin(&v->stage, v->frame, input)) return false;
#ifdef OBSERVATORY_RELEASE
    int bound=raster_y(&v->stage.canvas,20);
    if (shift>=-bound && shift<=bound) v->stage.canvas.shift=shift;
#else
    (void)shift;
#endif
    if (v->weather) {
        v->weather->now = (unsigned)utc;
        v->weather->second = (unsigned)second;
        v->weather->failed = (unsigned)failed;
        v->weather->launch_retry = launch_retry;
        v->weather->launch_limited = launch_limited;
        v->weather->reduce_motion = reduce_motion;
        v->weather->request = 0;
        v->weather->webcast = 0;
    }
    int prompt = v->weather ? v->weather->place_prompt : 0;
    fcm_app.frame(&v->stage, v->state, v->weather);
    fcm_end(&v->stage);
    if (!v->stage.reused) {
        v->pending = paced && v->posted;
        if (!v->pending) v->posted = present(env, surface, v->frame);
    }
    v->stage.retained = v->posted && !v->stage.inspecting;
    /* Low word: product mask and redraw flag. High word: ticket for a new
     * dialog. Retained frames can repeat the prompt while the user types. */
    jlong request = v->posted && v->weather ? v->weather->request : 0;
    if (v->weather) {
        v->weather->place_reply = 0;
        v->weather->place_lat = v->weather->place_lon = 0;
        if (v->weather->place_prompt > 0 && v->weather->place_prompt != prompt)
            request |= (jlong)v->weather->place_prompt << 32;
        if (v->weather->webcast) request |= WEBCAST;
    }
    return request | (v->stage.reused ? REUSED : 0);
}

#ifndef OBSERVATORY_RELEASE
JNIEXPORT jboolean METHOD(receive)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                                   jbyteArray buffer, jint length, jboolean first)
{
    (void)cls;
    View *v = (View *)(uintptr_t)handle;
    if (!v || length < MAP_BYTES || length > (*env)->GetArrayLength(env, buffer)) return false;
    jbyte *data = (*env)->GetByteArrayElements(env, buffer, NULL);
    if (!data) return false;
    bool ok = apply_tiles(v->frame.pixels, (const uint8_t *)data, (size_t)length, first != 0);
    (*env)->ReleaseByteArrayElements(env, buffer, data, JNI_ABORT);
    if (!ok) return false;
    v->stage.retained = false;
    if (!v->posted || length != MAP_BYTES) v->posted = present(env, surface, v->frame);
    return v->posted;
}
#endif
