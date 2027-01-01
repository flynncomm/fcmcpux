#ifndef FCM_STUDIO_SURFACE_H
#define FCM_STUDIO_SURFACE_H

#include "tiles.h"
#include <android/native_window_jni.h>

static bool present(JNIEnv *env, jobject surface, FcmFrame frame)
{
    const uint16_t *pixels = frame.pixels;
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
                    unsigned p = pixels[y*frame.stride + x];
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

static inline bool receive_tiles(JNIEnv *env, FcmFrame frame, jbyteArray buffer, jint length, jboolean first)
{
    if (!buffer || length < MAP_BYTES || length > (*env)->GetArrayLength(env, buffer) ||
        frame.width != RASTER_W || frame.height != RASTER_H || frame.stride != RASTER_W ||
        frame.capacity < RASTER_PIXELS || frame.clockwise) return false;
    jbyte *data = (*env)->GetByteArrayElements(env, buffer, NULL);
    if (!data) return false;
    bool ok = apply_tiles(frame.pixels, (const uint8_t *)data, (size_t)length, first != 0);
    (*env)->ReleaseByteArrayElements(env, buffer, data, JNI_ABORT);
    return ok;
}

#endif
