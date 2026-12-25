/* Waveshare ESP32-S3-Touch-AMOLED-1.8 only. Slow, polled GPIO keeps this
 * first bench test independent of DMA, caches, PSRAM and an OS. */
#include "board.h"

enum {
    D0 = 4, SCK = 11, CS = 12, SCL = 14, SDA = 15,
    AXP2101 = 0x34, TCA9554 = 0x20, FT3168 = 0x38, CST820 = 0x15
};
#define BIT(pin) (1u << (pin))
#define SET REG32(0x60004008)
#define CLEAR REG32(0x6000400c)
#define INPUT REG32(0x6000403c)

static void output(unsigned pin, bool high, bool open_drain)
{
    REG32(0x60004028) = BIT(pin);             /* Disable while routing. */
    if (high) SET = BIT(pin);
    else CLEAR = BIT(pin);
    REG32(0x60004074 + 4 * pin) = open_drain ? BIT(2) : 0;
    REG32(0x60004554 + 4 * pin) = BIT(10) | 256; /* GPIO enable and data */
    REG32(0x60009004 + 4 * pin) = BIT(12) | (2u << 10) |
                                  (open_drain ? BIT(9) | BIT(8) : 0);
    REG32(0x60004024) = BIT(pin);
}

/* Standard-mode I2C. A high output releases the line. Bound clock
 * stretching so a stuck bus produces a diagnostic instead of hanging. */
static bool clock_high(void)
{
    SET = BIT(SCL);
    for (unsigned i = 0; i < 200; ++i) {
        s3_delay(5);
        if (INPUT & BIT(SCL)) return true;
    }
    return false;
}

static bool start(void)
{
    SET = BIT(SDA);
    s3_delay(5);
    if (!clock_high() || !(INPUT & BIT(SDA))) return false;
    CLEAR = BIT(SDA);
    s3_delay(5);
    CLEAR = BIT(SCL);
    return true;
}

static bool stop(void)
{
    CLEAR = BIT(SDA);
    s3_delay(5);
    bool ok = clock_high();
    SET = BIT(SDA);
    s3_delay(5);
    return ok && (INPUT & BIT(SDA));
}

/* The ninth clock is the ACK, driven by the receiver. */
static bool exchange(uint8_t out, uint8_t *in, bool last)
{
    unsigned value = 0;
    for (unsigned mask = 0x80; mask; mask >>= 1) {
        if (in || (out & mask)) SET = BIT(SDA);
        else CLEAR = BIT(SDA);
        s3_delay(5);
        if (!clock_high()) return false;
        if (INPUT & BIT(SDA)) value |= mask;
        CLEAR = BIT(SCL);
    }
    if (in && !last) CLEAR = BIT(SDA);
    else SET = BIT(SDA);
    s3_delay(5);
    if (!clock_high()) return false;
    bool ack = !(INPUT & BIT(SDA));
    CLEAR = BIT(SCL);
    if (in) *in = (uint8_t)value;
    return in || ack;
}

static bool send(uint8_t byte)
{
    return exchange(byte, NULL, false);
}

static bool read_registers(unsigned device, uint8_t reg, uint8_t *data, unsigned count)
{
    bool ok = start() && send((uint8_t)(device << 1)) && send(reg) && start() &&
              send((uint8_t)((device << 1) | 1));
    for (unsigned i = 0; ok && i < count; ++i)
        ok = exchange(0, data + i, i == count - 1);
    return stop() && ok;
}

static bool expander(uint8_t reg, uint8_t data)
{
    bool ok = start() && send(TCA9554 << 1) && send(reg) && send(data);
    return stop() && ok;
}

static unsigned reset_panel(void)
{
    output(SDA, true, true);
    output(SCL, true, true);
    uint8_t id, latch, direction;
    if (!read_registers(AXP2101, 3, &id, 1) || id != 0x4a)
        s3_stop("FCMCPUx S3 FAIL: AXP2101 ID or I2C bus\r\n");
    /* Pulse just P0 (LCD reset), P1 (power enable) and P2 (touch reset).
     * Leave the PMIC, other expander outputs and SD card alone. */
    if (!read_registers(TCA9554, 1, &latch, 1) ||
        !read_registers(TCA9554, 3, &direction, 1) ||
        !expander(1, latch & 0xf8) || !expander(3, direction & 0xf8))
        s3_stop("FCMCPUx S3 FAIL: TCA9554 setup\r\n");
    s3_delay(20000);
    if (!expander(1, latch | 7)) s3_stop("FCMCPUx S3 FAIL: reset release\r\n");
    s3_delay(150000);
    for (unsigned i = 0; i < 10; ++i) {
        bool v1 = read_registers(FT3168, 2, &id, 1);
        bool v2 = read_registers(CST820, 2, &id, 1);
        if (v1 && v2) s3_stop("FCMCPUx S3 FAIL: ambiguous touch addresses\r\n");
        if (v1 || v2) return v1 ? FT3168 : CST820;
        s3_delay(20000);
    }
    s3_stop("FCMCPUx S3 FAIL: no touch at 0x38 or 0x15\r\n");
}

/* QSPI mode 0. The 32-bit header and register data use D0 only.
 * Switch to four lanes for RGB565 pixels, high nibble first. */
static void byte(uint8_t data)
{
    for (unsigned bit = 0x80; bit; bit >>= 1) {
        if (data & bit) SET = BIT(D0);
        else CLEAR = BIT(D0);
        SET = BIT(SCK);
        CLEAR = BIT(SCK);
    }
}

static void header(uint8_t opcode, uint8_t reg)
{
    CLEAR = BIT(CS);
    byte(opcode);
    byte(0);
    byte(reg);
    byte(0);
}

static void command(uint8_t reg, int parameter)
{
    header(0x02, reg);
    if (parameter >= 0) byte((uint8_t)parameter);
    SET = BIT(CS);
}

static void window(uint8_t reg, unsigned first, unsigned count)
{
    unsigned last = first + count - 1;
    header(0x02, reg);
    byte((uint8_t)(first >> 8));
    byte((uint8_t)first);
    byte((uint8_t)(last >> 8));
    byte((uint8_t)last);
    SET = BIT(CS);
}

typedef struct { unsigned left, top; } Position;

static bool present(const FcmFrame *frame, void *user)
{
    const Position *position = user;
    window(0x2a, position->left, S3_WIDTH);
    window(0x2b, position->top, S3_ROWS);
    header(0x32, 0x2c);
    for (unsigned i = 0; i < S3_WORDS; ++i) {
        unsigned pixel = frame->pixels[i];
        for (unsigned bits = 16; bits; bits -= 4) {
            CLEAR = 15u << D0;
            SET = ((pixel >> (bits - 4)) & 15u) << D0;
            SET = BIT(SCK);
            CLEAR = BIT(SCK);
        }
    }
    SET = BIT(CS);
    return true;
}

static void init_display(bool v2)
{
    output(CS, true, false);
    output(SCK, false, false);
    for (unsigned pin = D0; pin < D0 + 4; ++pin) output(pin, false, false);
    command(0x01, -1); /* Software reset */
    s3_delay(150000);
    if (v2) {
        command(0xfe, 0);    /* CO5300 command page */
        command(0xc4, 0x80); /* SPI mode */
    }
    command(0x36, 0);    /* Portrait, RGB */
    command(0x3a, 0x55); /* 16 bits per pixel */
    command(0x11, -1);   /* Sleep out */
    s3_delay(150000);
    command(0x53, 0x20); /* Brightness control */
    command(0x51, 0);
    command(0x29, -1);   /* Display on */
    s3_delay(10000);
}

_Noreturn void s3_panel(FcmDisplay *panel)
{
    unsigned device = reset_panel();
    bool v2 = device == CST820;
    Position position = {v2 ? 16u : 0u, 0};
    panel->user = &position;
    panel->present = present;
    init_display(v2);
    FcmTouch old = {0};
    for (; position.top < S3_HEIGHT; position.top += S3_ROWS)
        if (!s3_band(panel, position.top, old)) s3_stop("FCMCPUx S3 FAIL: draw\r\n");
    command(0x51, 0x50);

    unsigned misses = 0, idle = 0, tick = 0;
    for (;;) {
        if (tick++ % 50 == 0)
            s3_log(v2 ? "FCMCPUx S3 SENT: V2 CO5300 + CST820\r\n" :
                        "FCMCPUx S3 SENT: V1 SH8601 + FT3168\r\n");
        s3_delay(20000);
        uint8_t report[5];
        FcmTouch next = old;
        if (read_registers(device, 2, report, sizeof report) && s3_touch(report, &next))
            misses = 0;
        else if (misses < 3) ++misses;
        if (misses == 3) next.pressed = false; /* Touch controller may sleep. */
        if (next.pressed) {
            if (idle == 3000) command(0x51, 0x50);
            idle = 0;
        } else if (idle < 3000 && ++idle == 3000) {
            command(0x51, 0); /* Blank the static pattern after about a minute. */
        }
        for (position.top = 0; position.top < S3_HEIGHT; position.top += S3_ROWS)
            if (s3_dirty(position.top, old, next) && !s3_band(panel, position.top, next))
                s3_stop("FCMCPUx S3 FAIL: redraw\r\n");
        old = next;
    }
}
