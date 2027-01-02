# Your FCMCPUx console

Start in the generated project or unpacked `fcmcpux-starter/` directory,
beside `main.c` and the managed `fcmcpux/` folder. If you're reading
`tools/starter/` in the [framework checkout](https://github.com/flynncomm/fcmcpux),
run `make -j4 new APP=../my-console` from the checkout root and then
`cd ../my-console`. Choose a new directory for `APP`.

Use a Mac with Xcode Command Line Tools. Compare `uname -m` and
`sw_vers -productVersion` with `architectures` and `minimum_macos` in
`fcmcpux/manifest.json`. Once generated or unpacked, the project builds
offline.

```sh
make verify   # Check the files listed in fcmcpux/SHA256SUMS
make check    # Verify the SDK, compile, and test without a display
make run      # Open a local scratch pad. Type ASCII; Esc exits.
make bundle   # Build and verify build/Console.app for local use
```

`make check` should print `PASS: FCMCPUx layout and terminal, no window or shell`.
If `make verify` reports a missing or changed file, save your edits and
restore the complete SDK from a trusted copy before rebuilding.

## Edit the scratch pad

Start in `main.c`. Change `hello` for your first edit. Replace the sample
readouts in `panels()` with your own data. `frame()` handles input and
draws the window. `paint()` fills changed cells. No text goes to a shell.
`make smoke` draws one frame on a desktop.

The sample feeds printable ASCII directly to the model so each key appears
immediately. Its `discard()` callback ignores outgoing bytes. If you connect
a program, feed its output to the model and send keyboard input and replies
back to the program. Let the program or its terminal driver handle echo.

## Try the terminal without a window

In a generated or unpacked starter, save this as `terminal-demo.c` beside
`main.c`. It displays `OK` in the model, asks for the cursor position
and types `x`. The callback collects the reply and the keystroke in order.

```c
#include <fcmcpux_terminal.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char bytes[32];
    size_t used;
    bool overflow;
} Output;

static void collect(const char *bytes, size_t count, void *user)
{
    Output *out = user;
    if (out->overflow || count > sizeof out->bytes - out->used) {
        out->overflow = true;
        return;
    }
    memcpy(out->bytes + out->used, bytes, count);
    out->used += count;
}

int main(void)
{
    Output out = {0};
    FcmTerminal *t = fcm_terminal_create(80, 24, collect, &out);
    if (!t) return 1;

    const char input[] = "OK\033[6n";
    bool ok = fcm_terminal_feed(t, input, sizeof input - 1);
    if (ok) fcm_terminal_type(t, 'x', 0);
    const FcmTermView *v = fcm_terminal_view(t, true);
    const char expected[] = "\033[1;3Rx";
    ok = ok && v && v->cells[0].chars[0] == 'O' && v->cells[1].chars[0] == 'K'
         && v->cursor_row == 0 && v->cursor_col == 2 && !out.overflow
         && out.used == sizeof expected - 1 && !memcmp(out.bytes, expected, out.used);
    fcm_terminal_destroy(t);
    if (ok) puts("OK: cursor at (0, 2), reply and key received");
    return ok ? 0 : 1;
}
```

```sh
make verify
mkdir -p build
cc -std=c11 -Ifcmcpux/include terminal-demo.c fcmcpux/lib/libfcmcpux.a -o build/terminal-demo
./build/terminal-demo
```

Expect `OK: cursor at (0, 2), reply and key received`. The view counts
from zero. The terminal reply `ESC [ 1 ; 3 R` counts from one. The `x`
goes to the callback and leaves the cursor in place.

For a real connection, queue bytes by length, including any zero bytes.
Copy them before returning from the callback and never re-enter the model
there. Use `fcm_terminal_key` for special keys. Validate paste text and
reserve its byte count plus 12 bytes for possible bracketed paste markers.

Read the view before the next model call. Index cells by `row * columns + column`.
For text, skip width-zero tails of wide glyphs and read up to `FCM_CELL_CHARS`
scalars per cell, stopping at zero. The painter in `main.c` handles only the
first scalar. See `fcmcpux/include/fcmcpux_terminal.h` for the full contract.

## Bundle and upgrade

**SDK 0.5.0:** clean and recompile all stage users, including the host and
app. This release adds `fcm_toggle` and `fcm_slider` and keeps `APP_ABI` 3
and the `FcmStage` layout from 0.4.0. Stage functions use versioned link
names. Rebuild with matching headers
and archive. Region IDs and button labels can contain up to 255 bytes
before the terminating NUL. Longer names set `overflow` and receive no events.

The default deployment target comes from `FCMCPUX_MINIMUM_MACOS` in
`fcmcpux/fcmcpux.mk`. You can set `MACOSX_DEPLOYMENT_TARGET` to a newer
minimum. Each `make bundle` replaces the entire local `Console.app` after
verification. Add your resources to the build recipe so they survive rebuilds.

Your files are `main.c`, `Makefile`, `Info.plist` and this guide. Change
the example bundle identifier before shipping. The local ad hoc signature
is for testing; public distribution needs your own signing and notarization.

Keep `fcmcpux/` together. `fcmcpux/manifest.json` lists the target
architectures and minimum macOS version. `canvas.pixels_per_unit` records
the SDK's 1:1 drawing grid. From SDK 0.3.2 onward, `terminal`
identifies the engine and patch digests. The static library already
contains the terminal engine. Link the SDK once.

To upgrade, run `make update APP="/path/to/this project"` from a newer
FCMCPUx source checkout, then run `make check` here. The updater stops
if it finds changed, extra or linked files under `fcmcpux/`. Save any
edits separately. You can also replace just `fcmcpux/` from a trusted
SDK package. Keep the old directory until you've tested the upgrade.
Distribute `fcmcpux/licenses/` with your app.
The starter and original framework code are MIT licensed; see
`fcmcpux/licenses/NOTICE.md` for third-party terms.
