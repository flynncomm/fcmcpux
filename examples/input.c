#include "input.h"
#include <stdlib.h>
#include <string.h>

void notice(Console *c, const char *text, bool warning)
{
    c->notice = text;
    c->warning = warning;
    c->until = GetTime() + 2.5;
}

/* Application actions always consume the event, even with no selection,
 * no clipboard, a full queue, or a feature that is currently unavailable. */
static const char *shortcut(int key, unsigned flags)
{
    if (key == GLFW_KEY_F11) return "FULLSCREEN";
    if (flags != (FCM_CTRL | FCM_SHIFT)) return NULL;
    if (key >= 'a' && key <= 'z') key -= 'a' - 'A';
    switch (key) {
    case 'C': return "COPY";
    case 'V': return "PASTE";
    case 'P': return "KB_PASSMODE";
    case 'H': return "FS_DOTFILES";
    case 'L': return "FS_LIST_VIEW";
    case 'K': return "SHORTCUTS";
    case 'F': return "FUZZY_SEARCH";
    case 'S': return "SETTINGS";
    case GLFW_KEY_F5: return "DEV_RELOAD";
    default: return NULL;
    }
}

void special(Console *c, int k, unsigned mods)
{
    if (mods == FCM_SHIFT && (k == GLFW_KEY_PAGE_UP || k == GLFW_KEY_PAGE_DOWN)) {
        c->selected = c->selecting = false;
        fcm_terminal_scroll(c->term, k == GLFW_KEY_PAGE_UP ? c->rows - 1 : 1 - c->rows);
        return;
    }
    FcmKey key;
    switch (k) {
    case GLFW_KEY_KP_ENTER: case GLFW_KEY_ENTER: key = FCM_ENTER; mods &= FCM_ALT; break;
    case GLFW_KEY_ESCAPE: key = FCM_ESCAPE; mods &= FCM_ALT; break;
    case GLFW_KEY_TAB: key = FCM_TAB; mods &= FCM_SHIFT; break;
    case GLFW_KEY_BACKSPACE:
        if (mods & FCM_CTRL) {
            fcm_terminal_type(c->term, '\b', mods & FCM_ALT);
            return;
        }
        key = FCM_BACKSPACE; mods &= FCM_ALT; break;
    case GLFW_KEY_UP: key = FCM_UP; break;
    case GLFW_KEY_DOWN: key = FCM_DOWN; break;
    case GLFW_KEY_RIGHT: key = FCM_RIGHT; break;
    case GLFW_KEY_LEFT: key = FCM_LEFT; break;
    case GLFW_KEY_HOME: key = FCM_HOME; break;
    case GLFW_KEY_END: key = FCM_END; break;
    case GLFW_KEY_INSERT: key = FCM_INSERT; break;
    case GLFW_KEY_DELETE: key = FCM_DELETE; break;
    case GLFW_KEY_PAGE_UP: key = FCM_PAGE_UP; break;
    case GLFW_KEY_PAGE_DOWN: key = FCM_PAGE_DOWN; break;
    default:
        if (k < GLFW_KEY_F1 || k > GLFW_KEY_F12) return;
        key = FCM_F1 + k - GLFW_KEY_F1;
    }
    fcm_terminal_key(c->term, key, mods);
}

static void dispatch(Console *c, int k, unsigned mods, bool screen, bool repeat, int physical)
{
    c->activity = GetTime();
    const char *action = shortcut(k, mods);
    if (action) {
        if (!screen) c->consumed[physical] = true;
        if (!repeat && c->action) c->action(c, action);
        return;
    }
    /* The text callback owns printable hardware input. In particular,
     * pressing modifiers alone should never trigger queue backpressure. */
    if (!screen && k >= 32 && k <= 126 && (!(mods & FCM_CTRL) || k == '2')) return;
    if (!session_room(&c->session, 32)) return;
    c->selected = c->selecting = false;
    /* The reference touch layout sends literal BS/DEL and SS3 arrows.
     * Hardware cursor keys instead follow the application's current mode. */
    if (screen && k == GLFW_KEY_BACKSPACE) {
        if (mods == FCM_SHIFT) fcm_terminal_key(c->term, FCM_DELETE, 0);
        else fcm_terminal_type(c->term, '\b', 0);
    } else if (screen && k >= GLFW_KEY_RIGHT && k <= GLFW_KEY_UP) {
        fcm_terminal_type(c->term, 27, 0);
        fcm_terminal_type(c->term, 'O', 0);
        fcm_terminal_type(c->term, "CDBA"[k - GLFW_KEY_RIGHT], 0);
    } else if (k >= 32 && k <= 126) {
        /* xterm on macOS leaves hardware Ctrl+2 to the OS. The reference
         * touch layout explicitly encodes that same chord as NUL. */
        fcm_terminal_type(c->term, k, mods);
    } else special(c, k, screen ? 0 : mods);
}

void on_screen(Console *c, int k)
{
    Keyboard *b = &c->keyboard;
    switch (k) {
    case GLFW_KEY_LEFT_SHIFT: b->shift = !b->shift; return;
    case GLFW_KEY_LEFT_CONTROL: b->ctrl = !b->ctrl; return;
    case GLFW_KEY_LEFT_ALT: b->alt = !b->alt; return;
    case GLFW_KEY_CAPS_LOCK: b->caps = !b->caps; return;
    }
    unsigned mods = (b->shift ? FCM_SHIFT : 0) | (b->ctrl ? FCM_CTRL : 0) | (b->alt ? FCM_ALT : 0);
    b->ctrl = b->alt = b->shift = false;
    dispatch(c, k, mods, true, false, GLFW_KEY_UNKNOWN);
}

void input_blur(Console *c)
{
    c->keyboard.ctrl = c->keyboard.shift = c->keyboard.alt = false;
    memset(c->consumed, 0, sizeof(c->consumed));
    c->selecting = false;
}

#ifdef __APPLE__
/* Check capacity once before Cocoa splits a commit into character callbacks.
 * Delivery is synchronous on the main thread; the pump cannot interleave. */
extern void fcmCocoaSetCommitCheck(GLFWwindow *w, int (*check)(GLFWwindow *, size_t));
extern int fcmCocoaIsCommitting(GLFWwindow *w);

static int accept_commit(GLFWwindow *w, size_t bytes)
{
    Console *c = glfwGetWindowUserPointer(w);
    return c && c->session.pid && !c->smoke && c->focused && session_room(&c->session, bytes);
}
#endif

void input_install(GLFWwindow *w)
{
    glfwSetKeyCallback(w, on_key);
    glfwSetCharCallback(w, on_char);
#ifdef __APPLE__
    fcmCocoaSetCommitCheck(w, accept_commit);
#endif
}

void on_key(GLFWwindow *w, int key, int scan, int action, int mods)
{
    Console *c = glfwGetWindowUserPointer(w);
    if (!c || !c->session.pid || c->smoke || !c->focused || key < 0 || key > GLFW_KEY_LAST) return;
    /* A held Copy chord stays consumed even if Shift is released before C.
     * A fresh press always starts a new action, including after focus loss. */
    if (action != GLFW_REPEAT) c->consumed[key] = false;
    if (action == GLFW_RELEASE || c->consumed[key] || (mods & GLFW_MOD_SUPER) ||
        key >= GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_CAPS_LOCK) return;
    int physical = key;
    unsigned flags = (mods & GLFW_MOD_SHIFT ? FCM_SHIFT : 0) |
                     (mods & GLFW_MOD_CONTROL ? FCM_CTRL : 0) |
                     (mods & GLFW_MOD_ALT ? FCM_ALT : 0);
    if (flags & FCM_CTRL && key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
        const char *name = glfwGetKeyName(key, scan);
        if (name && !name[1] && *name >= 'a' && *name <= 'z') key = *name - 'a' + 'A';
    }
    dispatch(c, key, flags, false, action == GLFW_REPEAT, physical);
}

void on_char(GLFWwindow *w, unsigned code)
{
    Console *c = glfwGetWindowUserPointer(w);
    if (!c || !c->session.pid || c->smoke || !c->focused) return;
    bool commit = false;
#ifdef __APPLE__
    commit = fcmCocoaIsCommitting(w);
#endif
    unsigned key = code >= 'a' && code <= 'z' ? code - 'a' + 'A' : code;
    if (!commit && (glfwGetKey(w, GLFW_KEY_LEFT_CONTROL) || glfwGetKey(w, GLFW_KEY_RIGHT_CONTROL) ||
                    glfwGetKey(w, GLFW_KEY_LEFT_SUPER) || glfwGetKey(w, GLFW_KEY_RIGHT_SUPER) ||
                    (key <= GLFW_KEY_LAST && c->consumed[key]))) return;
    size_t bytes = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    if (!session_room(&c->session, bytes)) return;
    c->activity = GetTime();
    c->selected = c->selecting = false;
    fcm_terminal_type(c->term, code, 0);
}

char *selected_text(const FcmTermView *v, int first, int last)
{
    if (first > last) { int tmp = first; first = last; last = tmp; }
    if (!v || first < 0 || last >= v->columns * v->rows) return NULL;
    if (first && !v->cells[first].width) --first;
    char *text = malloc((size_t)(last - first + 1) * (FCM_CELL_CHARS * 4 + 1) + 1);
    if (!text) return NULL;
    size_t n = 0, end = 0;
    for (int i = first; i <= last; ++i) {
        const FcmCell *p = &v->cells[i];
        if (p->width) {
            if (!p->chars[0]) text[n++] = ' ';
            for (int j = 0; j < FCM_CELL_CHARS && p->chars[j]; ++j) {
                int len;
                const char *bytes = CodepointToUTF8((int)p->chars[j], &len);
                memcpy(text + n, bytes, len);
                n += len;
                end = n;
            }
        }
        if (i < last && (i + 1) % v->columns == 0) {
            int next = (i + 1) / v->columns;
            if (!v->continuation || !v->continuation[next]) text[end++] = '\n';
            n = end;
        }
    }
    text[end] = 0;
    return text;
}

bool paste(Console *c, const char *text)
{
    if (!text || !*text) return false;
    /* Accept one line of valid UTF-8. Reject C0/C1, line separators and
     * incomplete sequences before the first bracket or byte is queued. */
    size_t n = 0;
    while (text[n]) {
        unsigned char ch = (unsigned char)text[n++];
        if (ch < 32 || ch == 127 || ch > 0xf4 || (ch >= 128 && ch < 0xc2)) return false;
        int tail = ch < 128 ? 0 : ch < 0xe0 ? 1 : ch < 0xf0 ? 2 : 3;
        if (n + (size_t)tail > sizeof(c->session.queue) - 12) return false;
        if (!tail) continue;
        unsigned cp = ch & (0x3fu >> tail);
        for (int i = 0; i < tail; ++i) {
            unsigned char next = (unsigned char)text[n++];
            if ((next & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (next & 63u);
        }
        if (cp < 0xa0 || (tail == 2 && cp < 0x800) || (tail == 3 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff ||
            cp == 0x2028 || cp == 0x2029) return false;
    }
    if (!session_room(&c->session, n + 12)) return false;
    c->selected = c->selecting = false;
    return fcm_terminal_paste(c->term, text, n);
}

void console_action(Console *c, const char *action)
{
    if (!strcmp(action, "COPY")) {
        char *text = c->selected ? selected_text(fcm_terminal_view(c->term, true), c->anchor, c->end) : NULL;
        if (!text || !*text) notice(c, "NO SELECTION", true);
        else if (!c->copy) notice(c, "UNAVAILABLE", true);
        else {
            c->copy(text);
            notice(c, "COPIED", false);
        }
        free(text);
    } else if (!strcmp(action, "PASTE")) {
        bool ok = c->clipboard && paste(c, c->clipboard());
        notice(c, ok ? "PASTED" : "PASTE REJECTED", !ok);
    } else if (!strcmp(action, "FULLSCREEN")) ToggleBorderlessWindowed();
    else if (!strcmp(action, "FS_DOTFILES")) directory_toggle(c->directory, true);
    else if (!strcmp(action, "FS_LIST_VIEW")) directory_toggle(c->directory, false);
    else if (!strcmp(action, "KB_PASSMODE")) {
        c->keyboard.private = !c->keyboard.private;
        notice(c, c->keyboard.private ? "KEY HINTS OFF" : "KEY HINTS ON", false);
    } else if (!strcmp(action, "SHORTCUTS")) notice(c, "CTRL SHIFT  C V H L P", false);
    else notice(c, "UNAVAILABLE", true);
}

FcmSpan selection(Console *c, const FcmTermView *v, FcmRect area, bool active)
{
    int cell = active ? grid_cell(v, area, GetMousePosition()) : -1;
    if (cell >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        c->anchor = cell;
        c->selecting = true;
    }
    if (c->selecting && cell >= 0) {
        c->end = cell;
        c->selected = true;
    }
    if (!active || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) c->selecting = false;
    if (!c->selected) return (FcmSpan){0};
    int a = c->anchor, b = c->end;
    if (a > b) { int tmp = a; a = b; b = tmp; }
    if (!v->cells[a].width && a) --a;
    if (v->cells[b].width == 2) ++b;
    return (FcmSpan){(size_t)a, (size_t)b + 1};
}
