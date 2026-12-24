#include "fcmcpux.h"
#include <stdbool.h>
#include <stdlib.h>

#include <clay.h>

struct FcmUi {
    Clay_Context *clay;
    FcmLayout layout;
    bool failed;
    unsigned char arena[];
};

static void on_error(Clay_ErrorData error)
{
    FcmUi *ui = error.userData;
    ui->failed = true;
}

FcmUi *fcm_create(void)
{
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(NULL);
    size_t bytes = Clay_MinMemorySize();
    FcmUi *ui = calloc(1, sizeof(*ui) + bytes + 64);
    if (ui) {
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(bytes, ui->arena);
        ui->clay = Clay_Initialize(arena, (Clay_Dimensions){0},
                                   (Clay_ErrorHandler){on_error, ui});
    }
    Clay_SetCurrentContext(previous);
    if (ui && (!ui->clay || ui->failed)) {
        free(ui);
        return NULL;
    }
    return ui;
}

void fcm_destroy(FcmUi *ui)
{
    free(ui);
}

static void panel(FcmPanel id, Clay_SizingAxis width)
{
    CLAY(CLAY_IDI("panel", id), {
        .layout.sizing = {width, CLAY_SIZING_GROW(0)}
    }) {}
}

static void arrange(int width, int height)
{
    uint16_t gap = (uint16_t)((width < height ? width : height) / 100);
    /* Once the instruments and keys reach their working size, give additional
     * space to the shell. Keep the original ratios on smaller displays. */
    int available_w = width - 4 * gap, available_h = height - 3 * gap;
    Clay_SizingAxis shell = CLAY_SIZING_PERCENT(0.65f);
    Clay_SizingAxis upper = CLAY_SIZING_PERCENT(0.603f);
    if (available_w * 0.175f > 280) shell = CLAY_SIZING_FIXED(available_w - 560);
    if (available_h * 0.397f > 333) upper = CLAY_SIZING_FIXED(available_h - 333);
    Clay_SetLayoutDimensions((Clay_Dimensions){width, height});
    Clay_BeginLayout();
    CLAY(CLAY_ID("console"), {
        .layout = {
            .sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)},
            .padding = CLAY_PADDING_ALL(gap), .childGap = gap,
            .layoutDirection = CLAY_TOP_TO_BOTTOM
        }
    }) {
        CLAY(CLAY_ID("upper"), {
            .layout = {.sizing = {CLAY_SIZING_GROW(0), upper},
                       .childGap = gap}
        }) {
            panel(FCM_SYSTEM, CLAY_SIZING_GROW(0));
            panel(FCM_TERMINAL, shell);
            panel(FCM_NETWORK, CLAY_SIZING_GROW(0));
        }
        CLAY(CLAY_ID("lower"), {
            .layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)},
                       .childGap = gap}
        }) {
            panel(FCM_FILES, CLAY_SIZING_GROW(0));
            panel(FCM_KEYBOARD, CLAY_SIZING_PERCENT(0.555f));
        }
    }
    Clay_EndLayout(0);
}

const FcmLayout *fcm_layout(FcmUi *ui, int width, int height)
{
    if (!ui || width < 320 || height < 200 || width > 32768 || height > 32768)
        return NULL;
    if (ui->layout.width == width && ui->layout.height == height)
        return &ui->layout;

    FcmLayout next = {.width = width, .height = height};
    Clay_Context *previous = Clay_GetCurrentContext();
    Clay_SetCurrentContext(ui->clay);
    ui->failed = false;
    arrange(width, height);
    for (int i = 0; i < FCM_PANEL_COUNT; ++i) {
        Clay_ElementData data = Clay_GetElementData(CLAY_IDI("panel", i));
        if (!data.found) {
            ui->failed = true;
            break;
        }
        Clay_BoundingBox b = data.boundingBox;
        /* Snap both edges once. Drawing and picking share these exact pixels. */
        int x = (int)(b.x + 0.5f), y = (int)(b.y + 0.5f);
        next.panels[i] = (FcmRect){x, y, (int)(b.x + b.width + 0.5f) - x,
                                        (int)(b.y + b.height + 0.5f) - y};
    }
    Clay_SetCurrentContext(previous);
    if (ui->failed) return NULL;
    ui->layout = next;
    return &ui->layout;
}

FcmPanel fcm_panel_at(const FcmLayout *layout, int x, int y)
{
    if (!layout || x < 0 || y < 0 || x >= layout->width || y >= layout->height)
        return FCM_NONE;
    for (int i = 0; i < FCM_PANEL_COUNT; ++i) {
        FcmRect r = layout->panels[i];
        if (x >= r.x && x < (int64_t)r.x + r.width && y >= r.y && y < (int64_t)r.y + r.height)
            return (FcmPanel)i;
    }
    return FCM_NONE;
}
