#ifndef FCM_SESSION_H
#define FCM_SESSION_H

#include "fcmcpux_terminal.h"
#include <sys/types.h>

/* Owned by one host example. Never share its descriptor or
 * replace the process on resize. Initialize with .master = -1. The owner
 * alone must reap this child: no concurrent wait or SIGCHLD reaper. */
typedef struct {
    pid_t pid;
    int master, status;
    bool reaped, overflow; /* Nonfatal; front end must acknowledge rejected input. */
    bool joined; /* Multiple nonempty queue calls since the last write. */
    char queue[65536];
    size_t pending;
    uint64_t received, sent;
} Session;

bool session_start(Session *s, int columns, int rows, bool smoke);
/* Direct PTY client. The caller supplies the executable, arguments and
 * environment; the example never searches PATH or interprets a command. */
bool session_program(Session *s, int columns, int rows, const char *path,
                     char *const argv[], char *const env[]);
bool session_resize(Session *s, int columns, int rows);
/* Reserve a complete input action, including any mode-dependent prefixes. */
bool session_room(Session *s, size_t bytes);
void session_queue(const char *bytes, size_t count, void *user);
/* Returns 0 while running, 1 once reaped, -1 on failure. A completed
 * 1..8 byte write allows a 1 ms readiness budget. Joined input may use
 * the remaining time for one more chunk after the first read. */
int session_pump(Session *s, FcmTerminal *term);
/* Hang up any separate foreground job, then close the PTY and reap the
 * owned shell. A failed wait leaves shutdown retryable. */
bool session_close(Session *s);

#endif
