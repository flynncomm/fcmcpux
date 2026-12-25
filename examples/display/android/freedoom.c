/* Platform adapter for a separate, opt-in doomgeneric host. No game data. */
#define _POSIX_C_SOURCE 200809L
#include "game.h"
#include "net.h"
#include <doomgeneric.h>
#include <doomkeys.h>
#include <d_event.h>
#include <i_video.h>
#include <m_argv.h>
#include <z_zone.h>

_Static_assert(DOOMGENERIC_RESX == GAME_W && DOOMGENERIC_RESY == GAME_H, "engine framebuffer");
static int fd;
static unsigned desired, active;
static unsigned long frames;
static bool test;

void DG_Init(void) {}
void DG_SetWindowTitle(const char *title) { (void)title; }

uint32_t DG_GetTicksMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000);
}

void DG_SleepMs(uint32_t ms)
{
    struct timespec left = {.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000};
    while (nanosleep(&left, &left) && errno == EINTR) {}
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    static const unsigned char keys[GAME_KEYS] = {
        KEY_UPARROW, KEY_LEFTARROW, KEY_RIGHTARROW, KEY_DOWNARROW,
        KEY_ESCAPE, KEY_ENTER, KEY_USE, KEY_FIRE
    };
    /* Emit releases first when one gesture replaces another. */
    unsigned changed = active & ~desired;
    if (!changed) changed = desired & ~active;
    for (unsigned i = 0; i < GAME_KEYS; ++i) {
        unsigned bit = 1u << i;
        if (changed & bit) {
            *key = keys[i];
            *pressed = (desired & bit) != 0;
            active ^= bit;
            return 1;
        }
    }
    return 0;
}

void DG_DrawFrame(void)
{
    static Batch frame;
    FcmTouch touch;
    if (!game_frame(&frame, DG_ScreenBuffer, desired, test)) exit(1);
    if (!exchange_frame(fd, frame.bytes, frame.used, &touch)) {
        if (frames && (errno == ECONNRESET || errno == EPIPE)) {
            printf("%lu frames acknowledged\n", frames);
            exit(0);
        }
        perror("game link");
        exit(1);
    }
    ++frames;
    desired = game_controls(touch);
}

/* Exercise the real palette, display callback and event queue without
 * loading an IWAD. Feed our own color bars into the engine's indexed buffer. */
static void pattern(char **argv)
{
    static pixel_t screen[GAME_W * GAME_H];
    uint8_t palette[256 * 3], bars[VIDEO_BYTES];
    myargc = 1;
    myargv = argv;
    DG_ScreenBuffer = screen;
    Z_Init();
    I_InitGraphics();
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (uint8_t)((i >> 5) * 255 / 7);
        palette[i * 3 + 1] = (uint8_t)(((i >> 2) & 7) * 255 / 7);
        palette[i * 3 + 2] = (uint8_t)((i & 3) * 85);
    }
    I_SetPalette(palette);
    color_bars(bars);
    for (int y = 0; y < GAME_H; ++y)
        for (int x = 0; x < GAME_W; ++x)
            I_VideoBuffer[y * GAME_W + x] = bars[y * VIDEO_H / GAME_H * VIDEO_W + x * VIDEO_W / GAME_W];
    for (;;) {
        I_FinishUpdate();
        I_StartTic();
        event_t *event;
        while ((event = D_PopEvent()) != NULL)
            printf("Key %02x %s\n", (unsigned)event->data1, event->type == ev_keydown ? "down" : "up");
        DG_SleepMs(28);
    }
}

int main(int argc, char **argv)
{
    test = argc == 2 && !strcmp(argv[1], "--test-pattern");
    if (argc != 2 || (!test && (argv[1][0] != '/' || access(argv[1], R_OK)))) {
        fprintf(stderr, "Use usb.py -s SERIAL freedoom --iwad PATH or --test-pattern\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    fd = open_link(NULL, GAME_PORT, "Freedoom");
    if (fd < 0) return 1;
    if (test) pattern(argv);
    /* Start immediately on the first map. Config and saves live only for
     * this session. There is no sound backend in the USB host. */
    char *args[] = {argv[0], "-iwad", argv[1], "-nosound", "-skill", "2", NULL};
    doomgeneric_Create(6, args);
    for (;;) doomgeneric_Tick();
}
