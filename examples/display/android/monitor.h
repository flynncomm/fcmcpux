#ifndef FCM_SHOWCASE_MONITOR_H
#define FCM_SHOWCASE_MONITOR_H

#include "panel.h"
#include <string.h>

/* Read-only terminal snapshots on the dedicated USB link. Each cell is
 * a Unicode scalar and two RGB565 words, all little-endian. */
enum { COLS = 80, ROWS = 24, MONITOR_BYTES = HEADER_BYTES + COLS * ROWS * 8 };
static const uint8_t screen_type[HEADER_BYTES] = {'F', 'T', 1, 0, COLS, ROWS, 0, 0};

static inline bool monitor_header(const uint8_t *header)
{
    return !memcmp(header, screen_type, sizeof screen_type);
}

bool monitor_receive(Panel *panel, const uint8_t *data, size_t bytes, bool hold);

#endif
