#include "board.h"
#include <string.h>

static uint16_t pixels[S3_WORDS];
static unsigned ticks_per_us;

/* GCC can emit these calls for aggregate initializers in freestanding
 * code. The S3 ROM's C functions use the windowed ABI. */
void *memcpy(void *dest, const void *source, size_t n)
{
    unsigned char *out = dest;
    const unsigned char *in = source;
    while (n--) *out++ = *in++;
    return dest;
}

void *memset(void *dest, int c, size_t n)
{
    unsigned char *out = dest;
    while (n--) *out++ = (unsigned char)c;
    return dest;
}

/* Keep the ROM loader's clocks. The S3 crystal is 40 MHz; the PLL can
 * supply 80, 160 or 240 MHz. Round up for a divided crystal. */
static unsigned cpu_mhz(void)
{
    uint32_t clock = REG32(0x600c0060);
    switch ((clock >> 10) & 3u) {
    case 0: return 1 + 39 / (1 + (clock & 1023u));
    case 1: return 80 * (1 + (REG32(0x600c0010) & 3u));
    default: return 240;
    }
}

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("rsr.ccount %0" : "=a"(value));
    return value;
}

void s3_delay(uint32_t us)
{
    uint32_t start = cycles();
    while (cycles() - start < us * ticks_per_us) {}
}

/* Short, repeating lines. Never wait for a disconnected console. Use the
 * USB Serial/JTAG FIFO and UART0 as configured by ROM, without routing pins. */
void s3_log(const char *message)
{
    for (; *message; ++message) {
        if (REG32(0x60038004) & 2) REG32(0x60038000) = (uint8_t)*message;
        if (((REG32(0x6000001c) >> 16) & 1023) < 127)
            REG32(0x60000000) = (uint8_t)*message;
    }
    REG32(0x60038004) = 1;
}

_Noreturn void s3_stop(const char *message)
{
    for (;;) {
        s3_log(message);
        s3_delay(1000000);
    }
}

/* Run the actual renderer on the target. Check the host reference for
 * every strip, then try a small video frame, remote overlay and touch. */
static bool probe(FcmDisplay *panel)
{
    uint32_t result = 0;
    for (unsigned top = 0; top < S3_HEIGHT; top += S3_ROWS) {
        if (!s3_band(panel, top, (FcmTouch){0})) return false;
        for (unsigned i = 0; i < S3_WORDS; ++i) result = 33 * result + pixels[i];
    }
    static const uint8_t sample[] = {0xe0, 0x1c, 0x03, 0xff};
    static FcmDisplay loop = {
        .frame = {pixels, 16, 4, 4, 4, false},
        .inputs = FCM_DISPLAY_REMOTE | FCM_DISPLAY_CAPTURE
    };
    FcmDraw sender = {fcm_display_receive, &loop};
    uint8_t packet[FCM_DISPLAY_PACKET];
    FcmTouch t;
    return result == S3_IDLE_CHECK && fcm_display_capture(&loop, sample, 4, 2, 2, 2) &&
           fcm_draw_fill(sender, 1, 1, 2, 2, 0x1234) && fcm_draw_present(sender) &&
           pixels[0] == 0xf800 && pixels[3] == 0x07e0 && pixels[5] == 0x1234 &&
           pixels[10] == 0x1234 && pixels[12] == 0x001f && pixels[15] == 0xffff &&
           fcm_touch_encode(packet, sizeof packet, (FcmTouch){367, 447, true}) &&
           fcm_touch_decode(packet, sizeof packet, &t) && t.pressed && t.x == 367 && t.y == 447;
}

_Noreturn void s3_main(void)
{
    ticks_per_us = cpu_mhz();
    static FcmDisplay panel = {.frame = {pixels, S3_WORDS, S3_WIDTH, S3_WIDTH, S3_ROWS, false}};
    if (!probe(&panel)) s3_stop("FCMCPUx S3 FAIL: renderer\r\n");
#ifdef S3_PANEL
    s3_panel(&panel);
#else
    s3_stop("FCMCPUx S3 PASS: RAM renderer, overlay, touch codec\r\n");
#endif
}
