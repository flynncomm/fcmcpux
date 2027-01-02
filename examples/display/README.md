# FCMCPUx Display

| To try | Start here |
| --- | --- |
| A C scene in a browser or on a phone | [Studio and Meter](#your-first-instrument) · [Studio on Android](#studio-on-android) |
| A native application | [Standalone applications](#standalone-applications) · [Gesture tests](#test-a-gesture) · [Android signing](#sign-an-android-release) |
| Drawing commands and video capture | [Host simulation](#try-the-displays-without-a-board) · [Android touchscreen](#android-touchscreen) |
| A display in your own firmware | [Embedding](#embed-in-another-project) · [Protocol 1](#protocol-1) |
| Board hardware | [ESP32-S3](#esp32-s3-ram-test) · [Nucleo and ESP32-P4](#build-the-board-pair) · [Bench checks](#bench-checks) |

The controller can send drawing commands, scan out a video frame, or do
both. A single RGB565 canvas on the display side receives the pixels and
overlays. The portable C11 code uses caller-owned storage and needs no
heap, OS, graphics library or board SDK.

| Build | Cortex-M7 | ESP32-P4 touchscreen |
| --- | --- | --- |
| `remote` | Send SPI commands. No framebuffer. | Draw text and rectangles at 800 × 480. Return touch state on MISO. |
| `capture` | Scan out 400 × 240 RGB332 color bars through LTDC. | Capture through DVP, expand 2× and rotate for the 480 × 800 panel. Touch to show the local label. |
| `both` | Run LTDC and send an SPI overlay. | Hold one captured frame while drawing the overlay. Show it on `PRESENT`, then accept another frame. Requires both links. |

**Status:** The simulation runs on the host. The board projects are
experimental and cross-compiled. Signal levels, timing, wiring, touch
orientation and sustained frame rate still need bench verification.
For a single board, start with the [ESP32-S3 RAM test](#esp32-s3-ram-test).
For a phone, try the [Android touchscreen](#android-touchscreen).

## Using the source kit

From the [FCMCPUx checkout](https://github.com/flynncomm/fcmcpux), `make display-kit`
writes `build/fcmcpux-display.tar.gz` and its checksum without fetching
desktop dependencies. You can run the examples directly from the checkout.

If you have the archive, put it and its matching checksum in a directory
without an existing `fcmcpux-display/`. On macOS, use the commands below.
On Linux, replace `shasum -a 256` with `sha256sum`. Stop on any failure.

```sh
shasum -a 256 -c fcmcpux-display.tar.gz.sha256
tar -xzf fcmcpux-display.tar.gz
cd fcmcpux-display
shasum -a 256 -c SHA256SUMS
```

Run commands from the directory containing `./fcm`. The
[C11 simulation](#try-the-displays-without-a-board) needs only a compiler.
The kit includes the example Makefiles and the Studio launcher.
The top-level `make` targets, desktop terminal and macOS btop host require
the full FCMCPUx checkout. `manifest.json` lists the display and graphics
sources, link flags and protocol version.
The `studio` entry lists supported targets, recording and scenario formats.
Check it when comparing kits with the same version number.

**Kit 0.5.0:** clean and recompile all stage users, including the host and
app. This kit keeps `APP_ABI` 3 and the `FcmStage` layout from 0.4.0.
Existing projects can keep their two-argument draw function and Studio
identity. Add an [application descriptor](#standalone-applications) to
build a separate Android or macOS app. For older hand-written callbacks,
see [project adapters](#project-adapters). Use the same headers and
canvas settings for all objects. Region IDs and button labels accept up to
255 bytes before the terminating NUL. Longer names set `overflow` and
receive no events. `fcm_clip` takes logical coordinates; call
`fcm_reset_clip` to restore the entire physical frame at any scale.

## Your first instrument

On macOS or Linux, use Python 3.9+ and a C11 compiler such as Clang.
Studio uses the Python standard library. Start with a fresh `../meter`
directory name and a new output path for the image:

```sh
./fcm new ../meter
./fcm test --app ../meter --frames 60 --out meter.png
./fcm dev --app ../meter
```

`test` prints `PASS: Meter / 60 frames` and writes the last frame as a
1200 × 540 PNG. In the browser, drag the dial, then edit the label
`MY FIRST INSTRUMENT` in `../meter/app.c` and save. The label should
change with the gain preserved. Stop the server with Ctrl+C.

The new directory contains `app.c` and `fcm.json`. Keep it outside the
kit so you can replace the tools independently. Pass the same `--app`
directory or C file to `build`, `dev`, `test` or `inspect`. A directory
selects its `app.c`. Omitting `--app` selects the kit's built-in Meter.

### Project settings

Studio reads `fcm.json` beside the selected C file. For example, after
moving the dial code to a sibling `dial.c`, use:

```json
{
  "schema": 1,
  "sources": ["dial.c"],
  "services": [],
  "usb_button": true
}
```

`schema` must be the integer `1`. The other keys are optional. Unknown
keys are rejected.

| Key | Default in a descriptor | Effect |
| --- | --- | --- |
| `sources` | `[]` | Additional `.c` filenames for all targets. List each once, without paths or the selected entry file. |
| `services` | `[]` | `["host_stats"]` enables Mac CPU and RAM samples in `stage->input.cpu` and `ram`. Values are fractions from 0 to 1, or negative when unavailable. |
| `usb_button` | `true` | Reserve the Studio connection control. Standalone builds always disable it. |
| `studio_adapter` | `false` | Load a trusted [project adapter](#project-adapters) for extra inputs and metadata. |
| `application` | absent | Set the [standalone identity and runtime options](#standalone-applications). |

For compatibility, a project **without** `fcm.json` enables `host_stats`
and the USB button. `./fcm new` creates a descriptor with no services.

### Editing and input

Studio watches the descriptor, the listed sources, sibling `.h` and `.inc`
files, the shared application headers and the framework sources. It also
tracks compiler-reported project includes, including nested headers. The initial
build must compile successfully. During a session Studio compiles up to
four files at once. It reuses object files when compiler options and
preprocessed C match, so unchanged files need no recompilation.
If a reload fails, Studio keeps the last working build. Fix the error and
save again. The temporary objects go away when Studio exits. The host compiler accepts `CC`,
`CPPFLAGS`, `CFLAGS` (default `-O2`) and `LDFLAGS`. For example, use
`CFLAGS="-O1 -g -fsanitize=address,undefined" ./fcm test --frames 30`.
Studio allows five seconds of inactivity for worker startup, the first
frame and each headless test frame. Subsequent live frames have a 1.5-second
timeout. If a frame times out, check the draw callback for blocking work,
then save again to recover the preview.

Include `fcmcpux_app.h`. `FCM_APPLICATION("Meter", 1, Meter, draw)` declares a title, state schema,
state type and draw function. This schema versions the in-memory `Meter`
struct independently of the JSON format. State starts zeroed. Keep it self-contained:
no pointers, handles or memory owned by the old executable. Studio transfers
up to 256 KiB of state between builds when title, schema and size match.
Increment the schema after changing a layout or field meaning. A reload
resets the stage's transient gesture capture and waits for a held contact
to lift before accepting the next press, even if the contact began while
the renderer was down. The app should draw a complete
frame. By default Android reserves the lower right (`950 ≤ x < 1160`,
`y ≥ 473`) for USB connection control.

The Studio browser and USB previews use a 1200 × 540 `FcmFrame`. Other targets can
use the graphics library independently with their own sizes, strides and
clockwise rotation. Include `fcmcpux_stage.h` and compile `src/canvas.c`
and `src/stage.c` with C11 and `-lm`, or link the macOS SDK. The caller
owns the framebuffer and zero-initialized `FcmStage`. Studio calls
`fcm_begin` and `fcm_end` around your draw function. In your own host,
call `fcm_begin`, draw through `stage.canvas` on success, then call `fcm_end`. Optional `fcm_region`
entries take stable unique string IDs and rectangular bounds. Check
`FCM_PRESS`, `FCM_HIT` (including drags outside) and `FCM_RELEASE`.
The last position of a fast drag may arrive with `FCM_RELEASE` alone.
`fcm_button`, `fcm_scope` and `fcm_gauge` are examples of reusable widgets.
For a switch and a horizontal slider, add `bool enabled; float level;` to
your state, increment the C schema and use these calls inside `draw`:

```c
fcm_toggle(stage, "Enabled", 20, 20, 160, 48, &state->enabled);
fcm_slider(stage, "Level", 20, 90, 260, 40, &state->level);
```

Both return true on a value change. The slider clamps to 0–1 and tracks
the final release position. Inspect selects either control without editing it.
No window system or heap is required for this layer. Existing firmware
can continue building just `src/display.c`.

### Preview and replay

Run `./fcm dev` without `--app` to try Meter directly from the kit. Drag the
dial, choose **Inspect** to locate a control in source, or turn on **Changes**
to see which 20 × 20 tiles changed. `./fcm inspect --app ../meter` starts
in Inspect mode. The first matching region wins; leave Inspect to operate
the control. Regions and `fcm_profile` measurements share 48 slots per frame.
`test` fails on overflow.

Use `--no-open` to print the loopback URL without opening a browser,
`--port 8080` to fix the HTTP port or `--fps 30` to set the host frame cap
(1–120, default 30). The browser and phone share one active gesture.
To record, run the first command, interact with the scene and stop Studio
with Ctrl+C before running the second:

```sh
./fcm dev --app ../meter --record demo.jsonl
./fcm test --app ../meter --replay demo.jsonl --out replay.png
```

`--record` requires a new path. Studio saves inputs, host samples, tile
checksums, control outputs and [observed values](#test-a-gesture) until
the first successful reload or exit. Replay offline with the same code,
compiler and machine. A mismatch exits nonzero and identifies the first
frame. Replay checks each control's output before applying the next frame's
settings. This catches a missed Hold even when the pixels haven't changed
yet. Older two-field traces have only pixel checksums; Studio prints a
warning and plays them as before. Re-record to check behavior.

Choose one of `--replay`, `--scenario` or `--frames`. On the Studio grid
each unattended frame supplies 1/60 second and no touch. `--out` writes
a new PNG or replaces an existing PNG atomically. Use a separate path
from the project icon, source files and test inputs. Linked files and
non-PNG files are never replaced.

### Project adapters

Only run trusted projects. Rendering commands execute native C and, for
projects declaring `"studio_adapter": true`, load the project's
`studio_adapter.py` in the Studio process. `--offline` asks the adapter
to disable network requests. It provides no sandbox.

1. Put both adapter files beside the scene. In `studio_adapter.py`, supply
   a `studio.Preview` subclass named `Preview`. Set its `worker` to a
   `runtime.Worker` subclass with `adapter = True`. Its `frame` method calls
   `exchange` with a header and optional payload.
2. Define `struct FcmServices` in a project header. In `studio_adapter.h`,
   `read_services` decodes the extra fields and payload into that object.
   After drawing, `report_services` writes extra JSON fields with a trailing
   comma. See `project_adapter` in `tests/studio.py` for a working example.
3. Declare `FcmApplication` directly to receive `FcmServices *` as the third
   frame argument. Borrow it only during the call. Hosts without an adapter
   pass `NULL`. The `FCM_APPLICATION` macro still calls `draw(stage, state)`.

Restart Studio after changing the Python code or adapter setting. For
native packaging, supply your own host and build command. The generic `./fcm build`
rejects adapter projects. To identify a kit with adapter support, check
for `tools/studio/view.h` and `studio_adapter` in `tools/studio/project.py`.
Some earlier kits also reported version 0.4.0 and `APP_ABI` 3.

### Studio on Android

Use the [Android toolchain](#build-and-run) below and an ARM64 phone
running Android 8 or later. You can skip the Display APK. `./fcm build`
works without a phone. It writes `build/studio/Studio.apk` under the
framework or kit root. All scenes built with this default target share the test installation
`com.flynncomm.fcmcpux.studio`. To update it after replacing the kit,
restore the original `build/studio/debug.p12` **before building**. Keep
that key private.

Enable USB debugging and authorize the computer. Set `ADB` to the `adb`
executable if it is outside `PATH` and `ANDROID_HOME`. Replace the
placeholder with a serial marked `device` in the list:

```sh
./fcm devices
phone=REPLACE_WITH_SERIAL
./fcm build --app ../meter
./fcm deploy -s "$phone"
./fcm dev --app ../meter -s "$phone"
```

`deploy` installs the last successful build with `adb install -r` and
launches it. `dev` streams a preview to the installed app. Rebuild and
deploy to keep changes when unplugged. Use `-t TRANSPORT_ID` instead of
`-s` if preferred.
Tap **USB / Disconnect** to return to native rendering. **USB / Studio**
reconnects to the host while the session is open. ADB maps device TCP
47683 to a temporary host port. Stop Studio with Ctrl+C to free the mapping.
If the port is busy, check `adb -s "$phone" reverse --list` and stop the
session that owns it. `--port` only changes the browser port.

### Studio USB protocol

Studio v1 uses a separate connection from the embedded 64-byte protocol.
`FCS1` and a big-endian 32-bit length precede a 203-byte tile bitmap
(row-major, low bit first) and one 20 × 20 little-endian RGB565 block per
set bit. The first frame contains all 1,620 tiles. Every message, including
an unchanged bitmap, gets one big-endian touch reply: bit 31 down, bits
30–16 X and bits 15–0 Y. The reserved out-of-bounds value `0x7fffffff`
cancels an interrupted Android gesture. Older Studio hosts disconnect on
that value. Only one frame is in flight. During a slow reply
Studio continues rendering, combines pending tile changes and sends their
latest pixels after the acknowledgement. Reconnecting starts with a full image.

### Timing and reusing frames

Pass the full elapsed interval to `fcm_begin`. The stage keeps it in
`stage->elapsed` and limits `stage->input.seconds` to 0.1 s for UI motion.
For a simulation, store a `double` in the app state and call
`time = fcm_advance(stage, time, 86400)` each tick. This applies pause and
speed, wrapping once per simulated day. A period of zero disables wrapping.

If your scene is unchanged, call `fcm_reuse(stage)` before registering
regions or drawing. On success, return from the app callback. Otherwise,
draw normally. The app decides when data, animations or settings require a
redraw. Studio and Android preserve the previous pixels and skip tile
comparison or surface presentation on reuse. For other adapters, set
`stage->retained` before `fcm_begin` only while the previous pixels and
region strings remain valid. Clear it after a surface change, an Inspect
overlay or a failed presentation. Call `fcm_cancel(stage)` between frames
if a contact is interrupted. Always finish a frame with `fcm_end`.

`fcm_reuse` requires no contact in either of the last two samples. To
reuse a frame while a finger rests on a particular control, call
`fcm_reuse_contact(stage, id)` with its region ID. It accepts only a
stationary press already captured by that region. Keep any gesture timers
or velocity updates running and redraw when their visible effects change.

## Standalone applications

Start with a new directory and replace `org.example.lab` with an ID you
control. Run these commands beside `./fcm`, in the checkout or unpacked kit:

```sh
./fcm new ../lab --id org.example.lab --name "Lab Meter"
./fcm doctor --app ../lab
./fcm editor --app ../lab
./fcm test --app ../lab --scenario ../lab/smoke.json
```

Expect `PASS: Meter / 10 frames`. `Meter` is the scene title in C;
`Lab Meter` is the installed app's name. Edit `../lab/app.c` in a
clangd editor. `editor` writes `compile_commands.json` beside the source
with the host compiler, project files, flags and include paths used in
Studio. Regenerate after moving the kit or changing compiler settings or
sources. Back up a different database before using `--force`. A missing
source leaves the existing database intact, even with `--force`. `doctor`
checks prerequisites and compiles each project source for syntax errors.
Run it with the same `--target` as your build.

To package an existing project, keep its sources and add the `application`
object to `fcm.json`. Only `id` and `name` are required:

```json
{
  "schema": 1,
  "application": {
    "id": "org.example.lab",
    "name": "Lab Meter",
    "version": "1.0.0",
    "build": 1,
    "viewport": "adaptive",
    "fps": 60,
    "persist": false
  }
}
```

Use a lowercase reverse domain with letters and digits, starting each
part with a letter. Avoid Java keywords such as `class` in the ID because
Android generates a Java package from it. Keep the ID stable across updates.
Specify each JSON field once. `version` defaults
to `1.0.0`, `build` to `1`. Optionally add `"icon": "icon.png"` inside
`application` and put a 512 × 512 PNG beside the C entry file. Both hosts
embed the icon and the framework license. They run the same C callback
with `NULL` services, unavailable host samples and no Studio USB button.
Use [Studio on Android](#studio-on-android) for USB preview.

### Test a gesture

The generated `smoke.json` is a list of steps. Try this shorter test in
`../lab/hold.json`:

```json
[
  {"expect": {"regions": ["Gain", "Run / Hold"]}},
  {"tap": "Run / Hold", "expect": {"paused": true}},
  {"drag": ["Gain", [240, 363]], "frames": 2, "expect": {"state": {"gain_percent": 10}}}
]
```

```sh
./fcm test --app ../lab --scenario ../lab/hold.json --record hold.jsonl
./fcm test --app ../lab --replay hold.jsonl
```

Studio renders once to discover controls. A name selects the center of
one interactive region; `[x, y]` uses scene coordinates from the top
left. When the first point is a name, Studio verifies which control
captured the press. An overlapping control that takes the press fails the
step. A tap sends a press and a release. A drag sends one pressed frame
per point, then releases at the last point. `frames` adds idle frames
before `expect`. The first failed check
reports its step and exits nonzero. Use a fresh path for each recording.

Assert `paused`, `theme`, `speed`, `scale`, `inspect`, the presence of
`regions`, or your own `state`. Use theme indices 0–4 and factors from
0.01 to 100 for speed and scale. Studio compares factors at C `float`
precision, so a JSON expectation of `0.9` matches `0.9f`. In the C callback, call
`fcm_observe("gain_percent", lroundf(100 * meter->target))` to report a
signed 64-bit integer. Studio shows it under **Scene state** and saves it
in recordings. Use up to 48 unique, nonempty names per frame, each at most
255 bytes. Report values on every frame you want to check, including
reused frames. Keep secrets out of observations. Standalone hosts discard
these samples. A scenario checks the fields you list and tolerates artwork
changes. [Replay](#preview-and-replay) also checks the rendered tiles.

### Layout and saved state

`new --id` selects `adaptive`. The shorter side is 540 scene units;
the longer side follows the window aspect ratio up to 2160. Read
`stage->canvas.frame.width` and `height` each frame and use the same
coordinates to draw and register controls. Omitting `viewport` selects
`fit`, which centers the original 1200 × 540 scene with uniform scaling.

```sh
./fcm test --app ../lab --viewport 390x844 --scenario ../lab/smoke.json --out portrait.png
./fcm test --app ../lab --viewport 800x800 --scenario ../lab/smoke.json --out square.png
```

`--viewport` takes the available window size. These adaptive PNGs measure
540 × 1169 and 540 × 540. The test uses the native layout, persistence
and frame-rate defines. The first frame has zero elapsed time; each
subsequent test frame advances one period at `application.fps`. Tests
simulate the clock and never read or write the installed app's state.
The smoke test uses region names so a drag can
follow a control across layouts. Record and replay use the fixed Studio
grid; omit `--viewport` for those commands.

The native hosts target `fps` (1–120, default 60), skip missed ticks and
wake on input. [Reusing a frame](#timing-and-reusing-frames) with no
contact reduces idle redraws to at most two per second. Resizing cancels
capture. The first frame after resume has zero elapsed time.

`persist` defaults to `false`. Set it to `true` to save the C state,
theme, pause, speed and scale on Android pause or macOS window deactivation
and quit. The host replaces `scene.bin` atomically in Android's private
no-backup directory or `~/Library/Application Support/<id>/` on macOS.
Use self-contained values and increment the `FCM_APPLICATION` schema when
their meaning changes. A damaged file or a different ABI, scene title,
schema or state size starts a fresh scene. This is a local snapshot;
keep sensitive data and cross-device formats outside the state structure.

### Build for macOS

On macOS 13 or newer with Xcode Command Line Tools:

```sh
./fcm doctor --app ../lab --target macos
./fcm build --app ../lab --target macos
open "../lab/build/macos/Lab Meter.app"
```

The build verifies an ad hoc signature and runs a headless scene check
with a five-second timeout. A failed check keeps the previous local app.
Keep publisher-signed bundles separate; the builder only replaces its own
ad hoc builds. Resize the window and click the controls.
The bundle runs without Python or the kit. Developer ID signing and
notarization for distribution remain the publisher's responsibility.

### Build for Android

Install the [Android toolchain](#build-and-run). Build offline for ARM64
Android 8 or newer. Deployment is optional; select an authorized device
from `./fcm devices` and substitute its serial below.

```sh
./fcm doctor --app ../lab --target android
./fcm build --app ../lab --target android
./fcm devices
./fcm deploy --app ../lab --target android -s REPLACE_WITH_SERIAL
```

This installs `../lab/build/android/org.example.lab.dev.apk` as **Lab
Meter (Dev)** and waits for Android to report the launch result.
Keep `../lab/build/android/debug.p12` private for local
updates. The development app, release app and shared Studio installation
have separate data. `deploy --target android` selects the development APK.

### Sign an Android release

Use an existing private keystore outside the project. Back it up and
confirm the alias and certificate before distributing an APK. Replace
both example signing arguments with your own:

```sh
./fcm build --app ../lab --target android --release \
  --keystore "$HOME/Signing/lab.p12" --alias lab
```

`apksigner` prompts for passwords. In automation, supply `FCM_STORE_PASS`
and, for a different key password, `FCM_KEY_PASS` through a secret store.
Keep passwords out of `fcm.json` and command arguments. The build verifies
the signature and alignment, prints the certificate SHA-256 and writes
`org.example.lab-1.0.0-1.apk` and its `.sha256` in `../lab/build/android/`.
It never installs a release.

Increment `build` for every upgrade. Existing release files and checksums
are preserved. Keep each APK and its `.sha256` together. The builder checks
the latest local pair's checksum, package, version and signer. A missing
or mismatched file stops the build; restore the original pair from your
archive. If another build is using the same output directory, let it
finish before retrying. Keep a separate
release history, certificate fingerprint and rollback APKs when archiving
outputs or building on another machine. `python3 -B tests/studio_android.py`
checks packaging and upgrade safeguards with temporary keys and no device.

## Try the displays without a board

Run from the repository root or an extracted `fcmcpux-display/` directory.
Use a fresh directory for the outputs; the demo writes four PPM files.

```sh
cc -std=c11 -O2 -Iinclude -Iexamples/display src/display.c tests/display.c -o test-display
./test-display
cc -std=c11 -O2 -Iinclude src/display.c examples/display/demo.c -o display-demo
./display-demo
```

Open `remote.ppm`, `capture.ppm`, `overlay.ppm` and `s3.ppm`. The host uses the same
controller drawing code and color bars as the board examples. It passes
one packet at a time directly to the receiver. The tests also compare
every pixel on a rotated portrait canvas with the landscape reference,
check P4 batch recovery after a corrupted command or boundary, and exercise
S3 touch updates across all seven strips.

## Android touchscreen

**FCMCPUx Display** runs as a regular landscape app on ARM64 Android
(API 26 or newer). The reference phone is a Moto G Power 5G (2023),
XT2311-4, Android 14. The Java activity handles the window, controls
and connection. C renders the 800 × 480 RGB565 canvas and posts it to
an `ANativeWindow`. Android scales it to fit and the app maps a single
finger back to logical coordinates. No root or bootloader changes are needed.

### Build and run

From the project or extracted kit root, `make -C examples/display/android check`
builds the POSIX host and tests the C code offline. To build the APK on
macOS or Linux, set `JAVA_HOME` to a JDK 17 installation and `ANDROID_HOME`
to an Android SDK. Install these packages using Android Studio or put
`sdkmanager` from the Android command-line tools on your `PATH`:

```sh
sdkmanager "platform-tools" "platforms;android-35" "build-tools;35.0.0" "ndk;28.2.13676358"
export PATH="$ANDROID_HOME/platform-tools:$PATH"
```

`ANDROID_NDK_HOME` can override the NDK location. For [Studio](#studio-on-android),
return to its build commands now. Display and Showcase use a separate
test key at `examples/display/android/build/debug.p12` with the standard
test password `android`. Keep that file for local upgrades; use a separate
release signing process for distribution.

Enable USB debugging on the test phone and authorize the computer. Build
Display and list devices:

```sh
make -C examples/display/android apk
adb devices -l
```

Set `phone` to the intended serial. For an existing installation signed
with the same key, use `install -r`:

```sh
phone=REPLACE_WITH_SERIAL
app=com.flynncomm.fcmcpux.display
adb -s "$phone" install examples/display/android/build/FCMCPUx.apk
adb -s "$phone" shell am start -n "$app/.DisplayActivity"
```

Open **FCMCPUx Display** from the launcher to use it unplugged. In **Local**,
drag horizontally to change frequency or vertically to change amplitude.
**Remote** runs drawing packets through the receiver on the phone.
**Capture** expands RGB332 test bars, and **Overlay** adds a label and
movable crosshair. These four demos work offline.

### Connect a host

The phone makes an outbound TCP connection only when asked. For USB, use
ADB reverse forwarding. The host listens on loopback by default:

```sh
make -C examples/display/android host
adb -s "$phone" reverse --no-rebind tcp:47680 tcp:47680
examples/display/android/build/host both
```

Tap **USB**. Look for **USB / LIVE** and drag the crosshair. The host prints
press and release positions. Tap **Disconnect** to end that run. Restart
the host with `remote`, `capture` or `both` and tap **USB** again to switch
examples. Remove the temporary mapping when finished:

```sh
adb -s "$phone" reverse --remove tcp:47680
```

For **Wi-Fi**, use a trusted private LAN. The link has no encryption
or authentication. Frames go to the phone; only touch on the display
surface goes back. Run `examples/display/android/build/host both --bind 192.168.1.10`
with the computer's own private IPv4 address. Tap **Wi-Fi**, enter that
address and press **Connect**. Both examples accept a single connection.
The host supplies the mode while connected. Pausing the app, losing the
link or tapping **Disconnect** returns to the on-device demo.

To use a video source instead of the test bars, supply `--stdin` with
`capture` or `both`. For example:

```sh
examples/display/android/build/host both --stdin < frames.rgb332
```

Each frame is 96,000 bytes: 400 × 240, `RRRGGGBB`, top row first, no
header or padding. The source provides pacing. A partial frame stops the
host. The phone accepts digital frames from the host; GPIO sampling needs
an external capture device. The APK requests only `INTERNET`.

### Android transport

The TCP example wraps [protocol 1](#protocol-1) without changing the SPI
packets. Send one record, then read one 64-byte touch reply before sending
the next. The first eight bytes are:

| Offset | Meaning |
| --- | --- |
| 0–2 | `F`, `D`, version `1` |
| 3 | `1` remote, `2` capture, `3` both |
| 4–5 | Little-endian command count: 1–256 for remote or both, 0 for capture |
| 6–7 | Zero |

Append the RGB332 frame if capture is enabled, then the command packets
in order. Command batches must end with exactly one `PRESENT`. This link
does not accept terminal commands. For a remote-only session, start with a full redraw;
later commands may update just part of the previous image. The receiver
validates and draws each batch into a back buffer. A bad record closes the
link without posting the incomplete frame or replying. A valid reply
reports the latest touch state after posting, so short taps between frames
can be missed. The phone stops waiting after five seconds of read inactivity.

## Android Showcase

Build the optional variant using the [Android tools above](#build-and-run).
The two APKs share the package ID and local test key. Installing one
replaces the other. `showcase` and `check-physics` fetch Box2D 3.1.1 on
first use, verify its SHA-256 and cache the archive under the Android
example's ignored `build/` directory. The host physics test needs a C17
compiler; it works without a phone or Android tools.

```sh
make -C examples/display/android check-physics showcase
adb -s "$phone" install -r examples/display/android/build/Showcase.apk
adb -s "$phone" shell am start -n com.flynncomm.fcmcpux.display/.DisplayActivity
```

**Box2D** opens Gravity Lab. Tap empty space to add a ball or block.
Drag a body and release to throw it. The two charging pads send loose
bodies back toward the rotor. **Flip** reverses gravity and **Reset**
starts over. The simulation advances locally at fixed 1/60 s steps,
pauses with the app and recycles loose bodies at the 48-body limit.
**Display tools** opens Local, Remote, Capture and Overlay, including
the original USB and Wi-Fi connections. Tap **‹ Showcase** to return.

The two USB buttons require a host. Use `adb devices -l` and set `phone`
to the intended serial as above. Run **one** of the commands below, wait
for “Listening”, then tap its button on the phone. `usb.py` uses `adb`
from `PATH` or `$ADB`, refuses to replace an existing mapping and removes
its mapping on exit. Each run accepts one connection on loopback. Use
only with a trusted computer and phone: the local ports have no authentication.
**Disconnect** returns to Box2D. To run another session restart the host.

### btop++ over USB

From the full macOS repository, build the host and supply an installed
[btop++](https://github.com/aristocratos/btop) executable (tested with
1.4.8, Apache-2.0). Use `BTOP=/path/to/btop` if it is outside `PATH`.
The host uses the same patched libvterm as the desktop SDK. It needs
neither the optional fcmcpvterm checkout nor an open console window.

```sh
make -j4 btop-host
python3 examples/display/android/usb.py -s "$phone" btop
```

For a host built with `BUILD=build/monitor`, append `--build build/monitor`
after `btop`. Only the second command connects to the selected phone.

The host starts btop directly with a temporary CPU and memory configuration.
It leaves personal settings alone. Hold the phone's display to freeze the
graphs; release to see the latest readings. Touch never enters the PTY.
The host uses FCMCPUx's terminal model to send read-only 80 × 24 snapshots
on port 47681, up to five per second. Each 15,368-byte record starts with
`F T 1 0 80 24 0 0` (two ASCII bytes, then six numeric bytes), followed by
row-major cells: one 32-bit scalar and two RGB565 words (foreground and
background), all little-endian. The phone draws ASCII, graph blocks,
Braille and box lines at 10 × 20 pixels per cell. Other glyphs can fall
back to `?`. The reply is one protocol 1 touch packet, even when frozen.

### Freedoom over USB

The optional host uses a separate build of
[doomgeneric](https://github.com/ozkl/doomgeneric/tree/e257a09527062bfb986b6e5e0780839b6cbd5b71)
on the computer. The first build needs Git with sparse checkout and network
access. The builder checks the C sources, headers, license and upstream
object list against the pinned digest each time. The kit, APK and host
include no game data. Use a trusted local [Freedoom](https://freedoom.github.io/)
`freedoom1.wad` or `freedoom2.wad`. To check the connection without one:

```sh
make -C examples/display/android freedoom-host
python3 examples/display/android/usb.py -s "$phone" freedoom --test-pattern
```

Tap **Freedoom**. The test sends color bars through the engine's palette
and framebuffer, highlights pressed keys and prints key events from the
engine's queue. Disconnect, then start a game session with:

```sh
python3 examples/display/android/usb.py -s "$phone" freedoom --iwad /path/to/freedoom2.wad
```

Tap **Freedoom** again. The host requests the first map, skill 2, with
sound disabled. Configuration and saves are temporary for this demo.
The adapter converts a 320 × 200 engine frame to a 4:3 viewport, using
ordinary capture + overlay records on port 47682. The left keys move
and turn; the right keys open the menu, confirm, use and fire. Drag in
the viewport to move and turn while firing. The app retains a short
key press until the next frame. The adapter and input path have been
tested with the pattern; gameplay and IWAD compatibility need verification.

### Showcase licenses

The optional APK links [Box2D](https://github.com/erincatto/box2d/tree/v3.1.1)
(MIT, © 2022 Erin Catto) and includes `assets/Box2D.LICENSE` alongside
the FCMCPUx license. btop++ is a separate executable. The macOS monitor
links the project's modified MIT libvterm; retain `LICENSE`, `NOTICE.md`
and `libvterm.LICENSE` staged beside `btop-host`. The combined
`freedoom-host` executable is subject to the upstream GPL; see
`build/doomgeneric-*/LICENSE` inside the Android example. Keep the
corresponding source and meet the GPL requirements if distributing that
host. Game data has its own terms.
The portable kit contains only the integration sources and build recipes.

## ESP32-S3 RAM test

The default `probe` runs on the S3's first core using internal SRAM and
the ROM download console. It checks the local 368 × 448 rendering against
the host result, then tests RGB332 import, a remote overlay and a touch
packet in memory. It leaves the display, I²C and GPIO configuration alone.
The `panel` image adds local rendering and touch for the
[Waveshare ESP32-S3-Touch-AMOLED-1.8](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.8).
Neither image uses an OS, heap, PSRAM, vendor runtime or flash writes.
The S3 test needs no external wiring. The physical SPI and parallel video
links below are specific to the M7 and P4.

1. **Build.** Put Espressif's `xtensa-esp32s3-elf-gcc` and `esptool` 5
   on `PATH`. Tested with [GCC 14.2.0, esp-14.2.0_20260121](https://github.com/espressif/crosstool-NG/releases/tag/esp-14.2.0_20260121)
   and `python3 -m pip install esptool==5.1.0` in a Python 3.10+ virtual
   environment. An ESP-IDF installation is optional. These commands
   only create files under `examples/display/s3/build/`:

   ```sh
   make -C examples/display/s3 probe
   make -C examples/display/s3 panel
   ```

2. **Run the probe.** Use a USB data cable and USB power only. Close any
   serial monitor. Hold **BOOT** while plugging in the unpowered board,
   then release it. Find the new USB Serial/JTAG port with
   `python3 -m serial.tools.list_ports -v`. Set `port` to that device:

   ```sh
   port=/dev/cu.usbmodemREPLACE
   python3 examples/display/s3/run.py "$port"
   ```

   The helper checks the chip and uses `esptool.load_ram` directly with
   the ROM downloader. Expect `FCMCPUx S3 PASS` on the computer. No screen
   change is expected. If the port or chip check fails, stop and verify
   the connection. Do not force a download or flash these RAM images.

3. **Check the board before driving any pins.** Match the model and rear
   revision label against Waveshare's documentation. A reseller name or
   screen diagonal alone cannot establish the pinout. With other devices
   disconnected, re-enter BOOT mode as above and verify the port again.
   Only on this board, run:

   ```sh
   python3 examples/display/s3/run.py "$port" --panel
   ```

   | Rear label | Expected touch address | Display | First visible column |
   | --- | --- | --- | --- |
   | V1 | FT3168 at `0x38` | SH8601 | 0 |
   | V2 | CST820 at `0x15` | CO5300 | 16 |

   `SENT` identifies the detected pair and means the first frame was
   transmitted. The bus has no display acknowledgment. Compare the panel
   with `s3.ppm`: red, green and blue left to right, a centered cross in
   the dotted area and `Touch anywhere`. Touch near each edge and drag
   across the screen. The gold marker should follow your finger, with X
   increasing rightward and Y downward. Releasing should clear the marker.
   Brightness goes to zero after about a minute idle; touch to wake.
   If the detected pair differs from the label, disconnect and check the
   board. A `FAIL` line identifies the stage that stopped the test.

4. **Return to the installed firmware.** Disconnect power, release BOOT
   and reconnect normally. The test ends when power is removed.

The panel image first runs the probe, then uses open-drain I²C (SDA 15,
SCL 14) to check the AXP2101 ID at `0x34`. It leaves the power manager's
configuration unchanged. It pulses TCA9554 `0x20` outputs P0–P2 for
display reset, power enable and touch reset. It requires exactly one
expected touch address before configuring QSPI (CS 12, SCK 11, D0–D3 on
GPIO 4–7). Touch is polled. See the [board definition and reset timing](https://github.com/waveshareteam/waveshare_boards/blob/befcbf97821af82c6533081daa003a528b6de22c/boards/esp32_s3_touch_amoled_1_8/board_devices.yaml)
and [panel selection](https://github.com/waveshareteam/waveshare_boards/blob/befcbf97821af82c6533081daa003a528b6de22c/include/waveshare_amoled_1_8.h).

The driver reuses a **47,104-byte** 368 × 64 RGB565 strip and sends the
high nibble first. The panel holds the rest of the image. Touch changes
redraw the affected strips and the coordinate readout. GPIO transfers
are synchronous and intended for bring-up. The probe ELF also runs on
Espressif's Xtensa QEMU with `-M esp32s3 -nographic -bios examples/display/s3/build/probe.elf`.
Look for the repeating UART line; exit with Ctrl+A, then X. This checks
CPU execution only. It skips USB download and the onboard peripherals.

## Embed in another project

Copy `include/fcmcpux_display.h`, `src/display.c` and `LICENSE`. Compile the
source with your target C compiler. C++ applications can link that object.
The macOS SDK already contains it. Here is a complete in-memory example:

```c
#include "fcmcpux_display.h"

int main(void)
{
    static uint16_t pixels[800 * 480];
    static uint8_t video[400 * 240];  /* replace with a completed capture */
    FcmDisplay panel = {
        .frame = {pixels, 800 * 480, 800, 800, 480, false},
        .inputs = FCM_DISPLAY_CAPTURE | FCM_DISPLAY_REMOTE
    };
    FcmDraw controller = {fcm_display_receive, &panel};
    if (!fcm_display_capture(&panel, video, sizeof video, 400, 240, 400)) return 1;
    if (!fcm_draw_text(controller, 24, 24, 3, 0xffff, "M7 online")) return 1;
    return !fcm_draw_present(controller);
}
```

To try it on the host, save the example as `embed.c` in the checkout or
kit root and run:

```sh
cc -std=c11 -O2 -Iinclude src/display.c embed.c -o embed
./embed
```

Success is silent. On the controller, initialize `controller` with
`{my_spi_send, my_context}`.
The callback must copy or finish sending the packet before returning. On
the display, pass each complete packet to `fcm_display_receive` and set
`panel.present` to your panel transfer callback. Wait for DMA to finish
reading the canvas before returning. `panel.terminal` can forward bytes
to an application terminal (for example `fcm_terminal_feed` on a Mac).
The portable module provides bitmap text; a VT parser is optional.

Use `fcm_display_local(&panel)` for local drawing with any input mask.
Set `panel.inputs = FCM_DISPLAY_LOCAL` to disable external input. Change
the mask between calls on the single rendering thread. Capture overwrites
the canvas. To combine sources, import one stable frame, draw the local
or remote overlays and present. Reapply overlays on each new capture.
The buffers must be disjoint. The source stride counts bytes; canvas
stride and capacity count **16-bit words**. Do not modify a source while
the importer is reading it.

## Build the board pair

Set the same `mode` for both commands. Start with `remote` to test SPI
and touch independently, then `capture` for the parallel bus.

```sh
mode=both  # remote, capture or both
make -C examples/display/nucleo CUBE=/path/to/STM32CubeF7 "$mode"
idf.py -C examples/display/p4 -DFCM_INPUT="$mode" build
```

- **NUCLEO-F746ZG:** Requires GNU Make, `arm-none-eabi-gcc` and
  [STM32CubeF7 v1.17.4](https://github.com/STMicroelectronics/STM32CubeF7/tree/v1.17.4)
  with `Drivers/CMSIS/Device/ST/STM32F7xx` initialized. For a fresh copy:
  `git clone --depth 1 -b v1.17.4 --recurse-submodules=Drivers/CMSIS/Device/ST/STM32F7xx --shallow-submodules https://github.com/STMicroelectronics/STM32CubeF7.git`.
  Program `examples/display/nucleo/build/<mode>.elf` through ST-LINK.
  The example uses the 16 MHz HSI reset clock, system SRAM beginning at
  `0x20010000`, and leaves data cache off. If you enable caching in your
  application, clean the LTDC buffer before scanout and synchronize swaps
  to blanking. The test pattern is static.
- **Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3:** Activate
  [ESP-IDF v5.5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32p4/get-started/)
  first. The component manager downloads the locked dependencies, including
  Waveshare's 1.0.2 board support package, on the first build. The package
  requires IDF 5.5.5 or newer; use a path without spaces. Before flashing,
  [check the actual revision](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-4.3/FAQ).
  IDF defaults to rev 3.1–3.99. For rev 3.0, change the minimum revision
  in `idf.py -C examples/display/p4 menuconfig`. For rev 0.x or 1.x,
  first select **ESP32-P4 revisions <3.0**, then set the minimum. Rebuild
  after changing this setting. Keep PSRAM and RGB565 enabled. Preserve
  any factory firmware you need. With the right port selected, run
  `idf.py -C examples/display/p4 -DFCM_INPUT="$mode" -p PORT flash monitor`.
  Never force a revision mismatch.

The board examples use the MIT-licensed display module. Vendor
SDKs, startup code, drivers and libraries carry their own licenses.
Review their redistribution terms before shipping firmware.

## Proposed connections

Check the exact board revisions, header orientation and pin functions
against [ST's MB1137 manual](https://www.st.com/resource/en/user_manual/um1974-stm32-nucleo144-boards-mb1137-stmicroelectronics.pdf)
and the [Waveshare 40-pin diagram](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-4.3#pinout-definition).
Power down to wire. Use short 3.3 V logic connections and common ground
(for example CN12-20 to header 26). Power the boards separately. Leave
the power rails disconnected from each other. Avoid driving an unpowered
board. Connect only the groups you have configured. Use a dedicated SPI
bus. The P4 numbers below are GPIOs, followed by the physical header
positions in parentheses. Use Waveshare's numbering on this board.

| SPI, mode 0, MSB first, 1 MHz | Nucleo port (Morpho) | P4 GPIO (header) |
| --- | --- | --- |
| SCK → | PC10 (CN11-1) | 28 (16) |
| MOSI → | PC12 (CN11-3) | 29 (20) |
| MISO ← | PC11 (CN11-2) | 30 (22) |
| CS, active low → | PB12 (CN12-16) | 31 (24) |
| READY ← | PE12 (CN12-49) | 32 (31) |

| LTDC → DVP | Nucleo port (Morpho) | P4 GPIO (header) |
| --- | --- | --- |
| D0, least significant | PE5 (CN11-50) | 46 (35) |
| D1 | PE6 (CN11-62) | 47 (37) |
| D2 | PA6 (CN12-13) | 48 (39) |
| D3 | PE11 (CN12-56) | 49 (32) |
| D4 | PB10 (CN12-25) | 50 (34) |
| D5 | PB11 (CN12-18) | 51 (36) |
| D6 | PC7 (CN12-19) | 52 (38) |
| D7, most significant | PD3 (CN11-40) | 5 (11) |
| PCLK | PE14 (CN12-51) | 2 (8) |
| DE | PE13 (CN12-55) | 3 (12) |
| VSYNC | PA4 (CN11-32) | 4 (14) |

## Bench checks

1. **SPI:** Look for `Waiting for SPI` before starting the M7. Check for
   READY going high and 512 clock pulses per CS assertion. The M7 sends
   the scene again after a timeout or invalid touch reply. Touch each
   corner: the marker should follow the contact in landscape coordinates.
2. **Video:** The M7's L8 lookup table copies each `RRRGGGBB` byte onto
   LTDC G0–G7. The P4 uses LCD_CAM DVP with no XCLK output. Look for a
   nominal 3 MHz clock, 480 clocks per line, 400 active clocks, 260 lines
   per frame and 240 active lines. Verify that data is stable on rising
   PCLK, DE is high during pixels and VSYNC pulses high during blanking.
   ST inverts DE at the output; IDF inverts VSYNC at the input. Compare
   the white/yellow/cyan/green/magenta/red/blue/black bars and bottom ramp
   with `capture.ppm`.
3. **Both:** Check for the `RGB332 / 400x240` label and for `PRESSED`
   while touching the panel. The P4 waits for a capture before raising
   READY and for `PRESENT` before advancing. A missing link can hold the
   last image. Incoming frames are discarded when both buffers are busy.

ESP-IDF 5.5.5 reports the configured size even for short RAW8 captures.
One P4 pulse counter checks for 96,000 rising edges with DE high between
frame boundaries. The firmware skips the first transfer and rejects a
wrong count. Check the monitor for timing errors. Equal counts cannot
detect swapped wires, shifted rows or corrupt pixel values.

The M7 uses 96,000 framebuffer bytes in `capture` and `both`, zero in
`remote`. The P4 uses a 768,000-byte RGB565 canvas and a separate
768,000-byte MIPI-DSI scanout buffer in PSRAM. Capture adds two 96,000-byte
application buffers and one driver discard buffer of the same size.
`PRESENT` waits for the DMA copy to release the canvas. The copy can
overlap panel refresh, so moving images may tear.

On a rejected SPI transaction the P4 keeps the previous LCD image and
discards the batch through the next valid `PRESENT`. A damaged `PRESENT`
can therefore cost another frame. `both` starts the next overlay with a
fresh capture. In `remote`, include a full-screen fill in the next complete
redraw to replace all partial writes. The Nucleo example does this every
frame. Protocol 1 cannot detect a transaction that never arrives.

## Protocol 1

Use one 64-byte packet per CS assertion. Wait for READY high before CS
and READY low after releasing CS. No struct packing or host byte order
assumptions. All 16-bit fields are little-endian. The return packet is
a touch snapshot sampled before the command batch. It carries no
acknowledgment. A transport that loses data must provide its own retry
or periodically redraw the scene.

| Offset | Meaning |
| --- | --- |
| 0–3 | `F`, `C`, version `1`, opcode |
| 4–13 | Five unsigned 16-bit fields: X, Y, W, H, RGB565 |
| 14–61 | Up to 48 payload bytes; zero unused bytes and fields |
| 62–63 | CRC-16/IBM-3740 of bytes 0–61 (0x1021, initial 0xffff, no reflection or final XOR) |

1. Fill: X, Y, W, H, RGB565.
2. Pixels: X, Y, W = 1–24, H = 1; W RGB565 words.
3. Text: X, Y, W = 1–48 bytes, H = integer scale, RGB565; printable ASCII.
4. Terminal: W = 1–48 bytes; raw payload for the optional callback.
5. Present: flush the current canvas.
6. Touch (return only): logical X, Y; W = 0 released or 1 pressed.

Malformed and out-of-bounds commands fail before drawing. Valid commands
update the canvas immediately. `PRESENT` exposes the result to the driver;
there is no transaction rollback. The checksum detects transmission
errors. Use the protocol on a trusted link.
