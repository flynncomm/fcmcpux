/* Read-only Mac monitor. usb.py supplies the executable and an isolated
 * working directory. No shell, terminal input or process list on the wire. */
#include "monitor.h"
#include "net.h"
#include "session.h"

static void rgb565(uint8_t *out, uint32_t rgb)
{
    uint32_t word = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31);
    out[0] = (uint8_t)word;
    out[1] = (uint8_t)(word >> 8);
}

static bool snapshot(uint8_t *out, FcmTerminal *term)
{
    const FcmTermView *view = fcm_terminal_view(term, false);
    if (!view || view->columns != COLS || view->rows != ROWS) return false;
    memcpy(out, screen_type, HEADER_BYTES);
    out += HEADER_BYTES;
    for (int i = 0; i < COLS * ROWS; ++i, out += 8) {
        const FcmCell *c = &view->cells[i];
        uint32_t ch = c->width == 1 ? c->chars[0] : 0;
        for (int j = 0; j < 4; ++j) out[j] = (uint8_t)(ch >> (8 * j));
        rgb565(out + 4, c->fg);
        rgb565(out + 6, c->style & FCM_DEFAULT_BG ? 0x0b1822 : c->bg);
    }
    return true;
}

static bool monitor(int fd, Session *s, FcmTerminal *term)
{
    uint8_t data[MONITOR_BYTES];
    unsigned frames = 0;
    uint64_t last = 0;
    bool held = false;
    for (;;) {
        int result = session_pump(s, term);
        if (result || s->overflow) {
            fprintf(stderr, "btop stopped. Check the executable and its --config support.\n");
            return false;
        }
        /* Drain the PTY between snapshots. Bound the USB link to 5 Hz. */
        uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
        if (s->received && now - last >= 200000000) {
            FcmTouch touch;
            if (!snapshot(data, term)) return false;
            if (!exchange_frame(fd, data, sizeof data, &touch)) {
                if (frames && (errno == ECONNRESET || errno == EPIPE)) break;
                perror("monitor link");
                return false;
            }
            ++frames;
            if (held != touch.pressed) puts(touch.pressed ? "Hold" : "Resume");
            held = touch.pressed;
            last = now;
        }
        nanosleep(&(struct timespec){.tv_nsec = 20000000}, NULL);
    }
    printf("%u snapshots acknowledged\n", frames);
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 2 || access(argv[1], X_OK) || access("btop.conf", R_OK)) {
        fprintf(stderr, "Run usb.py -s SERIAL btop to prepare the isolated monitor.\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    int fd = open_link(NULL, MONITOR_PORT, "btop++");
    if (fd < 0) return 1;
    Session s = {.master = -1};
    char *args[] = {"btop", "-c", "btop.conf", "--force-utf", "--no-tty", "-u", "500", NULL};
    char *env[] = {"HOME=.", "TERM=xterm-256color", "COLORTERM=truecolor",
                   "LANG=en_US.UTF-8", "PATH=/usr/bin:/bin", NULL};
    FcmTerminal *term = fcm_terminal_create(COLS, ROWS, session_queue, &s);
    bool ok = term && session_program(&s, COLS, ROWS, argv[1], args, env);
    if (!ok) perror("starting btop");
    if (ok) ok = monitor(fd, &s, term);
    close(fd);
    if (!session_close(&s)) ok = false;
    if (term) fcm_terminal_destroy(term);
    return ok ? 0 : 1;
}
