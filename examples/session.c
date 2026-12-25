#include "session.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <util.h>

extern char **environ;

/* Borrow unmodified strings through forkpty; the caller owns the vector.
 * Login setup must not change the window process's environment. */
static char **shell_environment(void)
{
    static const char *const remove[] = {"TERM=", "COLORTERM=", "TERM_PROGRAM=",
        "TERM_PROGRAM_VERSION=", "LINES=", "COLUMNS=", "MAKEFLAGS="};
    size_t n = 0;
    while (environ[n]) ++n;
    char **copy = calloc(n + 4, sizeof(*copy));
    if (!copy) return NULL;
    size_t used = 0;
    for (size_t i = 0; i < n; ++i) {
        bool keep = true;
        for (size_t j = 0; j < sizeof(remove)/sizeof(*remove); ++j)
            if (!strncmp(environ[i], remove[j], strlen(remove[j]))) keep = false;
        if (keep) copy[used++] = environ[i];
    }
    copy[used++] = "TERM=xterm-256color";
    copy[used++] = "COLORTERM=truecolor";
    copy[used++] = "TERM_PROGRAM=FCMCPUx";
    return copy;
}

bool session_start(Session *s, int columns, int rows, bool smoke)
{
    char *live[] = {"bash", "--login", "-i", NULL};
    char *test[] = {"bash", "--noprofile", "--norc", "-i", NULL};
    char *isolated[] = {"TERM=xterm-256color", "COLORTERM=truecolor", "TERM_PROGRAM=FCMCPUx",
        "PATH=/usr/bin:/bin", "LANG=en_US.UTF-8", "HOME=/var/empty", "INPUTRC=/dev/null",
        "PS1=fc> ", "HISTFILE=/dev/null", "HISTSIZE=0", "BASH_SILENCE_DEPRECATION_WARNING=1", NULL};
    char **env = smoke ? isolated : shell_environment();
    if (!env) return false;
    bool ok = session_program(s, columns, rows, "/bin/bash", smoke ? test : live, env);
    int error = errno;
    if (!smoke) free(env);
    errno = error;
    return ok;
}

bool session_program(Session *s, int columns, int rows, const char *path,
                     char *const argv[], char *const env[])
{
    if (s->pid || s->master >= 0) { errno = EBUSY; return false; }
    if (!path || !argv || !argv[0] || !env ||
        columns < 2 || columns > FCM_MAX_COLS || rows < 2 || rows > FCM_MAX_ROWS) {
        errno = EINVAL;
        return false;
    }
    struct sigaction owner;
    if (sigaction(SIGCHLD, NULL, &owner)) return false;
    if (owner.sa_handler == SIG_IGN || (owner.sa_flags & SA_NOCLDWAIT)) {
        errno = ECHILD;
        return false;
    }
    int maxfd = getdtablesize();
    if (maxfd < 3) return false;
    struct winsize size = {.ws_col = (unsigned short)columns, .ws_row = (unsigned short)rows};
    struct sigaction action = {.sa_handler = SIG_DFL};
    sigemptyset(&action.sa_mask);
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, &size);
    if (!pid) {
        /* Only async-signal-safe calls between fork and exec. */
        for (int i = 3; i < maxfd; ++i) close(i);
        sigprocmask(SIG_SETMASK, &action.sa_mask, NULL);
        const int reset[] = {SIGCHLD, SIGHUP, SIGINT, SIGQUIT, SIGPIPE, SIGTERM, SIGTSTP, SIGTTIN, SIGTTOU};
        for (size_t i = 0; i < sizeof(reset)/sizeof(*reset); ++i)
            sigaction(reset[i], &action, NULL);
        execve(path, argv, env);
        _exit(127);
    }
    int error = errno;
    if (pid < 0) { errno = error; return false; }
    s->pid = pid;
    s->master = fd;
    int flags = fcntl(fd, F_GETFL);
    if (flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0 &&
        fcntl(fd, F_SETFD, FD_CLOEXEC) == 0) return true;
    error = errno;
    session_close(s);
    errno = error;
    return false;
}

bool session_resize(Session *s, int columns, int rows)
{
    if (columns < 2 || columns > FCM_MAX_COLS || rows < 2 || rows > FCM_MAX_ROWS) {
        errno = EINVAL;
        return false;
    }
    struct winsize size = {.ws_col = (unsigned short)columns, .ws_row = (unsigned short)rows};
    return ioctl(s->master, TIOCSWINSZ, &size) == 0;
}

bool session_room(Session *s, size_t bytes)
{
    if (bytes <= sizeof(s->queue) - s->pending) return true;
    s->overflow = true;
    return false;
}

void session_queue(const char *bytes, size_t count, void *user)
{
    Session *s = user;
    if (!session_room(s, count)) return;
    if (count && s->pending) s->joined = true;
    memcpy(s->queue + s->pending, bytes, count);
    s->pending += count;
}

static bool flush(Session *s)
{
    if (!s->pending) return true;
    ssize_t n = write(s->master, s->queue, s->pending);
    if (n < 0) return errno == EAGAIN || errno == EINTR || errno == EIO;
    if (n) s->joined = false;
    s->sent += n;
    s->pending -= n;
    memmove(s->queue, s->queue + n, s->pending);
    memset(s->queue + s->pending, 0, n);
    return true;
}

/* Retry interrupted shutdown syscalls only within the current time budget.
 * An interrupted frame poll can simply defer to the next frame. */
static bool retry_before(uint64_t deadline)
{
    if (errno != EINTR) return false;
    if (clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) < deadline) return true;
    errno = ETIMEDOUT;
    return false;
}

static int reap(Session *s, uint64_t deadline)
{
    if (s->reaped) return 1;
    pid_t r;
    do r = waitpid(s->pid, &s->status, WNOHANG); while (r < 0 && deadline && retry_before(deadline));
    if (r < 0 && !deadline && errno == EINTR) return 0;
    if (r < 0) return -1;
    if (!r) return 0;
    s->reaped = true;
    return 1;
}

/* A foreground job can respond to joined input in separate writes. Give
 * the second chunk only the unused fraction of the first poll's timeout.
 * poll has millisecond granularity; pselect takes a submillisecond timeout. */
static bool next_chunk(int fd, uint64_t deadline)
{
    uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (now >= deadline || fd < 0 || fd >= FD_SETSIZE) return false;
    struct timespec left = {.tv_nsec = (long)(deadline - now)};
    fd_set reads;
    FD_ZERO(&reads);
    FD_SET(fd, &reads);
    return pselect(fd + 1, &reads, NULL, NULL, &left, NULL) > 0;
}

int session_pump(Session *s, FcmTerminal *term)
{
    size_t input = s->pending;
    bool joined = s->joined;
    uint64_t deadline = 0;
    if (!flush(s)) return -1;
    /* No wait on idle frames, bulk sends, backpressure or interrupted writes. */
    if (input && input <= 8 && !s->pending) {
        struct pollfd fd = {.fd = s->master, .events = POLLIN};
        if (joined) deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) + 1000000;
        if (poll(&fd, 1, 1) <= 0 || !(fd.revents & POLLIN)) deadline = 0;
    }
    /* Bound work per frame even when a foreground job never stops writing. */
    char bytes[16384];
    const size_t limit = 256 * 1024;
    size_t budget = limit;
    while (budget) {
        ssize_t n = read(s->master, bytes, budget < sizeof(bytes) ? budget : sizeof(bytes));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN && deadline && budget < limit && !s->pending) {
            if (!next_chunk(s->master, deadline)) break;
            deadline = 0;
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EIO) return -1;
        if (n <= 0) break;
        if (!fcm_terminal_feed(term, bytes, n)) {
            errno = fcm_terminal_failed(term) ? ENOMEM : EILSEQ;
            return -1;
        }
        s->received += n;
        budget -= n;
    }
    if (!flush(s)) return -1;
    return budget ? reap(s, 0) : 0;
}

/* Recheck the condition at the deadline, even after a signal interrupts the
 * last sleep. A stream of EINTRs must not consume the child's grace period. */
static bool pause_before(uint64_t deadline)
{
    uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (now >= deadline) return false;
    uint64_t left = deadline - now;
    nanosleep(&(struct timespec){.tv_nsec = (long)(left < 10000000 ? left : 10000000)}, NULL);
    return true;
}

static pid_t foreground_group(int fd, uint64_t deadline)
{
    pid_t group = 0;
    int result;
    do result = ioctl(fd, TIOCGPGRP, &group); while (result < 0 && retry_before(deadline));
    return result == 0 ? group : 0;
}

/* Keep the master open so Bash can reap its job and reclaim the terminal.
 * Darwin's TIOCSIG takes the signal number by value and targets the current
 * foreground group on this PTY. Never signal a cached numeric group ID. */
static void close_foreground(const Session *s)
{
    uint64_t deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) + 250000000;
    pid_t group = foreground_group(s->master, deadline);
    if (group <= 1 || group == s->pid) return;
    const int signals[] = {SIGHUP, SIGKILL};
    for (int stage = 0; stage < 2; ++stage) {
        if (stage) deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) + 250000000;
        int result;
        do result = ioctl(s->master, TIOCSIG, (unsigned long)signals[stage]);
        while (result < 0 && retry_before(deadline) && foreground_group(s->master, deadline) == group);
        if (result < 0) return;
        do {
            if (foreground_group(s->master, deadline) != group) return;
        } while (pause_before(deadline));
    }
}

bool session_close(Session *s)
{
    memset(s->queue, 0, sizeof(s->queue));
    s->pending = 0;
    s->joined = false;
    int done = s->pid > 0 ? reap(s, clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) + 10000000) : 1;
    int error = done < 0 ? errno : 0;
    if (s->master >= 0) {
        if (!done) close_foreground(s);
        close(s->master);
        s->master = -1;
    }
    if (done < 0) { errno = error; return false; }
    if (done) return true;
    /* The child PID cannot be reused while we still own its wait status. */
    const int signals[] = {SIGHUP, SIGKILL};
    for (int stage = 0; stage < 2; ++stage) {
        uint64_t deadline = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) + 500000000;
        int result;
        do result = kill(s->pid, signals[stage]); while (result < 0 && retry_before(deadline));
        /* Even a failed signal can race an exit triggered by closing the PTY. */
        error = result < 0 && errno != ESRCH ? errno : ETIMEDOUT;
        do {
            done = reap(s, deadline);
            if (done) return done > 0;
        } while (pause_before(deadline));
    }
    errno = error;
    return false;
}
