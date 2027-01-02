#include "scene.h"
#include "surface.h"

#define METHOD(name) JNICALL Java_com_flynncomm_fcmcpux_studio_SceneActivity_##name

JNIEXPORT jint METHOD(size)(JNIEnv *env, jclass cls, jint width, jint height)
{
    (void)env; (void)cls;
    SceneSize size = scene_size(width, height, FCM_ADAPTIVE);
    return size.width << 16 | size.height;
}

JNIEXPORT jboolean METHOD(persists)(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return FCM_PERSIST;
}

JNIEXPORT jlong METHOD(create)(JNIEnv *env, jclass cls, jbyteArray saved)
{
    (void)cls;
    Scene *s = scene_create();
    if (s && saved && (size_t)(*env)->GetArrayLength(env, saved) == scene_snapshot_size()) {
        jbyte *data = (*env)->GetByteArrayElements(env, saved, NULL);
        if (data) {
            scene_restore(s, data, scene_snapshot_size());
            (*env)->ReleaseByteArrayElements(env, saved, data, JNI_ABORT);
        }
    }
    return (jlong)(uintptr_t)s;
}

JNIEXPORT void METHOD(destroy)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env; (void)cls;
    scene_destroy((Scene *)(uintptr_t)handle);
}

JNIEXPORT void METHOD(cancel)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)env; (void)cls;
    if (handle) scene_suspend((Scene *)(uintptr_t)handle);
}

JNIEXPORT jbyteArray METHOD(snapshot)(JNIEnv *env, jclass cls, jlong handle)
{
    (void)cls;
    jbyteArray bytes = (*env)->NewByteArray(env, (jsize)scene_snapshot_size());
    if (!bytes) return NULL;
    jbyte *data = (*env)->GetByteArrayElements(env, bytes, NULL);
    if (!data) return NULL;
    scene_save((Scene *)(uintptr_t)handle, data);
    (*env)->ReleaseByteArrayElements(env, bytes, data, 0);
    return bytes;
}

JNIEXPORT jint METHOD(draw)(JNIEnv *env, jclass cls, jlong handle, jobject surface,
                            jint width, jint height, jlong now, jint touch, jboolean edge)
{
    (void)cls;
    Scene *s = (Scene *)(uintptr_t)handle;
    if (!scene_resize(s, width, height)) return -1;
    /* Choreographer timestamps may be just shy of the nominal refresh period. */
    if (!edge && scene_wait_ns(s, (uint64_t)now) > 500000) return 0;
    if (touch == INT32_MAX) { scene_suspend(s); touch = 0; }
    FcmStageTouch input = {(touch >> 16) & 32767, (uint16_t)touch, touch < 0};
    if (!scene_draw(s, (uint64_t)now, FCM_FPS, input)) return -1;
    if (!s->stage.reused && !present(env, surface, s->frame)) s->stage.retained = false;
    return (jint)(scene_wait_ns(s, (uint64_t)now) / 1000000);
}
