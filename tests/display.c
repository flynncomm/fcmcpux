#include "fcmcpux_display.h"
#include "pattern.h"
#include "p4/main/batch.h"
#include "s3/scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static bool save(const uint8_t *packet, size_t bytes, void *user)
{
    CHECK(bytes == FCM_DISPLAY_PACKET);
    memcpy(user, packet, bytes);
    return true;
}

static bool reject(const uint8_t *packet, size_t bytes, void *user)
{
    (void)packet;
    (void)bytes;
    (void)user;
    return false;
}

static bool show(const FcmFrame *frame, void *user)
{
    CHECK(frame->pixels != NULL);
    return ++*(int *)user == 1;
}

static bool receive_bytes(const uint8_t *bytes, size_t count, void *user)
{
    CHECK(count == FCM_DISPLAY_PAYLOAD);
    memcpy(user, bytes, count);
    return true;
}

/* Exercise semantic rejection behind the CRC check. */
static void seal(uint8_t *packet)
{
    unsigned crc = 0xffff;
    for (int byte = 0; byte < 62; ++byte)
        for (int bit = 7; bit >= 0; --bit) {
            unsigned change = ((crc >> 15) ^ (packet[byte] >> bit)) & 1;
            crc = ((crc << 1) & 0xffff) ^ (change ? 0x1021 : 0);
        }
    packet[62] = (uint8_t)crc;
    packet[63] = (uint8_t)(crc >> 8);
}

static void protocol(void)
{
    uint16_t pixels[32] = {0};
    int shown = 0;
    FcmDisplay d = {{pixels, 32, 8, 8, 4, false}, FCM_DISPLAY_LOCAL, show, NULL, &shown};
    uint8_t buffer[66];
    uint8_t *p = buffer + 1;
    FcmDraw wire = {save, p}, remote = {fcm_display_receive, &d};
    const uint8_t fill[64] = {'F','C',1,1, 2,0, 1,0, 3,0, 2,0, 31,248, [62]=0x44,0x5e};
    CHECK(fcm_draw_fill(wire, 2, 1, 3, 2, 0xf81f) && !memcmp(p, fill, 64));
    CHECK(!fcm_display_receive(p, 64, &d));
    CHECK(!fcm_display_receive(p, 64, NULL));
    d.inputs = FCM_DISPLAY_REMOTE;
    CHECK(!fcm_display_receive(NULL, 64, &d));
    for (size_t n = 0; n <= 65; ++n)
        if (n != 64) CHECK(!fcm_display_receive(p, n, &d));
    for (unsigned i = 0; i < 512; ++i) {
        p[i / 8] ^= (uint8_t)(1u << (i % 8));
        CHECK(!fcm_display_receive(p, 64, &d));
        p[i / 8] ^= (uint8_t)(1u << (i % 8));
    }
    for (unsigned i = 0; i < 32; ++i) CHECK(!pixels[i]);
    CHECK(fcm_display_receive(p, 64, &d));
    for (unsigned i = 0; i < 32; ++i)
        CHECK(pixels[i] == ((i >= 10 && i <= 12) || (i >= 18 && i <= 20) ? 0xf81f : 0));
    CHECK(!shown && fcm_draw_present(remote) && shown == 1);
    CHECK(!fcm_draw_present(remote) && shown == 2);
    CHECK(!fcm_draw_present((FcmDraw){reject, NULL}));
    CHECK(!fcm_draw_present((FcmDraw){0}));
    CHECK(!fcm_draw_terminal(remote, fill, 1));
    CHECK(!fcm_draw_fill(remote, UINT16_MAX, 1, 2, 2, 0));
    CHECK(!fcm_draw_fill(remote, 1, 2, 2, UINT16_MAX, 0));
    CHECK(!fcm_draw_fill(remote, 0, 0, 0, 1, 0));
    for (size_t i = 0; i < 4; ++i) {
        memcpy(p, fill, 64);
        p[(size_t[]){2, 3, 8, 61}[i]] = (uint8_t[]){2, 0xff, 0, 1}[i];
        seal(p);
        CHECK(!fcm_display_receive(p, 64, &d));
    }
    FcmTouch t = {799, 479, true}, result = {0};
    CHECK(!fcm_touch_encode(NULL, 64, t) && !fcm_touch_encode(p, 63, t));
    CHECK(!fcm_touch_decode(fill, 64, &result));
    CHECK(fcm_touch_encode(p, 64, t) && p[62] == 0x0b && p[63] == 0xa5);
    CHECK(!fcm_display_receive(p, 64, &d));
    CHECK(fcm_touch_decode(p, 64, &result) && result.x == 799 && result.y == 479 && result.pressed);
    p[4] ^= 1;
    CHECK(!fcm_touch_decode(p, 64, &result) && result.x == 799);
    p[4] ^= 1;
    p[8] = 2;
    seal(p);
    CHECK(!fcm_touch_decode(p, 64, &result) && result.pressed);
    t.pressed = false;
    CHECK(fcm_touch_encode(p, 64, t) && fcm_touch_decode(p, 64, &result) && !result.pressed);
}

static void drawing(void)
{
    uint16_t pixels[288 * 8] = {0}, run[24];
    uint8_t packet[64], serial[48] = {0}, received[48] = {0};
    FcmDisplay d = {{pixels, 288 * 8, 288, 288, 8, false}, FCM_DISPLAY_REMOTE, NULL, NULL, received};
    FcmDraw draw = {fcm_display_receive, &d}, wire = {save, packet};
    for (unsigned i = 0; i < 24; ++i) run[i] = (uint16_t)(i * 0x123);
    CHECK(fcm_draw_pixels(draw, 264, 7, run, 24));
    CHECK(!memcmp(pixels + 288 * 7 + 264, run, sizeof run));
    CHECK(!fcm_draw_pixels(draw, 265, 7, run, 24));
    CHECK(!fcm_draw_pixels(draw, 0, 0, run, 25));
    CHECK(!fcm_draw_pixels(draw, 0, 0, NULL, 1));
    CHECK(fcm_draw_pixels(wire, 0, 0, run, 24));
    packet[8] = 25;
    seal(packet);
    CHECK(!fcm_display_receive(packet, 64, &d));
    char text[50];
    memset(text, 'A', sizeof text);
    text[49] = 0;
    CHECK(!fcm_draw_text(draw, 0, 0, 1, 1, text));
    text[48] = 0;
    CHECK(!fcm_draw_text(draw, 1, 0, 1, 1, text));
    CHECK(!fcm_draw_text(draw, 0, 0, UINT16_MAX, 1, text));
    CHECK(!fcm_draw_text(draw, 0, 0, 1, 1, "x\n"));
    CHECK(fcm_draw_text(wire, 0, 0, 1, 1, text));
    packet[61] = 0xff;
    seal(packet);
    CHECK(!fcm_display_receive(packet, 64, &d) && !pixels[1]);
    CHECK(fcm_draw_text(draw, 0, 0, 1, 1, text));
    CHECK(!pixels[0] && pixels[1] && pixels[283] && !pixels[287]);
    CHECK(!memcmp(pixels + 288 * 7 + 264, run, sizeof run)); /* transparent */
    CHECK(!fcm_draw_terminal(draw, serial, 48));
    d.terminal = reject;
    CHECK(!fcm_draw_terminal(draw, serial, 48));
    d.terminal = receive_bytes;
    serial[0] = 0x1b;
    serial[47] = 0xff;
    CHECK(fcm_draw_terminal(draw, serial, 48) && !memcmp(serial, received, sizeof serial));
    CHECK(!fcm_draw_terminal(wire, serial, 49));
    CHECK(fcm_draw_terminal(wire, serial, 48));
    packet[8] = 49;
    seal(packet);
    CHECK(!fcm_display_receive(packet, 64, &d));
}

static void capture(void)
{
    uint16_t guard[24];
    for (int i = 0; i < 24; ++i) guard[i] = 123;
    FcmDisplay d = {.frame = {guard + 1, 22, 6, 4, 4, false}};
    const uint8_t src[] = {0xe0, 0x1c, 0x12, 0x03, 0xff};
    CHECK(!fcm_display_capture(&d, src, 5, 2, 2, 3));
    d.inputs = FCM_DISPLAY_CAPTURE;
    CHECK(!fcm_display_capture(&d, src, 4, 2, 2, 3));
    CHECK(!fcm_display_capture(&d, src, 5, 2, 2, 1));
    CHECK(!fcm_display_capture(&d, src, 5, 0, 2, 3));
    CHECK(!fcm_display_capture(&d, src, 5, 2, 1, 3));
    CHECK(!fcm_display_capture(&d, src, 5, 3, 2, 3));
    CHECK(!fcm_display_capture(&d, src, SIZE_MAX, 2, 2, SIZE_MAX));
    CHECK(!fcm_display_capture(&d, NULL, 5, 2, 2, 3));
    d.frame.capacity--;
    CHECK(!fcm_display_capture(&d, src, 5, 2, 2, 3));
    CHECK(!fcm_draw_fill(fcm_display_local(&d), 0, 0, 1, 1, 0));
    d.frame.capacity++;
    d.frame.stride = SIZE_MAX;
    CHECK(!fcm_display_capture(&d, src, 5, 2, 2, 3));
    d.frame.stride = 6;
    for (unsigned i = 0; i < 24; ++i) CHECK(guard[i] == 123);
    CHECK(fcm_display_capture(&d, src, 5, 2, 2, 3));
    const uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    CHECK(guard[0] == 123 && guard[23] == 123);
    for (unsigned i = 1; i < 23; ++i) {
        unsigned x = (i - 1) % 6, y = (i - 1) / 6;
        CHECK(guard[i] == (x < 4 ? colors[(y / 2) * 2 + x / 2] : 123));
    }
    CHECK(!fcm_draw_fill((FcmDraw){fcm_display_receive, &d}, 0, 0, 1, 1, 0));
    CHECK(fcm_draw_fill(fcm_display_local(&d), 0, 0, 1, 1, 0) && !guard[1]);
}

static void palette(void)
{
    /* Every RGB332 code, with padding between rotated output rows. */
    const unsigned red[] = {0, 4, 9, 13, 18, 22, 27, 31}, blue[] = {0, 10, 21, 31};
    uint8_t indices[256];
    uint16_t pixels[256 * 3];
    for (unsigned i = 0; i < 256; ++i) indices[i] = (uint8_t)i;
    memset(pixels, 0x55, sizeof pixels);
    FcmDisplay d = {.frame = {pixels, 256 * 3, 3, 256, 1, true}, .inputs = FCM_DISPLAY_CAPTURE};
    CHECK(fcm_display_capture(&d, indices, 256, 256, 1, 256));
    for (unsigned i = 0; i < 256; ++i) {
        unsigned rgb = red[i >> 5] * 2048 + ((i >> 2) & 7) * 9 * 32 + blue[i & 3];
        CHECK(pixels[3 * i] == rgb);
        CHECK(pixels[3 * i + 1] == 0x5555 && pixels[3 * i + 2] == 0x5555);
    }
    const uint16_t run[] = {0x1234, 0x5678};
    CHECK(fcm_draw_pixels(fcm_display_local(&d), 254, 0, run, 2));
    CHECK(pixels[762] == run[0] && pixels[765] == run[1] && pixels[763] == 0x5555);
}

static void boards(void)
{
    static uint8_t video[VIDEO_W * VIDEO_H];
    static uint16_t host[WIDTH * HEIGHT], lcd[WIDTH * HEIGHT];
    FcmDisplay a = {.frame = {host, WIDTH * HEIGHT, WIDTH, WIDTH, HEIGHT, false},
                    .inputs = FCM_DISPLAY_CAPTURE};
    FcmDisplay b = {.frame = {lcd, WIDTH * HEIGHT, HEIGHT, WIDTH, HEIGHT, true},
                    .inputs = FCM_DISPLAY_CAPTURE | FCM_DISPLAY_REMOTE};
    FcmDraw local = fcm_display_local(&a), spi = {fcm_display_receive, &b};
    color_bars(video);
    for (unsigned i = 0; i < 3; ++i) {
        if (!i) {
            FcmTouch press = {799, 479, true};
            CHECK(remote_scene(local, &press) && remote_scene(spi, &press));
            CHECK(host[WIDTH * HEIGHT - 1] == 0xfda7);
        } else {
            CHECK(fcm_display_capture(&a, video, sizeof video, VIDEO_W, VIDEO_H, VIDEO_W));
            CHECK(fcm_display_capture(&b, video, sizeof video, VIDEO_W, VIDEO_H, VIDEO_W));
            if (i == 2) CHECK(capture_label(local) && capture_label(spi));
            CHECK(fcm_draw_present(spi));
            CHECK(host[42 * WIDTH + 40] == (i == 2 ? 0x08c4 : 0xffff));
        }
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = 0; x < WIDTH; ++x)
                CHECK(host[WIDTH * y + x] == lcd[HEIGHT * x + HEIGHT - 1 - y]);
    }
}

static void p4_batches(void)
{
    static uint16_t lcd[WIDTH * HEIGHT];
    static uint8_t video[VIDEO_W * VIDEO_H];
    uint8_t fill[64], text[64], present[64], bad[64];
    CHECK(fcm_draw_fill((FcmDraw){save, fill}, 40, 42, 434, 70, 0x08c4));
    CHECK(fcm_draw_text((FcmDraw){save, text}, 60, 62, 4, 0xffff, "RGB332 / 400x240"));
    CHECK(fcm_draw_present((FcmDraw){save, present}));
    int shown = 0;
    FcmDisplay d = {{lcd, WIDTH * HEIGHT, HEIGHT, WIDTH, HEIGHT, true},
                    FCM_DISPLAY_REMOTE | FCM_DISPLAY_CAPTURE, show, NULL, &shown};
    P4Batch batch = {0};
    /* A damaged label or boundary must never reach the LCD callback. */
    CHECK(fcm_display_capture(&d, video, sizeof video, VIDEO_W, VIDEO_H, VIDEO_W));
    CHECK(p4_packet(&batch, &d, fill, 512) == P4_MORE);
    memcpy(bad, text, sizeof bad);
    bad[14] ^= 1;
    CHECK(p4_packet(&batch, &d, bad, 512) == P4_REJECTED);
    memcpy(bad, present, sizeof bad);
    bad[62] ^= 1;
    CHECK(p4_packet(&batch, &d, bad, 512) == P4_REJECTED);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_DROPPED && !shown);
    CHECK(fcm_display_capture(&d, video, sizeof video, VIDEO_W, VIDEO_H, VIDEO_W));
    CHECK(p4_packet(&batch, &d, fill, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, text, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_PRESENTED && shown == 1);
    int white = 0;
    for (int i = 0; i < WIDTH * HEIGHT; ++i) white += lcd[i] == 0xffff;
    CHECK(white == 3440);

    /* Without a new capture, require a full redraw after a failed batch.
     * Incremental commands alone would leak the previously rejected pixels. */
    d.inputs = FCM_DISPLAY_REMOTE;
    shown = 0;
    CHECK(p4_packet(&batch, &d, fill, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, text, 511) == P4_REJECTED);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_DROPPED);
    CHECK(p4_packet(&batch, &d, text, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_DROPPED && !shown);
    CHECK(fcm_draw_fill((FcmDraw){save, fill}, 0, 0, WIDTH, HEIGHT, 0x1234));
    CHECK(p4_packet(&batch, &d, fill, 513) == P4_REJECTED);
    CHECK(p4_packet(&batch, &d, fill, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_DROPPED && !shown);
    CHECK(p4_packet(&batch, &d, fill, 512) == P4_MORE);
    CHECK(p4_packet(&batch, &d, present, 512) == P4_PRESENTED && shown == 1);
    for (int i = 0; i < WIDTH * HEIGHT; ++i) CHECK(lcd[i] == 0x1234);
}

static void amoled(void)
{
    static uint16_t tile[S3_WORDS], screen[S3_WIDTH * S3_HEIGHT];
    FcmDisplay strip = {.frame = {tile, S3_WORDS, S3_WIDTH, S3_WIDTH, S3_ROWS, false}};
    FcmTouch touch = {0};
    CHECK(s3_touch((uint8_t[]){1, 0x81, 0x6f, 0x31, 0xbf}, &touch));
    CHECK(touch.pressed && touch.x == 367 && touch.y == 447);
    CHECK(!s3_touch((uint8_t[]){1, 1, 112, 0, 0}, &touch));
    CHECK(!s3_touch((uint8_t[]){1, 0, 0, 1, 192}, &touch));
    CHECK(touch.pressed && touch.x == 367 && touch.y == 447);
    CHECK(s3_touch((uint8_t[5]){0}, &touch) && !touch.pressed && touch.y == 447);
    CHECK(!s3_band(&strip, 1, touch) && !s3_band(&strip, S3_HEIGHT, touch));
    CHECK(!s3_band(&strip, 0, (FcmTouch){S3_WIDTH, 0, true}));

    uint32_t result = 0;
    for (unsigned top = 0; top < S3_HEIGHT; top += S3_ROWS) {
        CHECK(s3_band(&strip, top, touch));
        memcpy(screen + top * S3_WIDTH, tile, sizeof tile);
        for (unsigned i = 0; i < S3_WORDS; ++i) result = result * 33 + tile[i];
    }
    CHECK(result == S3_IDLE_CHECK);
    /* Compare incremental updates against a full redraw across every seam. */
    for (unsigned y = 0; y <= S3_HEIGHT; ++y) {
        FcmTouch next = {(uint16_t)(y % 2 ? 367 : 0), (uint16_t)y, y < S3_HEIGHT};
        for (unsigned top = 0; top < S3_HEIGHT; top += S3_ROWS) {
            CHECK(!s3_dirty(top, next, next));
            CHECK(s3_band(&strip, top, next));
            uint16_t *row = screen + top * S3_WIDTH;
            if (s3_dirty(top, touch, next)) memcpy(row, tile, sizeof tile);
            CHECK(!memcmp(row, tile, sizeof tile));
        }
        if (next.pressed) CHECK(screen[y * S3_WIDTH + next.x] == 0xfda7);
        touch = next;
    }
}

int main(void)
{
    protocol();
    drawing();
    capture();
    palette();
    boards();
    p4_batches();
    amoled();
    puts("PASS: display packets, touch, RGB332 capture, rotation, P4 batch recovery and S3 strips");
    return 0;
}
