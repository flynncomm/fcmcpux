#ifndef FCM_ANDROID_BATCH_H
#define FCM_ANDROID_BATCH_H

#include "scenes.h"
#include <string.h>

/* The sender writes captured pixels directly at bytes + HEADER_BYTES, then
 * appends any overlay. No packed structs or native-endian fields on the wire. */
typedef struct {
    uint8_t bytes[MAX_RECORD];
    size_t used;
} Batch;

static inline bool append_command(const uint8_t *packet, size_t bytes, void *user)
{
    Batch *b = user;
    if (bytes != FCM_DISPLAY_PACKET || b->used > sizeof b->bytes - bytes) return false;
    memcpy(b->bytes + b->used, packet, bytes);
    b->used += bytes;
    return true;
}

static inline bool finish_frame(Batch *b, unsigned mode)
{
    size_t offset = HEADER_BYTES + (mode & FCM_DISPLAY_CAPTURE ? VIDEO_BYTES : 0);
    if (b->used < offset || b->used > sizeof b->bytes) return false;
    size_t count = (b->used - offset) / FCM_DISPLAY_PACKET;
    uint8_t header[HEADER_BYTES] = {'F', 'D', 1, (uint8_t)mode,
                                    (uint8_t)count, (uint8_t)(count >> 8), 0, 0};
    memcpy(b->bytes, header, sizeof header);
    return record_bytes(header) == b->used;
}

static inline bool encode_frame(Batch *b, unsigned mode, FcmTouch touch)
{
    if (!mode || mode > 3 || touch.x >= WIDTH || touch.y >= HEIGHT) return false;
    b->used = HEADER_BYTES + (mode & FCM_DISPLAY_CAPTURE ? VIDEO_BYTES : 0);
    if ((mode & FCM_DISPLAY_REMOTE) &&
        !commands((FcmDraw){append_command, b}, mode & FCM_DISPLAY_CAPTURE, touch)) return false;
    return finish_frame(b, mode);
}

#endif
