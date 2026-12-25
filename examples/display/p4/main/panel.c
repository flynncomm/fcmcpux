/* Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3, ESP-IDF 5.5.5. */
#include "pattern.h"
#include "batch.h"
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/pulse_cnt.h"
#include "driver/spi_slave.h"
#include "esp_cam_ctlr_dvp.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

_Static_assert(BSP_LCD_H_RES == HEIGHT && BSP_LCD_V_RES == WIDTH &&
               BSP_LCD_BITS_PER_PIXEL == 16, "select 480x800 RGB565");

enum { READY = 32, PCLK = 2, DE = 3, FRAME_BYTES = VIDEO_W * VIDEO_H };
typedef struct {
    esp_cam_ctlr_trans_t transfer;
    int active_clocks;
} Capture;

static esp_lcd_panel_handle_t lcd;
static esp_lcd_touch_handle_t sensor;
static SemaphoreHandle_t copied;
static QueueHandle_t available, completed;
static pcnt_unit_handle_t pixel_counter;
static int active_clocks;
static FcmTouch touch;

static bool IRAM_ATTR copy_done(esp_lcd_panel_handle_t panel,
                                esp_lcd_dpi_panel_event_data_t *event, void *user)
{
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(copied, &wake);
    return wake == pdTRUE;
}

static bool present(const FcmFrame *frame, void *user)
{
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(lcd, 0, 0, HEIGHT, WIDTH, frame->pixels));
    /* The BSP copies from our canvas asynchronously. Never draw over it
     * until DMA2D has released the source, including on a slow frame. */
    ESP_ERROR_CHECK(xSemaphoreTake(copied, pdMS_TO_TICKS(1000)) ? ESP_OK : ESP_ERR_TIMEOUT);
    return true;
}

static void read_touch(void)
{
    esp_lcd_touch_point_data_t p;
    uint8_t n = 0;
    touch.pressed = false;
    if (sensor && esp_lcd_touch_read_data(sensor) == ESP_OK &&
        esp_lcd_touch_get_data(sensor, &p, &n, 1) == ESP_OK &&
        n && p.x < HEIGHT && p.y < WIDTH)
        touch = (FcmTouch){p.y, HEIGHT - 1 - p.x, true};
}

static void IRAM_ATTR ready(spi_slave_transaction_t *t) { gpio_set_level(READY, 1); }
static void IRAM_ATTR busy(spi_slave_transaction_t *t)  { gpio_set_level(READY, 0); }

static void start_spi(void)
{
    spi_bus_config_t bus = {
        .sclk_io_num = 28, .mosi_io_num = 29, .miso_io_num = 30,
        .quadwp_io_num = -1, .quadhd_io_num = -1
    };
    spi_slave_interface_config_t slave = {
        .spics_io_num = 31, .mode = 0, .queue_size = 1,
        .post_setup_cb = ready, .post_trans_cb = busy
    };
    ESP_ERROR_CHECK(gpio_set_level(READY, 0));
    ESP_ERROR_CHECK(gpio_set_direction(READY, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_pullup_en(bus.mosi_io_num));
    ESP_ERROR_CHECK(gpio_pullup_en(slave.spics_io_num));
    ESP_ERROR_CHECK(spi_slave_initialize(SPI2_HOST, &bus, &slave, SPI_DMA_CH_AUTO));
}

static void commands(FcmDisplay *d, P4Batch *batch)
{
    /* DMA needs cache-line alignment for both addresses and lengths. The
     * extra space distinguishes overlong transactions from valid ones. */
    static DRAM_DMA_ALIGNED_ATTR uint8_t tx[2 * FCM_DISPLAY_PACKET];
    static DRAM_DMA_ALIGNED_ATTR uint8_t rx[2 * FCM_DISPLAY_PACKET];
    read_touch();
    fcm_touch_encode(tx, FCM_DISPLAY_PACKET, touch);
    for (;;) {
        spi_slave_transaction_t t = {
            .length = sizeof rx * 8, .tx_buffer = tx, .rx_buffer = rx
        };
        ESP_ERROR_CHECK(spi_slave_transmit(SPI2_HOST, &t, portMAX_DELAY));
        P4Result result = p4_packet(batch, d, rx, t.trans_len);
        if (result == P4_REJECTED) ESP_LOGW("FCM", "Rejected SPI packet");
        if (result == P4_DROPPED) ESP_LOGW("FCM", "Dropped incomplete SPI batch");
        vTaskDelay(1);
        if (result == P4_PRESENTED || result == P4_DROPPED) return;
    }
}

/* IDF reports the configured size even for a short RAW8 frame. Count
 * rising PCLK edges while DE is high on the same two GPIO matrix inputs.
 * Use the overflow accumulator because a frame exceeds the 16-bit counter. */
static void start_counter(void)
{
    pcnt_unit_config_t counter = {
        .low_limit = -1, .high_limit = 30000, .flags.accum_count = true
    };
    pcnt_chan_config_t pins = {.edge_gpio_num = PCLK, .level_gpio_num = DE};
    pcnt_channel_handle_t channel;
    ESP_ERROR_CHECK(pcnt_new_unit(&counter, &pixel_counter));
    ESP_ERROR_CHECK(pcnt_new_channel(pixel_counter, &pins, &channel));
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(channel, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                                 PCNT_CHANNEL_EDGE_ACTION_HOLD));
    ESP_ERROR_CHECK(pcnt_channel_set_level_action(channel, PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                                                  PCNT_CHANNEL_LEVEL_ACTION_HOLD));
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(pixel_counter, counter.high_limit));
    ESP_ERROR_CHECK(pcnt_unit_enable(pixel_counter));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(pixel_counter));
    ESP_ERROR_CHECK(pcnt_unit_start(pixel_counter));
}

/* The driver switches to its private discard buffer when both application
 * buffers are in use. A buffer can belong to DMA, a queue or the drawing
 * task, never more than one. All expansion and rendering stay out of ISRs. */
static bool IRAM_ATTR next_buffer(esp_cam_ctlr_handle_t cam, esp_cam_ctlr_trans_t *t, void *user)
{
    /* In IDF 5.5.5 this runs at startup and at every VSYNC before
     * frame_done, including when the previous frame was discarded. */
    pcnt_unit_get_count(pixel_counter, &active_clocks);
    pcnt_unit_clear_count(pixel_counter);
    xQueueReceiveFromISR(available, t, NULL);
    return false;
}

static bool IRAM_ATTR frame_done(esp_cam_ctlr_handle_t cam, esp_cam_ctlr_trans_t *t, void *user)
{
    BaseType_t wake = pdFALSE;
    Capture frame = {*t, active_clocks};
    xQueueSendFromISR(completed, &frame, &wake);
    return wake == pdTRUE;
}

static void start_capture(void)
{
    esp_cam_ctlr_dvp_pin_config_t pins = {
        .data_width = CAM_CTLR_DATA_WIDTH_8,
        .data_io = {46, 47, 48, 49, 50, 51, 52, 5},
        .pclk_io = PCLK, .de_io = DE, .vsync_io = 4, .xclk_io = GPIO_NUM_NC
    };
    esp_cam_ctlr_dvp_config_t config = {
        .clk_src = CAM_CLK_SRC_DEFAULT,
        .h_res = VIDEO_W, .v_res = VIDEO_H, .input_data_color_type = CAM_CTLR_COLOR_RAW8,
        .cam_data_width = 8, .external_xtal = true, .pin = &pins
    };
    esp_cam_ctlr_evt_cbs_t callbacks = {
        .on_get_new_trans = next_buffer, .on_trans_finished = frame_done
    };
    esp_cam_ctlr_handle_t cam;
    start_counter();
    ESP_ERROR_CHECK(esp_cam_new_dvp_ctlr(&config, &cam));
    size_t bytes;
    ESP_ERROR_CHECK(esp_cam_ctlr_get_frame_buffer_len(cam, &bytes));
    ESP_ERROR_CHECK(bytes == FRAME_BYTES ? ESP_OK : ESP_ERR_INVALID_SIZE);
    available = xQueueCreate(2, sizeof(esp_cam_ctlr_trans_t));
    completed = xQueueCreate(2, sizeof(Capture));
    ESP_ERROR_CHECK(available && completed ? ESP_OK : ESP_ERR_NO_MEM);
    for (int i = 0; i < 2; ++i) {
        esp_cam_ctlr_trans_t t = {
            .buffer = esp_cam_ctlr_alloc_buffer(cam, FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA),
            .buflen = FRAME_BYTES
        };
        ESP_ERROR_CHECK(t.buffer ? ESP_OK : ESP_ERR_NO_MEM);
        xQueueSend(available, &t, 0);
    }
    ESP_ERROR_CHECK(esp_cam_ctlr_register_event_callbacks(cam, &callbacks, NULL));
    ESP_ERROR_CHECK(esp_cam_ctlr_enable(cam));
    ESP_ERROR_CHECK(esp_cam_ctlr_start(cam));
}

void app_main(void)
{
    esp_lcd_panel_io_handle_t io;
    copied = xSemaphoreCreateBinary();
    FcmDisplay d = {
        .frame = {heap_caps_aligned_calloc(128, WIDTH * HEIGHT, sizeof(uint16_t), MALLOC_CAP_SPIRAM),
                  WIDTH * HEIGHT, HEIGHT, WIDTH, HEIGHT, true},
        .inputs = FCM_INPUT, .present = present
    };
    ESP_ERROR_CHECK(copied && d.frame.pixels ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(bsp_display_new(NULL, &lcd, &io));
    esp_lcd_dpi_panel_event_callbacks_t events = {.on_color_trans_done = copy_done};
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(lcd, &events, NULL));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd, true));
    ESP_ERROR_CHECK(bsp_display_backlight_on());
    const bsp_display_cfg_t cfg = {0};
    if (bsp_touch_new(&cfg, &sensor) != ESP_OK) {
        sensor = NULL;
        ESP_LOGW("FCM", "Touch unavailable");
    }
    FcmDraw local = fcm_display_local(&d);
    const char *waiting = d.inputs == FCM_DISPLAY_REMOTE ? "Waiting for SPI" :
                          d.inputs == FCM_DISPLAY_CAPTURE ? "Waiting for DVP" : "Waiting for DVP + SPI";
    fcm_draw_text(local, 40, 48, 4, 0xffff, waiting);
    fcm_draw_present(local);
    if (d.inputs & FCM_DISPLAY_REMOTE) start_spi();
    if (d.inputs & FCM_DISPLAY_CAPTURE) start_capture();
    bool sync = false;
    P4Batch batch = {0};
    for (;;) {
        if (d.inputs & FCM_DISPLAY_CAPTURE) {
            Capture frame;
            if (!xQueueReceive(completed, &frame, pdMS_TO_TICKS(1000))) {
                ESP_LOGW("FCM", "No DVP frames");
                pcnt_unit_clear_count(pixel_counter);
                sync = false;
                continue;
            }
            /* The first transfer may start halfway through a frame. */
            esp_cam_ctlr_trans_t t = frame.transfer;
            bool complete = frame.active_clocks == FRAME_BYTES && t.received_size == FRAME_BYTES;
            if (sync && !complete)
                ESP_LOGW("FCM", "DVP: %d active clocks, expected %d", frame.active_clocks, FRAME_BYTES);
            bool ok = sync && complete &&
                      fcm_display_capture(&d, t.buffer, t.received_size, VIDEO_W, VIDEO_H, VIDEO_W);
            sync = true;
            xQueueSend(available, &t, 0);
            if (!ok) continue;
        }
        if (d.inputs & FCM_DISPLAY_REMOTE) {
            commands(&d, &batch);  /* Keep the base stable through the next PRESENT. */
        } else {
            read_touch();
            if (touch.pressed) capture_label(local);
            fcm_draw_present(local);
        }
    }
}
