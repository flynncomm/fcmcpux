/* Isolated Bash smoke driver shared with the focused regression tests. */
#include "console_check.h"
#include "window.h"
#include <rlgl.h>
#include <errno.h>
#include <libproc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Sample only our test process and its own child. Confirm the foreground
 * process group and controlling device against the kernel's PTY name. */
bool check_owner(const Session *s)
{
    pid_t children[8] = {0};
    if (proc_listchildpids(getpid(), children, sizeof(children)) < 0 ||
        children[0] != s->pid || children[1]) return false;
    if (!s->pid) return s->master == -1;
    struct proc_bsdinfo info = {0};
    struct stat st;
    char name[128];
    if (proc_pidinfo(s->pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info) ||
        ioctl(s->master, TIOCPTYGNAME, name) || stat(name, &st)) return false;
    return info.pbi_ppid == (uint32_t)getpid() && info.pbi_pid == (uint32_t)s->pid &&
           info.pbi_pgid == (uint32_t)s->pid && info.e_tpgid == info.pbi_pgid &&
           (info.pbi_flags & PROC_FLAG_CTTY) && info.e_tdev == (uint32_t)st.st_rdev;
}

/* Closing the master can itself cause SIGHUP. Observe any pending exit
 * without consuming it, and sample the actual window and PTY before close.
 * Never infer an earlier child exit from the eventual shutdown status. */
void smoke_stop(GLFWwindow *window, const Console *c, const Smoke *test,
                const char *reason, double start, double last_read)
{
    const Session *s = &c->session;
    double now = GetTime();
    siginfo_t info = {0};
    int error = 0;
    if (s->pid > 0 && !s->reaped) {
        int r;
        do r = waitid(P_PID, (id_t)s->pid, &info, WEXITED | WNOHANG | WNOWAIT);
        while (r < 0 && errno == EINTR);
        if (r < 0) error = errno;
    }
    const char *child = !s->pid ? "none" : s->reaped ? "reaped" : error ? "unknown" :
                        info.si_pid ? "exit-pending" : "no-exit-observed";
    struct winsize size = {0};
    int sized = s->master >= 0 && !ioctl(s->master, TIOCGWINSZ, &size);
    int owner = s->pid && !s->reaped ? check_owner(s) : -1;
    fprintf(stderr, "Smoke stop before cleanup: %s; stage=%d elapsed=%.6f last_read_age=%.6f "
            "verified=%d observations=%d visible=%d focused=%d exposed=%d closing=%d\n",
            reason, test->stage, now-start, now-last_read, test->verified, test->observations,
            window && visible(window), window && glfwGetWindowAttrib(window, GLFW_FOCUSED),
            window_exposed(window), WindowShouldClose() || (window && glfwWindowShouldClose(window)));
    fprintf(stderr, "Child before cleanup: pid=%d state=%s wait_error=%d si_code=%d si_status=%d "
            "raw_status=%d master=%d owner=%d sized=%d pty=%ux%u grid=%dx%d pending=%zu "
            "received=%llu sent=%llu\n", s->pid, child, error, info.si_code, info.si_status,
            s->reaped ? s->status : -1, s->master, owner, sized, (unsigned)size.ws_col,
            (unsigned)size.ws_row, c->cols, c->rows, s->pending,
            (unsigned long long)s->received, (unsigned long long)s->sent);
}

bool matches(const FcmTermView *v, int row, const char *text)
{
    if (row < 0 || row >= v->rows) return false;
    for (int x = 0; text[x]; ++x)
        if (x >= v->columns || v->cells[row * v->columns + x].chars[0] != (unsigned char)text[x])
            return false;
    return true;
}

bool contains(const FcmTermView *v, const char *text)
{
    for (int y = 0; y < v->rows; ++y)
        if (matches(v, y, text)) return true;
    return false;
}

void send_line(Console *c, const char *text)
{
    for (; *text; ++text) fcm_terminal_type(c->term, (unsigned char)*text, 0);
    special(c, GLFW_KEY_ENTER, 0);
}

/* Check every numbered line before allowing the next batch to displace
 * it from scrollback. This is a correctness test, not a throughput trial. */
static void send_batch(Console *c, int verified)
{
    char command[192];
    snprintf(command, sizeof(command),
             "for ((i=%d;i<=%d;++i)); do printf '\\033[36m%%05d\\033[0m\\n' \"$i\"; "
             "done; printf 'END:%%05d\\n' \"$i\"", verified + 1, verified + 1000);
    send_line(c, command);
}

static bool verify_batch(Console *c, int verified)
{
    int remaining = 1000;
    while (remaining) {
        int n = remaining < c->rows ? remaining : c->rows;
        int offset = remaining + 2 - c->rows;
        const FcmTermView *v = fcm_terminal_view(c->term, true);
        if (!v) return false;
        fcm_terminal_scroll(c->term, (offset > 0 ? offset : 0) - v->offset);
        v = fcm_terminal_view(c->term, true);
        if (!v) return false;
        for (int i = 0; i < n; ++i) {
            int row = i + (offset < 0 ? -offset : 0);
            char text[16];
            snprintf(text, sizeof(text), "%05d", verified + 1001 - remaining + i);
            if (!matches(v, row, text) || v->cells[row * c->cols].fg != 0x7f8a8b) {
                fprintf(stderr, "Unexpected line or color at %s, offset %d row %d\n",
                        text, v->offset, row);
                return false;
            }
        }
        remaining -= n;
    }
    fcm_terminal_scroll(c->term, -1500);
    return true;
}

/* Synthetic input only, with no login scripts, user key events or history.
 * Both probes execute in the original interactive Bash using builtins. */
bool exercise(Console *c, Smoke *test, const FcmTermView *v, FcmSurface *surface,
                     int key, int painted)
{
    Session *s = &c->session;
    if (s->pid != test->pid || s->master != test->master) {
        fputs("Original shell PID or PTY changed\n", stderr);
        return false;
    }
    if (test->stage != PROMPT && test->stage != EXITING) {
        if (!check_owner(s)) {
            fputs("Cannot verify sole child, foreground group and controlling PTY\n", stderr);
            return false;
        }
        ++test->observations;
    }
    struct winsize size;
    if (ioctl(s->master, TIOCGWINSZ, &size)) { perror("TIOCGWINSZ"); return false; }
    if (size.ws_col != c->cols || size.ws_row != c->rows) {
        fputs("PTY dimensions differ from the terminal grid\n", stderr);
        return false;
    }
    switch (test->stage) {
    case PROMPT:
        if (!contains(v, "fc>")) break;
        if (session_start(s, c->cols, c->rows, true)) return false;
        send_line(c, "[[ -t 0 && -t 1 && -t 2 ]] && printf 'TTY:%d:%sx%s\\n' $$ \"$COLUMNS\" \"$LINES\"");
        test->stage = TTY;
        break;
    case TTY:
        if (!contains(v, TextFormat("TTY:%d:%dx%d", s->pid, c->cols, c->rows))) break;
        printf("Bash pid=%d confirmed tty stdin/out/err and grid=%dx%d\n", s->pid, c->cols, c->rows);
        if (!test->close) SetWindowSize(test->wide ? 1856 : 1080, test->wide ? 1130 : 720);
        test->stage = RESIZING;
        break;
    case RESIZING:
        if (c->cols == test->initial_cols) break;
        if (test->wide && (c->cols != 145 || c->rows != 33)) return false;
        send_line(c, "printf 'RESIZED:%d:%sx%s\\n' $$ \"$COLUMNS\" \"$LINES\"");
        test->stage = CONFIRM_SIZE;
        break;
    case CONFIRM_SIZE:
        if (!contains(v, TextFormat("RESIZED:%d:%dx%d", s->pid, c->cols, c->rows))) break;
        printf("Same Bash pid=%d confirmed resized grid=%dx%d\n", s->pid, c->cols, c->rows);
        send_batch(c, 0);
        test->stage = STREAM;
        break;
    case STREAM:
        if (!matches(v, v->rows - 2, TextFormat("END:%05d", test->verified + 1001)) ||
            !matches(v, v->rows - 1, "fc>")) break;
        if (!verify_batch(c, test->verified)) return false;
        test->verified += 1000;
        printf("STREAM elapsed=%.6f verified=%d received=%llu ownership_checks=%d\n",
               GetTime(),test->verified,(unsigned long long)s->received,test->observations);
        if (test->verified < 12000) {
            send_batch(c, test->verified);
            break;
        }
        v = fcm_terminal_view(c->term, true);
        if (!v || v->history != 1500 || v->offset) return false;
        printf("Verified %d colored lines from Bash, %d retained\n", test->verified, v->history);
        send_line(c, "printf '\\033[2J\\033[H\\033[1mFCMCPUx  /  FLYNNCOMM\\033[0m\\n\\n"
                     "One visible Bash session\\nTerminal size    %s x %s\\n\\n"
                     "\\033[38;2;91;222;223mUTF-8\\033[0m   cafe\\314\\201   "
                     "\\316\\261\\316\\262\\316\\263   \\344\\270\\255\\346\\226\\207\\n"
                     "\\033[48;2;39;64;73m  True color  \\033[0m   "
                     "\\033[4mUnderline\\033[0m   \\033[7m Inverse \\033[0m\\n\\n' \"$COLUMNS\" \"$LINES\"");
        test->stage = DISPLAY;
        break;
    case DISPLAY:
        if (!matches(v, 0, "FCMCPUx") || !matches(v, 8, "fc>")) break;
        if (!(v->cells[0].style & FCM_BOLD) || v->cells[5*v->columns].fg != 0x5bdedf ||
            v->cells[6*v->columns].bg != 0x274049 || key != 'x') return false;
        on_screen(c, key);
        test->stage = INSERTED;
        break;
    case INSERTED:
        if (!matches(v, 8, "fc> x")) break;
        if (painted != 2 || key != GLFW_KEY_BACKSPACE) return false;
        on_screen(c, key);
        test->stage = ERASED;
        break;
    case ERASED:
        if (matches(v, 8, "fc> x")) break;
        if (!matches(v, 8, "fc> ") || painted != 2 || !test->partial.data) return false;
        fcm_surface_invalidate(surface);
        test->stage = REDRAW;
        break;
    case REDRAW:
        if (painted != c->cols * c->rows || !test->pixels) return false;
        printf("On-screen x and Backspace: 2 cells each; full repaint: %d cells\n", painted);
        send_line(c, "exit 0");
        test->stage = EXITING;
        break;
    case EXITING: break;
    }
    return true;
}

/* Read our own framebuffer before the swap. Only compare the terminal;
 * the live instrument readings are expected to change between frames. */
bool compare_frame(Smoke *test, FcmRect r, int columns)
{
    rlDrawRenderBatchActive();
    Image image = LoadImageFromScreen();
    if (!IsImageValid(image)) return false;
    int sx = image.width / GetScreenWidth(), sy = image.height / GetScreenHeight();
    bool ok = !test->path || test->stage != ERASED || ExportImage(image, test->path);
    int width = columns*CELL_W*sx/SCALE;
    Image crop = ImageFromImage(image, (Rectangle){r.x*sx, r.y*sy, width, r.height*sy});
    UnloadImage(image);
    if (!IsImageValid(crop)) return false;
    if (test->stage == ERASED) {
        test->partial = crop;
        return ok;
    }
    size_t n = (size_t)crop.width * crop.height;
    ok = ok && test->partial.width == crop.width && test->partial.height == crop.height &&
         crop.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 &&
         !memcmp(test->partial.data, crop.data, n * sizeof(Color));
    Color sample = GetImageColor(crop, 2*sx, 6*CELL_H*sy/SCALE + 2);
    if (sample.r != 39 || sample.g != 64 || sample.b != 73) ok = false;
    bool has_ink = false;
    for (int y = 0; y < CELL_H * sy / SCALE; ++y)
        for (int x = 0; x < CELL_W * sx / SCALE; ++x)
            if (GetImageColor(crop, x, y).g > 100) has_ink = true;
    UnloadImage(crop);
    if (ok && has_ink) test->pixels = n;
    return ok && has_ink;
}
