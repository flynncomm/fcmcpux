#define _POSIX_C_SOURCE 200809L
#include "batch.h"
#include "net.h"

static bool stream(int fd, unsigned mode, bool video)
{
    static Batch frame;
    uint8_t *source = frame.bytes + HEADER_BYTES;
    if (!video && (mode & FCM_DISPLAY_CAPTURE)) color_bars(source);
    FcmTouch touch = {WIDTH / 2, HEIGHT / 2, false};
    unsigned long frames = 0;
    for (;;) {
        if (video) {
            size_t n = fread(source, 1, VIDEO_BYTES, stdin);
            if (!n && feof(stdin)) break;
            if (n != VIDEO_BYTES) {
                fprintf(stderr, "Incomplete RGB332 frame (%zu bytes)\n", n);
                return false;
            }
        }
        if (!encode_frame(&frame, mode, touch)) return false;
        FcmTouch next;
        if (!exchange_frame(fd, frame.bytes, frame.used, &next)) {
            if (frames && (errno == ECONNRESET || errno == EPIPE)) break;
            perror("display link");
            return false;
        }
        if (!frames || touch.pressed != next.pressed)
            printf("Frame %lu: %s at %u,%u\n", frames + 1, next.pressed ? "down" : "up",
                   (unsigned)next.x, (unsigned)next.y);
        touch = next;
        ++frames;
        if (!video) {
            struct timespec pause = {.tv_nsec = 30000000};
            nanosleep(&pause, NULL);
        }
    }
    printf("%lu frames acknowledged\n", frames);
    return frames != 0;
}

int main(int argc, char **argv)
{
    unsigned mode = 0;
    const char *ip = NULL;
    bool video = false;
    if (argc >= 2) {
        if (!strcmp(argv[1], "remote")) mode = FCM_DISPLAY_REMOTE;
        if (!strcmp(argv[1], "capture")) mode = FCM_DISPLAY_CAPTURE;
        if (!strcmp(argv[1], "both")) mode = FCM_DISPLAY_REMOTE | FCM_DISPLAY_CAPTURE;
    }
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--bind") && !ip && i + 1 < argc) ip = argv[++i];
        else if (!strcmp(argv[i], "--stdin") && !video) video = true;
        else mode = 0;
    }
    if (!mode || (video && !(mode & FCM_DISPLAY_CAPTURE))) {
        fprintf(stderr, "usage: %s remote|capture|both [--bind private-ipv4] [--stdin]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    int fd = open_link(ip, DISPLAY_PORT, ip ? "Wi-Fi" : "USB");
    if (fd < 0) return 1;
    bool ok = stream(fd, mode, video);
    close(fd);
    return ok ? 0 : 1;
}
