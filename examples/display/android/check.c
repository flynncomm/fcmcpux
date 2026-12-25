#include "batch.h"
#include "panel.h"
#include "game.h"
#include "monitor.h"
#include "../../../tests/require_assert.h"
#include <stdio.h>

static Panel demo, phone;
static Batch batch;

static void round_trip(unsigned mode, FcmTouch t)
{
    assert(panel_demo(&demo, mode, t));
    assert(encode_frame(&batch, mode, t));
    assert(panel_receive(&phone, batch.bytes, batch.used));
    assert(!memcmp(demo.pixels[demo.front], phone.pixels[phone.front], sizeof phone.pixels[0]));
}

static void rejected(size_t length)
{
    unsigned previous = phone.front;
    assert(!panel_receive(&phone, batch.bytes, length));
    assert(previous == phone.front);
    assert(!memcmp(demo.pixels[demo.front], phone.pixels[phone.front], sizeof phone.pixels[0]));
}

static void headers(void)
{
    uint8_t header[HEADER_BYTES] = {'F', 'D', 1, 3, 0, 1, 0, 0};
    assert(record_bytes(header) == MAX_RECORD);
    for (size_t i = 0; i < HEADER_BYTES; ++i) {
        header[i] ^= 0x80;
        assert(!record_bytes(header));
        header[i] ^= 0x80;
    }
    header[4] = 1;
    assert(!record_bytes(header)); /* 257 commands */
    header[3] = FCM_DISPLAY_CAPTURE;
    header[5] = 0;
    assert(!record_bytes(header)); /* capture only cannot carry commands */
    header[4] = 0;
    assert(record_bytes(header) == HEADER_BYTES + VIDEO_BYTES);
    header[3] = FCM_DISPLAY_REMOTE;
    assert(!record_bytes(header));
}

static void terminal_snapshot(void)
{
    uint8_t data[MONITOR_BYTES] = {0};
    memcpy(data, screen_type, HEADER_BYTES);
    unsigned before = phone.front;
    for (size_t i = 0; i < HEADER_BYTES; ++i) {
        data[i] ^= 1;
        assert(!monitor_receive(&phone, data, sizeof data, false));
        data[i] ^= 1;
    }
    assert(!monitor_receive(&phone, data, sizeof data - 1, false));
    assert(!monitor_receive(&phone, data, sizeof data + 1, false));
    assert(!monitor_receive(&phone, NULL, sizeof data, false));
    assert(!record_bytes(data));
    assert(!panel_receive(&phone, data, sizeof data));
    assert(monitor_receive(&phone, data, sizeof data, true));
    assert(phone.front == before);
    const uint8_t cell[] = {0x81, 0x28, 0, 0, 0x34, 0x12, 0xcd, 0xab};
    memcpy(data + HEADER_BYTES, cell, 8);
    memcpy(data + sizeof data - 8, cell, 8);
    assert(monitor_receive(&phone, data, sizeof data, false));
    uint16_t *p = phone.pixels[phone.front];
    assert(phone.front != before && p[0] == 0x1234 && p[5] == 0xabcd);
    assert(p[WIDTH * (HEIGHT - 2) + WIDTH - 2] == 0x1234);
    assert(p[WIDTH * HEIGHT - 1] == 0xabcd);
    memset(data + HEADER_BYTES, 0xff, sizeof data - HEADER_BYTES);
    assert(monitor_receive(&phone, data, sizeof data, true));
    assert(phone.pixels[phone.front] == p && p[0] == 0x1234);
    assert(monitor_receive(&phone, data, sizeof data, false));
    assert(phone.pixels[phone.front][0] == 0xffff);
}

static void controller(void)
{
    static uint32_t rgb[GAME_W * GAME_H];
    assert(!game_frame(&batch, NULL, 0, false));
    for (unsigned i = 0; i < GAME_KEYS; ++i) {
        FcmTouch t = {(uint16_t)(i < 4 ? 0 : WIDTH - 1), (uint16_t)(i % 4 * 120 + 119), true};
        assert(game_controls(t) == 1u << i);
        assert(game_frame(&batch, rgb, game_controls(t), true));
        assert(panel_receive(&phone, batch.bytes, batch.used));
        assert(phone.pixels[phone.front][(t.y - 10) * WIDTH + (i < 4 ? 8 : 790)] ==
               (i == 7 ? 0xfda9 : 0x67b9));
        t.pressed = false;
        assert(!game_controls(t));
    }
    assert(!game_controls((FcmTouch){WIDTH, 0, true}));
    assert(!game_controls((FcmTouch){0, HEIGHT, true}));
    assert(game_controls((FcmTouch){80, 0, true}) == (LEFT | UP | FIRE));
    assert(game_controls((FcmTouch){719, 479, true}) == (RIGHT | DOWN | FIRE));
    assert(game_controls((FcmTouch){400, 240, true}) == FIRE);
    for (int y = 0; y < GAME_H; ++y)
        for (int x = 0; x < GAME_W; ++x)
            rgb[y * GAME_W + x] = (uint32_t)((x & 255) << 16 | y << 8 | ((x ^ y) & 255));
    assert(game_frame(&batch, rgb, 0, false));
    assert(panel_receive(&phone, batch.bytes, batch.used));
    for (int y = 0; y < VIDEO_H; ++y)
        for (int x = 0; x < GAME_W; ++x) {
            int row = y * 5 / 6;
            unsigned expected = (x & 224) | ((row / 32) << 2) | (((x ^ row) & 255) / 64);
            assert(batch.bytes[HEADER_BYTES + y * VIDEO_W + x + 40] == expected);
        }
}

int main(void)
{
    const FcmTouch touches[] = {{400, 240, false}, {0, 0, true}, {799, 479, true},
                                {1, 479, false}, {799, 0, false}};
    headers();
    color_bars(batch.bytes + HEADER_BYTES);
    for (size_t i = 0; i < sizeof touches / sizeof *touches; ++i) {
        assert(panel_demo(&demo, 0, touches[i]));
        assert(demo.pixels[demo.front][47 * WIDTH + 36] == 0x67b9);
        round_trip(FCM_DISPLAY_CAPTURE, touches[i]);
        round_trip(FCM_DISPLAY_REMOTE | FCM_DISPLAY_CAPTURE, touches[i]);
    }
    assert(!panel_demo(&demo, 4, touches[0]));
    assert(!panel_demo(&demo, 0, (FcmTouch){800, 0, true}));
    assert(!panel_receive(&phone, NULL, 0));
    for (size_t n = 0; n < batch.used; ++n) assert(!panel_receive(&phone, batch.bytes, n));
    rejected(batch.used + 1);
    batch.bytes[HEADER_BYTES] ^= 0xff; /* Change video and corrupt only the final packet. */
    batch.bytes[batch.used - 1] ^= 1;
    rejected(batch.used);
    for (size_t i = 0; i < sizeof touches / sizeof *touches; ++i)
        round_trip(FCM_DISPLAY_REMOTE, touches[i]);

    /* Even correctly checksummed commands require exactly one final PRESENT. */
    uint8_t *first = batch.bytes + HEADER_BYTES;
    uint8_t *last = batch.bytes + batch.used - FCM_DISPLAY_PACKET;
    memcpy(last, first, FCM_DISPLAY_PACKET);
    rejected(batch.used);
    assert(encode_frame(&batch, FCM_DISPLAY_REMOTE, touches[0]));
    memcpy(first, batch.bytes + batch.used - FCM_DISPLAY_PACKET, FCM_DISPLAY_PACKET);
    rejected(batch.used);

    /* A partial remote redraw starts with the last accepted image. */
    batch.used = HEADER_BYTES;
    batch.bytes[4] = 2;
    FcmDraw draw = {append_command, &batch};
    assert(fcm_draw_fill(draw, 799, 479, 1, 1, 0x1234));
    assert(fcm_draw_present(draw));
    assert(panel_receive(&phone, batch.bytes, batch.used));
    demo.pixels[demo.front][WIDTH * HEIGHT - 1] = 0x1234;
    assert(!memcmp(demo.pixels[demo.front], phone.pixels[phone.front], sizeof phone.pixels[0]));
    terminal_snapshot();
    controller();
    puts("PASS: Android scenes, atomic rejection, terminal snapshots, video scaling and game controls");
    return 0;
}
