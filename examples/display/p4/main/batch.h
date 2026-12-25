#ifndef FCM_P4_BATCH_H
#define FCM_P4_BATCH_H

#include "fcmcpux_display.h"

/* The LCD has its own scanout buffer. Leave it alone until a clean batch
 * ends. In combined mode the caller supplies a fresh capture after every
 * boundary, including a dropped one. Remote-only recovery needs a full fill. */
typedef struct { bool failed, needs_base; } P4Batch;
typedef enum { P4_MORE, P4_REJECTED, P4_DROPPED, P4_PRESENTED } P4Result;

static inline P4Result p4_packet(P4Batch *batch, FcmDisplay *display,
                                 const uint8_t *p, size_t bits)
{
    enum { FILL = 1, PRESENT = 5 };  /* Protocol 1 */
    FcmDisplay target = *display;
    if (batch->failed || batch->needs_base) target.present = NULL;
    if (bits != FCM_DISPLAY_PACKET * 8 || !fcm_display_receive(p, FCM_DISPLAY_PACKET, &target)) {
        batch->failed = true;
        return P4_REJECTED;
    }
    /* Interpret fields only after validation, including the boundary CRC. */
    if (p[3] == PRESENT) {
        if (!batch->failed && !batch->needs_base) return P4_PRESENTED;
        batch->failed = false;
        batch->needs_base = !(display->inputs & FCM_DISPLAY_CAPTURE);
        return P4_DROPPED;
    }
    if (batch->needs_base && p[3] == FILL &&
        (p[8] | p[9] << 8) == target.frame.width &&
        (p[10] | p[11] << 8) == target.frame.height)
        batch->needs_base = false;  /* Bounds validation also implies X=Y=0. */
    return P4_MORE;
}

#endif
