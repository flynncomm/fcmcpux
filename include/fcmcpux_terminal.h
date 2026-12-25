#ifndef FCMCPUX_TERMINAL_H
#define FCMCPUX_TERMINAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Optional single-threaded VT model. No window, file descriptors or processes.
 * The callback must copy outgoing bytes (including replies) before returning.
 * Do not re-enter the model from the callback. */
typedef struct FcmTerminal FcmTerminal;
typedef void (*FcmWrite)(const char *bytes, size_t count, void *user);

/* The Tron renderer uses half opacity for dim. SGR 5 is preserved as
 * metadata; the reference WebGL profile only animates the cursor. */
enum { FCM_BOLD = 1, FCM_ITALIC = 2, FCM_STRIKE = 4, FCM_DIM = 8, FCM_BLINK = 16,
       FCM_DEFAULT_BG = 32 };
enum { FCM_CURSOR_OFF, FCM_CURSOR_BLOCK, FCM_CURSOR_LINE, FCM_CURSOR_BAR };
enum { FCM_SHIFT = 1, FCM_ALT = 2, FCM_CTRL = 4 };
enum { FCM_CELL_CHARS = 8, FCM_MAX_COLS = 2048, FCM_MAX_ROWS = 1024 };
typedef enum {
    FCM_ENTER, FCM_TAB, FCM_BACKSPACE, FCM_ESCAPE,
    FCM_UP, FCM_DOWN, FCM_LEFT, FCM_RIGHT, FCM_INSERT, FCM_DELETE,
    FCM_HOME, FCM_END, FCM_PAGE_UP, FCM_PAGE_DOWN,
    FCM_F1, FCM_F2, FCM_F3, FCM_F4, FCM_F5, FCM_F6,
    FCM_F7, FCM_F8, FCM_F9, FCM_F10, FCM_F11, FCM_F12
} FcmKey;

/* Resolved RGB (0xRRGGBB). FCM_DEFAULT_BG in style marks the terminal's
 * default background after inverse video, even on blank or concealed cells.
 * An explicit color with the same RGB remains distinct.
 * A wide glyph is repeated in its second cell
 * with width 0, allowing either half to be redrawn independently. At most
 * eight scalars per glyph; excess combining marks replace the last with U+FFFD. */
typedef struct {
    uint32_t chars[FCM_CELL_CHARS], fg, bg;
    uint8_t width, style, underline, cursor;
} FcmCell;

typedef struct {
    int columns, rows, history, offset;
    bool alternate;
    const FcmCell *cells;
    const uint32_t *ids;
    /* Cell occupied even during blink-off; both -1 when hidden or scrolled. */
    int cursor_row, cursor_col;
    /* One flag per visible row. True joins this row to its soft-wrapped
     * predecessor when copying. Row zero may continue offscreen text. */
    const bool *continuation;
} FcmTermView;

FcmTerminal *fcm_terminal_create(int columns, int rows, FcmWrite write, void *user);
void fcm_terminal_destroy(FcmTerminal *term);
/* Invalid dimensions and failure to allocate a replacement view leave the
 * model usable. An allocation failure during an engine operation or history
 * push is fatal: no further bytes are emitted. Destroy the failed model. */
bool fcm_terminal_failed(const FcmTerminal *term);
bool fcm_terminal_resize(FcmTerminal *term, int columns, int rows);
bool fcm_terminal_feed(FcmTerminal *term, const char *bytes, size_t count);
void fcm_terminal_type(FcmTerminal *term, uint32_t codepoint, unsigned mods);
void fcm_terminal_key(FcmTerminal *term, FcmKey key, unsigned mods);
/* Trusted, caller-validated UTF-8. Reserve count + 12 bytes in the sink
 * before calling; the engine adds bracketed paste markers when enabled. */
bool fcm_terminal_paste(FcmTerminal *term, const char *bytes, size_t count);
void fcm_terminal_focus(FcmTerminal *term, bool focused);
/* Positive lines scroll toward earlier output, negative toward the prompt. */
void fcm_terminal_scroll(FcmTerminal *term, int lines);

/* Borrowed until the next call on this terminal. Supply the IDs to a single
 * FcmSurface after each view; recreate the surface on a change of dimensions.
 * Returns NULL on error. blink_on controls the phase of a blinking cursor. */
const FcmTermView *fcm_terminal_view(FcmTerminal *term, bool blink_on);

#ifdef __cplusplus
}
#endif

#endif
