#ifndef FCM_TARGET_H
#define FCM_TARGET_H
#include <raylib.h>
#include <rlgl.h>

/* The caches need only an RGBA attachment. raylib's LoadRenderTexture and
 * IsRenderTextureValid require depth; check the actual color-only FBO. */
static inline RenderTexture2D fcm_target(int width, int height)
{
    RenderTexture2D target = {.id = rlLoadFramebuffer()};
    if (!target.id) return target;
    int format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    target.texture = (Texture2D){rlLoadTexture(NULL, width, height, format, 1),
                                 width, height, 1, format};
    if (target.texture.id) {
        rlFramebufferAttach(target.id, target.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0,
                            RL_ATTACHMENT_TEXTURE2D, 0);
        if (rlFramebufferComplete(target.id)) return target;
    }
    UnloadRenderTexture(target);
    return (RenderTexture2D){0};
}
#endif
