#include "panel.h"
#include <android/native_window_jni.h>
#include <stdlib.h>
#include <string.h>
#ifdef FCM_SHOWCASE
#include "physics.h"
#include "monitor.h"
#endif

#define METHOD(name) JNICALL Java_com_flynncomm_fcmcpux_display_DisplayActivity_##name

JNIEXPORT jboolean METHOD(showcase)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
#ifdef FCM_SHOWCASE
    return true;
#else
    return false;
#endif
}

#ifdef FCM_SHOWCASE
JNIEXPORT jlong METHOD(newWorld)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    return (jlong)(uintptr_t)playground_create();
}

JNIEXPORT void METHOD(endWorld)(JNIEnv *env, jclass cls, jlong world)
{
    (void)env;
    (void)cls;
    playground_destroy((Playground *)(uintptr_t)world);
}

JNIEXPORT void METHOD(advance)(JNIEnv *env, jclass cls, jlong panel, jlong world, jdouble delta)
{
    (void)env;
    (void)cls;
    playground_step((Playground *)(uintptr_t)world, (Panel *)(uintptr_t)panel, delta);
}

JNIEXPORT void METHOD(interact)(JNIEnv *env, jclass cls, jlong world, jint x, jint y, jboolean pressed,
                               jboolean flip)
{
    (void)env;
    (void)cls;
    Playground *g = (Playground *)(uintptr_t)world;
    if (flip) playground_flip(g);
    else playground_touch(g, (FcmTouch){(uint16_t)x, (uint16_t)y, pressed != 0});
}
#endif

JNIEXPORT jlong METHOD(createPanel)(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    return (jlong)(uintptr_t)calloc(1, sizeof(Panel));
}

JNIEXPORT void METHOD(destroyPanel)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env;
    (void)cls;
    free((Panel *)(uintptr_t)handle);
}

JNIEXPORT jboolean METHOD(demo)(JNIEnv *env, jclass cls, jlong handle, jint mode,
                               jint x, jint y, jboolean pressed)
{
    (void)env;
    (void)cls;
    FcmTouch t = {(uint16_t)x, (uint16_t)y, pressed != 0};
    return handle && panel_demo((Panel *)(uintptr_t)handle, (unsigned)mode, t);
}

JNIEXPORT jint METHOD(recordLength)(JNIEnv *env, jclass cls, jbyteArray buffer, jboolean monitor)
{
    (void)cls;
    uint8_t header[HEADER_BYTES];
    if ((*env)->GetArrayLength(env, buffer) < HEADER_BYTES) return 0;
    (*env)->GetByteArrayRegion(env, buffer, 0, HEADER_BYTES, (jbyte *)header);
#ifdef FCM_SHOWCASE
    if (monitor) return monitor_header(header) ? MONITOR_BYTES : 0;
#else
    if (monitor) return 0;
#endif
    return (jint)record_bytes(header);
}

/* The link thread waits for the UI thread to consume this frame and
 * replace the first 64 bytes with a touch reply before it reads again. */
JNIEXPORT jboolean METHOD(receive)(JNIEnv *env, jclass cls, jlong handle, jbyteArray buffer,
                                  jint length, jint x, jint y, jboolean pressed)
{
    (void)cls;
    if (!handle || length < FCM_DISPLAY_PACKET || length > (*env)->GetArrayLength(env, buffer))
        return false;
    jbyte *data = (*env)->GetByteArrayElements(env, buffer, NULL);
    if (!data) return false;
    Panel *panel = (Panel *)(uintptr_t)handle;
    bool ok;
#ifdef FCM_SHOWCASE
    if (data[1] == 'T')
        ok = monitor_receive(panel, (const uint8_t *)data, (size_t)length, pressed != 0);
    else
#endif
        ok = panel_receive(panel, (const uint8_t *)data, (size_t)length);
    (*env)->ReleaseByteArrayElements(env, buffer, data, JNI_ABORT);
    if (!ok) return false;
    uint8_t reply[FCM_DISPLAY_PACKET];
    FcmTouch t = {(uint16_t)x, (uint16_t)y, pressed != 0};
    if (!fcm_touch_encode(reply, sizeof reply, t)) return false;
    (*env)->SetByteArrayRegion(env, buffer, 0, sizeof reply, (const jbyte *)reply);
    return true;
}

static bool copy_frame(const uint16_t *pixels, ANativeWindow_Buffer b)
{
    if (b.width != WIDTH || b.height != HEIGHT || b.stride < WIDTH) return false;
    if (b.format == WINDOW_FORMAT_RGB_565) {
        for (int y = 0; y < HEIGHT; ++y)
            memcpy((uint16_t *)b.bits + y * b.stride, pixels + y * WIDTH, WIDTH * sizeof(*pixels));
    } else if (b.format == WINDOW_FORMAT_RGBA_8888 || b.format == WINDOW_FORMAT_RGBX_8888) {
        for (int y = 0; y < HEIGHT; ++y) {
            uint32_t *row = (uint32_t *)b.bits + y * b.stride;
            for (int x = 0; x < WIDTH; ++x) {
                unsigned c = *pixels++;
                unsigned r = (c >> 11) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63;
                row[x] = 0xff000000u | (((c & 31) * 255 / 31) << 16) | (g << 8) | r;
            }
        }
    } else return false;
    return true;
}

JNIEXPORT jboolean METHOD(present)(JNIEnv *env, jclass cls, jlong handle, jobject surface)
{
    (void)cls;
    Panel *panel = (Panel *)(uintptr_t)handle;
    if (!panel || !surface) return false;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return false;
    ANativeWindow_Buffer buffer;
    bool ok = ANativeWindow_lock(window, &buffer, NULL) == 0;
    if (ok) {
        ok = copy_frame(panel->pixels[panel->front], buffer);
        if (ANativeWindow_unlockAndPost(window) != 0) ok = false;
    }
    ANativeWindow_release(window);
    return ok;
}
