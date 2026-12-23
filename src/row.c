#include "fcmcpux.h"
#include <stdbool.h>
#include <string.h>

#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(FCM_NO_NEON)
#include <arm_neon.h>
#define FCM_NEON_BLOCKS

/* Each block covers 16 complete cells. The caller handles unaligned
 * starts and short tails without loading beyond either end of a row. */
static inline bool equal16(const uint32_t *a, const uint32_t *b)
{
    uint32x4_t diff = vdupq_n_u32(0);
    for (int i = 0; i < 16; i += 4)
        diff = vorrq_u32(diff, veorq_u32(vld1q_u32(a + i), vld1q_u32(b + i)));
    return vmaxvq_u32(diff) == 0;
}
#endif

FcmSpan fcm_changed_span(const uint32_t *previous, const uint32_t *current,
                         size_t count)
{
    size_t first = 0, end = count;
    if (count && previous[0] != current[0] && previous[count - 1] != current[count - 1])
        return (FcmSpan){0, count};
#ifdef FCM_NEON_BLOCKS
    while (count - first >= 16 && equal16(previous + first, current + first))
        first += 16;
#else
    if (count >= 16 && memcmp(previous, current, count * sizeof(*previous)) == 0)
        return (FcmSpan){0, 0};
#endif
    while (first < count && previous[first] == current[first]) ++first;
    if (first == count) return (FcmSpan){0, 0};
#ifdef FCM_NEON_BLOCKS
    while (end - first > 16 && equal16(previous + end - 16, current + end - 16))
        end -= 16;
#endif
    while (end > first + 1 && previous[end - 1] == current[end - 1]) --end;
    return (FcmSpan){first, end};
}
