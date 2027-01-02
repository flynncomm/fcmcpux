# FCMCPUx

**FLYNNCOMM: Master Control Program User Experience**

FCMCPUx is an [MIT-licensed](LICENSE) C11 framework for building native
instruments and consoles. Run a C scene on Android and macOS, or use
the five-panel layout, terminal model and cached raylib
renderer together or independently. The [portable display module](#embedded-displays)
also works without a graphics library or an OS. The public headers work from C++.
See [Footprint](#footprint) for measured code sizes, memory use and downloads.

| Start here | What you'll need |
| --- | --- |
| [Build an instrument in Studio](#run-studio) | macOS or Linux, a C11 compiler, Python 3.9+ and a browser for interactive preview |
| [Build a standalone application](examples/display/README.md#standalone-applications) | The same C project, plus Xcode Command Line Tools for macOS or the Android toolchain for ARM64 |
| [Make a console](#create-your-first-console) or [embed the SDK](#embedding) | macOS and Xcode Command Line Tools; source builds also need Git and Python 3.9+ |
| [Download a tested kit](#sharing-and-upgrading) | Public release archives and checksums, or build locally |
| [Try the terminal API](tools/starter/README.md#try-the-terminal-without-a-window) | A generated or unpacked macOS starter; the example runs without a window or shell |
| [Run the live terminal](#run-the-live-terminal-on-macos) | A macOS desktop; this starts a Bash login session |
| [Simulate an embedded display](examples/display/README.md#try-the-displays-without-a-board) | A C11 compiler; the simulation works without a board |
| [Install Observatory on Android](#install-observatory-on-android) | An ARM64 phone running Android 8.0 or later |
| [Run the checks](#checks) or [compare terminal engines](docs/terminal.md) | The source checkout; only the optional engine needs a local fcmcpvterm clone |

For a source build, start in a directory where Git can create `fcmcpux/`:

```sh
git clone https://github.com/flynncomm/fcmcpux.git
cd fcmcpux
```

Run the commands below from this directory unless a section says otherwise.

## Run Studio

From the checkout or the unpacked [display kit](examples/display/README.md#using-the-source-kit),
run `./fcm test --frames 30`. Look for `PASS: Meter / 30 frames`. This
compiles and renders offline without a window, desktop libraries or Android
tools. Use `CC=clang ./fcm test --frames 30` to select Clang explicitly.

Run `./fcm dev` for a local preview. Drag the dial to change the trace.
Choose **Inspect** and click the dial to find the `Gain` region in C.
Stop Studio with Ctrl+C. To start editing your own instrument in a new directory:

```sh
./fcm new ../meter
./fcm test --app ../meter --frames 30
./fcm dev --app ../meter
```

Edit `../meter/app.c` and save. Studio recompiles in the background and
retains compatible state. Only open trusted projects: Studio runs their
native code and any enabled Python adapter with your permissions.
The [Studio guide](examples/display/README.md#your-first-instrument)
covers `fcm.json`, input, recording, replay and the optional ARM64 test APK.
Studio is included in the portable display kit and works offline.

### From a scene to an app

To give a new project its own identity, choose a reverse domain you own.
The generated smoke test exercises Hold, Gain and Theme. Run it at the
Studio size and at a phone aspect ratio:

```sh
./fcm new ../lab --id org.example.lab --name "Lab Meter"
./fcm doctor --app ../lab
./fcm editor --app ../lab
./fcm test --app ../lab --scenario ../lab/smoke.json
./fcm test --app ../lab --scenario ../lab/smoke.json --viewport 390x844 --out portrait.png
```

On a Mac, `./fcm build --app ../lab --target macos` creates a locally
signed `../lab/build/macos/Lab Meter.app`. With the
[Android tools](examples/display/README.md#build-and-run),
`./fcm build --app ../lab --target android` creates an independently
installable development APK. See [standalone applications](examples/display/README.md#standalone-applications)
for signing, versioning, layout and saved state. `./fcm build` without
a target keeps the shared Studio identity and USB preview.

## Install Observatory on Android

[Observatory](https://github.com/flynncomm/fcobservatory) is a separate
application built with FCMCPUx. Its signed
[1.1.1 APK](https://github.com/flynncomm/fcmcpux/releases/download/observatory-v1.1.1/Observatory-1.1.1-arm64-v8a.apk)
and [release notes and checksum](https://github.com/flynncomm/fcmcpux/releases/tag/observatory-v1.1.1)
remain here. Follow the [installation guide](https://github.com/flynncomm/fcobservatory#install-the-signed-apk)
and update in place to keep your settings.

**Moving from `examples/observatory/`?** Use the
[standalone checkout](https://github.com/flynncomm/fcobservatory#run-from-source)
for the scene, catalogs, tests and Android builds. Run `./fcm dev` and
`./fcm build` there. In FCMCPUx those commands use Meter and the generic
Studio test app. FCMCPUx builds and tests independently of Observatory.

## Create your first console

From this checkout on macOS with Xcode Command Line Tools, Git and Python
3.9+, choose a **new** project directory:

```sh
make -s -j4 new APP=../my-console
make -C ../my-console run
```

Type in the center panel, hover over the other panels and resize the window.
**Esc** closes it. The starter opens no shell. Change the greeting in
[`main.c`](tools/starter/main.c) and rerun the second command.

The first build downloads pinned sources. The generated project builds
offline with the Mac's command line tools. Its [starter guide](tools/starter/README.md)
includes a small C program that reads a terminal view and captures replies.
No global installation is required.

| From the framework checkout | Result |
| --- | --- |
| `make help` | List commands, even without a working compiler. |
| `make doctor` | Check the toolchain and cached sources offline. Use `make doctor-json` for automation. |
| `make -C ../my-console check` | Verify the SDK and test your app without opening a window. |
| `make -C ../my-console bundle` | Build and verify `../my-console/build/Console.app` for local use. |
| `make -j4 update APP=../my-console` | Replace only the project's managed `fcmcpux/` folder. |
| `make -j4 sdk` | Build the [drop-in SDK](#embedding) for an existing project. |
| `make -j4 check-sdk` | [Package and test](#sharing-and-upgrading) the standalone starter offline once dependencies are cached. |

See [AGENTS.md](AGENTS.md) for the maintenance workflow and
[NOTICE.md](NOTICE.md) for third-party terms.

## Embedded displays

Use **remote** for drawing commands over SPI, **capture** for parallel
RGB332 video, or **both** to add graphics over captured frames. Local
drawing stays available in all three modes. Try them offline without a
window, board or desktop dependencies:

```sh
make test-display demo-display
make display-kit
```

The demo writes `build/remote.ppm`, `build/capture.ppm`, `build/overlay.ppm`
and `build/s3.ppm`. To share the [portable source kit](examples/display/README.md#using-the-source-kit),
send `build/fcmcpux-display.tar.gz` and its `.sha256` file. The macOS SDK also
exports [fcmcpux_display.h](include/fcmcpux_display.h), the optional
[software canvas](include/fcmcpux_canvas.h) and the [widget and input
layer](include/fcmcpux_stage.h).

The [board guide](examples/display/README.md) covers embedding, the wire
protocol, build commands and proposed connections for the NUCLEO-F746ZG
and Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3. The separate
[ESP32-S3 RAM test](examples/display/README.md#esp32-s3-ram-test) runs
the renderer without an OS or flash programming. Its optional panel test
targets the Waveshare ESP32-S3-Touch-AMOLED-1.8 V1 and V2. The firmware
examples have been cross-compiled; physical operation still needs bench validation.

The [Android sample](examples/display/README.md#android-touchscreen) turns an
ARM64 phone into an interactive 800 × 480 display. Try the four demos on
the phone or stream commands and RGB332 frames from a computer over USB
or a trusted Wi-Fi network. `make -C examples/display/android check` tests
the C sender and receiver offline, without Android tools.

The optional [Android Showcase](examples/display/README.md#android-showcase)
adds a touch-driven Box2D playground, a live btop++ monitor of the Mac,
and a USB video and control adapter for a local Freedoom IWAD. The four
original demos are under **Display tools**. The core and regular APK
build without any of the showcase dependencies.

## Included examples

The two larger macOS examples target the [single-shell edition of eDEX-UI][reference].
[Input Lab](#build-and-try-input-lab) is a scratch pad. The optional
[live terminal](#run-the-live-terminal-on-macos) runs one interactive Bash
shell. Both display local system information, a file browser and a touch
keyboard. These examples are still prototypes.

![FCMCPUx Input Lab with cyan glass panels, the FLYNNCOMM logo, live instruments, skyline, globe and keyboard](assets/input-lab.png)

The five panels share stepped cyan rails and angled highlights. A faint grid
sits behind the instruments and files.
Amber chevrons flag warnings such as **PASTE REJECTED**; cyan notices confirm
actions such as **COPIED**. The frames, reflections and key faces are drawn
from geometry at the current window size.

On macOS both examples use **Share Tech** for instruments, headings and keys,
**Share** for action labels and file names, and **Share Tech Mono** for the
terminal grid. Core Text loads the bundled files directly. No system font
installation is needed. The custom clock numerals keep their fixed spacing.

The **GRID** skyline maps the current directory. Each tower represents one
immediate subfolder. Its lot number links it to the file panel. Taller towers
contain more items by default. Hover over a tower to see its name and count.
Input Lab maps the launch directory; the live terminal follows Bash.

The city stays anchored to the bottom of the text area. Output scrolls over
it in both examples. The city stays in place through scrollback,
cursor changes and alternate-screen programs. Only the default background is
transparent. Explicit colors, inverse video, block cursors and selections
cover the city wherever they appear. Click **GRID** in the center header
to switch to a plain background or bring the skyline back.
[See a full screen of synthetic terminal output.](assets/grid-output.png)

The left panel shows the [FLYNNCOMM logo](assets/grid/flynn-logo.png),
local time, per-CPU load, wired memory, process count and frame intervals. Both examples
load the logo from disk at startup. The globe uses a local land mask and makes one turn every 45
seconds. Its meridian readout follows the center of the view. No location
lookup or network request is involved. **LINK RX** and **LINK TX** show
the combined receive and send rates on active Ethernet-type interfaces,
including Wi-Fi on macOS. The readings use local OS counters.

## Build and try Input Lab

Tested on Apple silicon with macOS, Xcode Command Line Tools, Git, Python 3.9+,
Perl and GNU Make. The first build fetches the Clay and raylib revisions pinned
in the [Makefile](Makefile) into `.deps/`. Build products stay in `build/`.

```sh
make -j4
make run
```

Type or click the on-screen keys. **F1** fills the grid with a test pattern,
**F2** scrolls one row, **F3** clears the buffer, and **Esc** exits. Resizing
can crop text. Input Lab accepts printable ASCII, opens no shell or PTY,
and never executes typed text.

The default terminal and model tests also fetch libvterm. Each dependency must
match its pinned Git revision. The build checks raw file contents and
executable bits against the Git tree, including files marked unchanged in
the index. It rejects linked checkouts and extra files, with an exception
for seven ignored raylib objects left by older builds. Those objects are
never linked. A failed download stays in a separate
`.attempt.*` directory; retry the command to start a fresh attempt. If a
checkout has local edits, preserve it under another name outside `.deps/`
before retrying. The build does not reset dependency checkouts.

Each recipe stages its output beside the destination and publishes it by
rename. Missing dependency lists trigger a rebuild. Archives start empty
so removed members disappear. Changing the toolchain, SDK or flags retires
previous objects and binaries under `build/previous.*`. Beside each patched
source the build records the exact input in an `.applied` file. Changing or
restoring a patch rebuilds its consumers even with an older timestamp.
The compiler reads a copy of the public headers in `$(BUILD)/public`.
Each `.d` file records the object digest and the public headers it used.
The terminal wrapper and engine objects also record the private headers
selected by their build profile. Those paths take precedence over `CPPFLAGS`;
an unexpected or missing engine header stops compilation.
Restoring a header with its old timestamp rebuilds its consumers. The SDK
archive records its own digest, header digests and linked patches at creation. Assembly
checks the bytes going into the kit against that record, even after a
partial rebuild. A missing or shadowed SDK header dependency stops the build.
Development-only patch edits leave the shipping objects in place. Use separate
`BUILD` directories for concurrent configurations. Project and `APP` paths
can contain spaces; use a relative `BUILD`
value without spaces. On Apple's GNU Make 3.81, Python checks for edits
within the same second as the preceding compilation.

## Run the live terminal on macOS

The default console uses patched libvterm. For a headless check run
`make test-terminal`. The [fcmcpvterm development build](#fcmcpvterm-development-build)
has its own executable and separate resize and text-width behavior.

```sh
make -j4 build/terminal  # Build without starting a shell
make terminal           # Start the console
```

**This runs real commands as your user.** The console draws a frame, waits
for keyboard focus and checks that macOS reports at least part of the
window visible. It then starts `/bin/bash --login -i` in a native
pseudoterminal (PTY). Normal Bash startup files apply. The shell inherits
the launch directory.
Covering the window later keeps the session alive. Type `exit` or close
the window to end it. **Closing the window can terminate the foreground
job.** The console signals the PTY's foreground group before closing the
master. A separate job gets 250 ms to handle `SIGHUP` before escalation
to `SIGKILL`. The console then closes the PTY and waits for its own Bash
child, with a 500 ms grace period per signal. Detached and background
jobs can outlive the window.

- Use the physical keyboard or click the on-screen keys. Escape goes to
  the program. On-screen Shift, Ctrl and Alt apply to the next key.
- Scroll over the terminal or press Shift+Page Up / Page Down to browse
  up to 1,500 saved rows. Typing returns to live output. Alternate-screen
  programs have no scrollback. Resize updates the same PTY. The default
  console can crop long lines when the grid narrows.
- The read-only file panel and skyline follow `cd`. Click a folder or
  **Up** to explore independently, or right-click a tower to browse its
  folder. No file action writes to the PTY. [How to read the city](#reading-the-grid-city).
- The bottom strip shows the shell PID, grid dimensions, history position
  and last nonzero repaint. The right panel plots bytes from Bash in cyan
  and bytes sent to Bash in amber. Each direction has its own scale.
- Drag across cells to select. **Ctrl+Shift+C** joins soft-wrapped rows,
  including those in scrollback, and preserves explicit line breaks. With
  nothing selected it shows **NO SELECTION**. **Ctrl+C** still sends the
  terminal interrupt. Typing, scrolling, new output and resizing clear the selection.
- **Ctrl+Shift+V** sends a single line of UTF-8. Control characters, line
  separators, malformed text and pastes above 65,524 bytes are rejected.
  Bracketed paste follows the foreground program's mode. Check what you
  paste: interactive programs can act on a single character. **INPUT FULL**
  means an action or reply did not fit the 65,536-byte queue.
- **Ctrl+Shift+P** hides on-screen key hints and the console's composition
  overlay. This is a manual toggle, including at password prompts.
  Terminal echo, the system candidate window, clipboard contents
  and saved output are unaffected. **F11** toggles the window size.
  Unimplemented app shortcuts show **UNAVAILABLE**.
- When an input method is composing text, the console shows the pending
  line at the cursor, with an amber caret or selection. A long line shifts
  left to fit. With the cursor hidden or in scrollback, the anchor is the
  bottom left of the grid. Return can confirm a candidate without also
  submitting a command. Losing focus cancels a pending composition.

This version targets a 2× display and an EN-US keyboard. Local tests
exercise GLFW callbacks and on-screen presses with a private clipboard
fixture. On a GitHub-hosted Mac, a separate test uses the system pasteboard
to copy `中` and a decomposed `é`, check bracketed paste byte for byte and
reject a multiline string. The [Cocoa client test](tests/marked.m) sends
synthetic compositions directly to GLFW. The [local patch](tools/glfw/cocoa_window.m.patch)
tracks UTF-16 ranges and returns the terminal cell in screen coordinates
to AppKit. It rejects malformed UTF-16 and checks space for a whole commit
before delivering character callbacks. Confirmed marked text survives a
held Control or Command key. Candidates containing control characters
or reserved Cocoa function keys are rejected as a unit. Tests cover both
sides of each modifier and 37 queue boundaries across four strings.

The display tests use 1× and 2× OpenGL viewports on one Retina Mac.
Physical keyboards, live input methods and their candidate windows, dead
keys, a physical 1× monitor and transitions between displays still need
validation. Terminal mouse reporting, ligatures, full Unicode shaping,
theme switching and theme-by-theme comparison remain open.

## Reading the GRID city

![The examples tower selected above its matching folder and measured item count](assets/grid-city.png)

Hover over either a folder or a building to highlight the pair. The header
and file footer show the measurement. Long names scroll in the footer.
The file panel shows control characters and directional overrides as
`\uXXXX` and invalid UTF-8 bytes as `\xXX`. Very long paths are compressed
horizontally to keep their suffix visible in the scrolling detail.
The header shows the current range when there are more than 32 folders.
Scroll the file panel or point at a folder to switch pages. Each page has
32 numbered lots, running left to right across the central avenue. New
pages start in file order. On a refresh, folders that remain on the same
page keep their positions even if their neighbors change. Tower widths
adapt to empty lots. The browser remembers 16 pages in memory. Crossing
a page boundary, evicting a page or restarting can change the assignment.
Files, symbolic links and **Up** have no towers. A folder with no visible
subfolders leaves the horizon clear.

| Control | What it measures |
| --- | --- |
| **ITEMS** | Number of immediate entries in each folder, including hidden children. Uses macOS directory metadata. Unavailable counts are marked in amber. |
| **TREE BYTES** | Sum of logical lengths of regular files under each folder, including hidden descendants. Each hard-linked name counts separately. Symbolic links are skipped. |
| **REFRESH** | Rescan the displayed directory in the current mode. Use this after changing a file deeper in a tree. |
| **STOP** | Cancel a pending scan and keep the previous listing. An in-progress filesystem call can still finish in the background. |
| **FOLLOW BASH** | Return the browser to the last verified Bash directory. This only changes the browser. |

Each unit uses a fixed scale. Empty folders get a small base. The first
half of the rise covers 0–16 items or 0–1 MiB. The second half reaches
the largest 32-bit count or 64-bit byte total. Both halves use the logarithm
of one plus the measurement. This keeps the same value at the same height
as its neighbors change. Use the exact number for small differences.
A folder's name determines its facade. **PARTIAL** marks a byte count
when access fails, a device boundary
or the 48-level depth limit stops traversal, or the sum would overflow.
Byte totals describe the names encountered during the walk. They can
change while files are being written and differ from allocated disk space.

**Ctrl+Shift+H** toggles hidden entries and returns to **ITEMS**.
**Ctrl+Shift+L** switches between icons and a list. Folder navigation
returns to **ITEMS**. The terminal checks Bash's working directory, listing
changes and displayed item counts in the background every 500 ms. Manual
browsing lasts until the next observed shell directory change. An amber
**BROWSING** strip shows Bash's path separately when the browser is
elsewhere. If the shell path is unavailable, the strip says so and hides
**FOLLOW BASH**. The observer checks the directory's device and inode
against the kernel's record for Bash. A scan checks that identity again
on the opened directory before listing it. Right-click browsing only works
within a tower's outline through transparent cells on the main screen.
Left-drag selects text.

**TREE BYTES** is a snapshot. A change to the listed directory marks it
**STALE**. Changes deeper inside a tree can go undetected. Recursive
measurement always needs an explicit request. While a scan runs or if it
fails, the previous successful listing stays visible. If the displayed
folder temporarily disappears, **CANNOT OPEN** clears when the observer
can read it again. A failed navigation still needs a successful scan.

## Checks

For a first pass on macOS, run `make -j4 check strict desktop-tests check-sdk`.
This builds the window tests and runs the headless and packaged SDK checks.
The optional [development engine tests](docs/terminal.md#run-both-profiles)
run separately. Reserve `make check-desktop` for a focused 2× desktop.

| Command | Check |
| --- | --- |
| `make -j4 check-sdk` | Verify the display source kit, macOS starter archive, native linkage, local app signing and safe SDK updates. No window or PTY. |
| `make test-display` | Check packets, touch, capture, rotated and padded buffers, overlays and P4 recovery after a damaged command. No board or downloads. |
| `make test-tools` | Check backup drive selection, copy verification and package rollback with offline fixtures. No research data or external drive needed. |
| `make test-stage` | Check contact capture, drag, release, frame reuse and Inspect on centered and scaled viewports. No desktop dependencies. |
| `make test-canvas test-studio` | Test the canvas, controls, USB transport, live editing, inspection, scenarios, replay and native scene runtime. Includes `test-stage`. No phone or browser. |
| `python3 -B tests/studio_android.py` | Build, sign and inspect separate development and release APKs twice with disposable keys. Requires the [Android tools](examples/display/README.md#build-and-run). No device access. |
| `make -j4 check strict desktop-tests` | Run headless tests and strict Apple Clang checks; build the window tests without launching them. |
| `make -j4 check-desktop` | Run the headless and window suites in sequence on a 2× Mac. Keep each window focused. The fault tests deliberately log initialization errors. |
| `make smoke-input` | Check Cocoa composition and marked pixels at 1× and 2×, 201 reference key cases, 32 foreground colors, clipboard fixtures, directory navigation, measurement, refresh and labels. No shell. |
| `make smoke-live` | Follow Bash into `assets` and back, verify alternate resize, Copy and interrupt, then test close with foreground `cat`, a separate job that ignores `SIGHUP`, and post-fork setup failure. |
| `make test` | Layout, hit testing, and changed cells in both default and portable builds. No window required. |
| `make smoke` | Opens two short-lived windows in sequence to compare partial and full redraws, exercise controls, and resize the preview. |
| `make smoke-grid` | Checks pixel centers, selection edges and padding in 1× and 2× viewports. At 2× also checks the logo, frames, warnings, scrolling, tower picking and heights, fixed skyline, contrast, solid backgrounds and cached versus full redraws. No shell. |
| `make test-terminal` | Checks UTF-8 and VT parsing, parser argument/fragment bounds and integer-safety regressions, key encoding, color, cursor, alternate screen, scrolling, REP work bounds and resize. No window or PTY. |
| `make test-vterm` | Runs libvterm's 42 upstream test files against the patched engine: 39 verbatim and 3 with explicit profile expectations for Unicode-6 width, 8-codepoint cells and xterm REP wrapping. Uses libvterm's Perl runner. Included in `make check`. No window or PTY. |
| `make test-fcmcpvterm` | Runs the model and allocation tests with the [development engine](#fcmcpvterm-development-build). Requires a local copy of fcmcpvterm on first use. No graphics, window or PTY. |
| `make -j4 fcmcpvterm` | Also tests copying after reflow and builds `build/terminal-fcmcpvterm` without starting a shell. |
| `make -j4 fcmcpvterm-compat` | Test the compatibility profile and build `terminal-fcmcpvterm-compat` and `btop-host-fcmcpvterm-compat`. Neither program starts. |
| `make -j4 compare-engines` | Run the shipping, modern and compatibility tests independently. Also check the recorded differences between modern and shipping behavior. |
| `make -j4 check-migration` | Run the same 42 upstream files on both fixed-row engines and require the shipping assertions on the candidate. Compare widths, combining characters, full views and replies directly against patched libvterm. |
| `make smoke-terminal` | Opens two windows in sequence on macOS. Each runs one interactive Bash with startup files and history disabled. Tests PTY ownership, resize, 12,000 numbered colored lines, typed edits, pixels, exit and close. Keep the test window focused. |
| `make smoke-wide` | Repeats the isolated Bash resize and output check at 1,856 × 1,130 logical pixels, with a 145 × 33 shell. Requires room for the window and focus. |
| `make benchmark` | Times cell comparisons on a 145 × 33 grid. Excludes drawing, shell I/O, and display latency. |

Tests that use assertions reject `-DNDEBUG` and Python optimization.
For the sanitizer suite on the same desktop:

```sh
make -j4 BUILD=build/san CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all" check-desktop
```

After fetching the three dependencies, `python3 -B tests/build.py
"build/Configuration checks"` runs the file-only fetch and build matrix
in a new directory. It keeps all controls; use a fresh name on each run.
`python3 -B tests/relink.py "build/Configuration checks"` then repeats
the sanitizer link 12 times, verifying the signatures and comparing the
entire executables. The [CI workflow](.github/workflows/check.yml) runs
SDK, headless, ThreadSanitizer, clipboard and Cocoa text checks on a hosted
Mac. The virtual Mac lacks an accelerated OpenGL pixel format. The 1× and
2× graphics checks and live PTY suite run on a manually selected desktop Mac.
An Ubuntu job tests the Android host protocol and physics, then builds and
verifies Display, Showcase, Studio and a standalone Meter project. Local test
keys and APKs stay on that runner.
The [board workflow](.github/workflows/boards.yml) cross-compiles three
Nucleo images, the S3 probe and panel, and three P4 modes for each of
three minimum chip revisions. It runs when those sources change or by
manual request. Wiring and panel behavior still require bench tests.

**P0 developer workflows.** Keep each of these checks passing in the
checkout and the portable kit:

| Priority | Acceptance check |
| --- | --- |
| P0.1 · Behavior | A label edit passes the [scenario](examples/display/README.md#test-a-gesture). A covered control fails its named tap. Disabling Hold fails the assertion and the recording on the press frame. |
| P0.2 · Android | Development and release IDs and certificates differ. Upgrades verify the previous APK and checksum, keep the signer and reject competing builds. |
| P0.3 · Runtime | Gestures work in landscape, portrait and square views. The clock starts at zero, resize cancels capture and compatible snapshots restore state. |
| P0.4 · macOS | The `.app` passes signature verification and runs `--check` after relocation. A compile error or stalled check leaves the working bundle intact. |
| P0.5 · Tools and controls | `doctor` and `editor` report missing files. Failed reloads keep the working scene. PNG export preserves inputs. Toggles and sliders respect capture and Inspect. |

On the hosted arm64 Mac, Apple's `ld-1167.5` produced two binaries from
the same 12 inputs. The direct call stub and 178 Objective-C selector
stubs switched between two pointers to `objc_msgSend`. The UUID and
signature also changed. Both hashes recurred with `-Wl,-reproducible`.
Resolving the `NSWindow` visibility getter through the Objective-C runtime
removed the duplicate import. Two hosted builds then produced one hash
across four original binaries and 48 relinks, half with the flag and half
without. The production link uses the default options.

Smoke failures now record the reason, visibility, focus, exposure, PTY
ownership and dimensions, byte counts and a non-consuming `waitid` result
**before** cleanup. A repeat lost focus after 5,000 verified lines. Bash
still owned the 78 × 16 PTY, with no exit observed. Only after cleanup did
the log show `SIGHUP`. An injected stop after 10,000 lines produced the same
shutdown status. A separate `exit 37` control reported that exit before
cleanup and preserved it for the reaper. The older interrupted stream
logged only the shutdown status, so its original stop reason remains unknown.

### Preserving local research

The private research directory lives under `.git/research`. A Git clone,
push or bundle of the project alone omits that directory. Keep the original
checkout. Do not publish the trial profiles, local paths or captures.

On the research Mac, `python3 -B tools/research.py` prints the entry count,
logical bytes and free space. After closing all experiments, use
`--copy /Volumes/NAME/NEW-DIRECTORY` with a new directory on a separate
external physical disk. Use a direct path and a filesystem that supports
private directories (mode `0700`) and Unix file permissions. The tool
checks all physical drives behind both volumes, including APFS backing
stores. It rejects shared drives, ambiguous storage, disk images, links
and nested mounts.

The copy checks SHA-256 on read-back, file lengths, permissions and empty
directories. It syncs files and directories and requests a final drive
flush on macOS. If copying fails, keep the original and retry in a fresh
directory. After ejecting and reconnecting the disk, use `--verify` with
the same path for a fresh comparison.

## Sharing and upgrading

Choose a package by what you want to build:

| Package | Build from the checkout | Inside the archive |
| --- | --- | --- |
| `fcmcpux-display.tar.gz` | `make display-kit` | `fcmcpux-display/` with `./fcm`, C sources, board projects and Android examples. Start with the [kit guide](examples/display/README.md#using-the-source-kit). |
| `fcmcpux-sdk.tar.gz` | `make -j4 package` on macOS | `fcmcpux-starter/` with `main.c`, a Makefile and the compiled SDK in `fcmcpux/`. Follow the steps below. |

Download the archive and its matching `.sha256` from
[FCMCPUx 0.5.0](https://github.com/flynncomm/fcmcpux/releases/tag/v0.5.0).
For Studio, place the two display files in an empty directory and run:

```sh
shasum -a 256 -c fcmcpux-display.tar.gz.sha256
tar -xzf fcmcpux-display.tar.gz
cd fcmcpux-display
shasum -a 256 -c SHA256SUMS
./fcm test --frames 30
```

For development builds, sign in to GitHub, open a successful `main` run
of [Native checks](https://github.com/flynncomm/fcmcpux/actions/workflows/check.yml)
and select **fcmcpux-display** or **fcmcpux-sdk-macos-ARM64** under
**Artifacts**. Unzip the download to get the `.tar.gz` and its `.sha256`.
With GitHub CLI, `gh run download RUN_ID --repo flynncomm/fcmcpux -n fcmcpux-display`
extracts the pair directly into the current directory. Replace `RUN_ID`
with the number from the run URL. Keep the run's commit ID with the pair.
If the artifact has expired, build the package from that revision.

`make -j4 package` creates `build/fcmcpux-sdk.tar.gz` and its `.sha256`
file. `make -j4 check-sdk` also unpacks it outside the checkout, compiles
C and C++ consumers, moves the signed app and tests upgrades. Share only
the archive and checksum from the same `BUILD`. Local `dist/` snapshots
can predate the checkout.
For both kits, the build keeps a hard link to the previous archive until
the new checksum is in place. If the checksum rename fails, the build
restores the previous archive. The two renames are separate operations:
wait for packaging to finish and verify the checksum before sharing.
The SDK requires a 1:1 canvas. Use a separate `BUILD` for
`FCM_CANVAS_2X` and adaptive canvas builds.

The hosted SDK targets Apple silicon. Check `architectures` and
`minimum_macos` in `fcmcpux-starter/fcmcpux/manifest.json` after extraction.
Get both SDK files from a trusted source and start in a directory without
an existing `fcmcpux-starter/`. Stop if the checksum fails.

```sh
shasum -a 256 -c fcmcpux-sdk.tar.gz.sha256
tar -xzf fcmcpux-sdk.tar.gz
make -C fcmcpux-starter check
make -C fcmcpux-starter run
```

The default macOS deployment target is 13.0. Override `MACOSX_DEPLOYMENT_TARGET`
when building for a different minimum. The starter inherits the SDK's
measured minimum from `fcmcpux.mk`.
Each `make bundle` stages and verifies a fresh app before replacing the
previous local build. It uses an ad hoc signature for testing. Set your
own bundle identifier, signing identity and notarization process for public
distribution.

Keep your application code outside `fcmcpux/`. From a newer framework
checkout run `make -j4 update APP=../my-console`, then `make -C ../my-console check`.
The updater checks the old SDK before replacement. If it finds edited,
extra or linked files, it stops. Save your changes separately before
restoring a clean SDK. Version the whole folder with your application or
save the old archive for rollback. You can also swap in the `fcmcpux/`
folder from a trusted package. Updates leave your app's `Makefile`,
`Info.plist` and sources alone.

**Upgrading to SDK 0.5.0:** clean and recompile all stage users, including
both the host and the app. The SDK keeps `APP_ABI` 3 and the `FcmStage`
layout introduced in 0.4.0. It adds `fcm_toggle` and `fcm_slider`. The
display kit adds standalone Android and macOS builds, gesture scenarios,
recorded control outputs and project diagnostics. Keep your old recordings:
Studio can replay their pixels. Record again to check control outputs.
Functions taking a stage use versioned link names;
use the same headers in every object and relink. Region IDs and button
labels can use up to `FCM_STAGE_ID_MAX` (255) bytes plus the terminator.
Longer names set `overflow` and receive no events. When upgrading from
before 0.3.1, also recompile users of `FcmTermView`.
Existing starter projects can copy the `bundle`
recipe and deployment settings from `tools/starter/Makefile` to pick up
the new packaging behavior.

**Studio projects:** The [separation of Studio and Observatory](https://github.com/flynncomm/fcmcpux/commit/fde78b7eec5ca6abad76197c03bb237b1236f82d)
kept version `0.4.0` and `APP_ABI` 3. For a hand-written `FcmApplication`,
change the frame callback's third parameter from `struct Weather *` to
`FcmServices *` and rebuild the host and scene together. The two-argument
draw function used by `FCM_APPLICATION` is unchanged. See the
[project descriptor and adapter instructions](examples/display/README.md#project-settings).

## Embedding

`make -j4 sdk` writes `build/sdk/`. Copy that directory as `fcmcpux/` in
your project. It contains public headers, one static archive, build metadata
and licenses. You can leave the example assets and the source checkout
behind. For GNU Make:

```make
include fcmcpux/fcmcpux.mk
console: main.c fcmcpux/SHA256SUMS
	$(CC) -std=c11 $(FCMCPUX_CPPFLAGS) main.c $(FCMCPUX_LIBS) -o $@
```

For `pkg-config`, add `fcmcpux/lib/pkgconfig` to `PKG_CONFIG_PATH` and
request `pkg-config --cflags --libs fcmcpux`. For other build systems,
`manifest.json` schema 1 provides `include` and `archive` paths relative
to the SDK, plus `graphics_ldflags` as an argument array. The SDK includes
the pinned Clay, patched libvterm and raylib with patched GLFW. Avoid
linking second copies. Keep `licenses/` with distributed applications.
`dependencies.libvterm` identifies the upstream revision. Starting with
0.3.2, `terminal.engine` names the linked engine and `terminal.patches_sha256`
identifies each linked terminal patch by file name and SHA-256 digest.
See [how to compare a package to a checkout](docs/terminal.md#verify-a-packaged-sdk).

Consumers using only display, layout or terminal APIs can omit graphics link flags. Try it
from this checkout after `make sdk`:

```sh
cc -std=c11 -Ibuild/sdk/include tests/consumer.c build/sdk/lib/libfcmcpux.a -o build/consumer
build/consumer
```

### Working directly with the source build

The source build keeps the libraries separate. `build/libfcmcpux.a`
implements the core, display and surface APIs. [fcmcpux.h](include/fcmcpux.h)
provides layout, picking, and changed spans. [fcmcpux_raylib.h](include/fcmcpux_raylib.h)
adds the render texture and a callback for painting a span. See the
[preview](examples/preview.c) for the lifecycle of both.
`fcm_surface_create` expects an opaque fill in every changed span.
`fcm_surface_create_layer` clears changed spans to transparent, accepts
ordinary straight-alpha drawing commands and stores premultiplied pixels.
Both skip unchanged rows. A repaint disables scissoring and leaves alpha
blending enabled in raylib's default mode. Drawing respects the destination
clip. Keep the callback inside its span and leave the render target, blend
mode and scissor state unchanged.

Use one UI thread. Clay lives in its own archive member. A host supplying
the same pinned Clay configuration links its implementation object before
`libfcmcpux.a`; avoid force-loading both. [Consumer checks](tests/consumer.c)
cover bundled and host-supplied Clay, with no graphics runtime.

### Embedding the terminal

Use [fcmcpux_terminal.h](include/fcmcpux_terminal.h) with the single SDK
archive. For a source build, link `build/libfcmcpux_terminal.a` followed by
`build/libvterm.a`. The [runnable starter example](tools/starter/README.md#try-the-terminal-without-a-window)
shows both directions of the byte stream. The model owns no process,
descriptor or graphics context.

1. Feed the program's output to `fcm_terminal_feed` in byte order. UTF-8
   and escape sequences can span reads. The write callback receives
   replies as well as encoded user input. Copy those bytes into the
   outgoing queue before returning. Keep all calls on one thread and
   never call back into the model from the callback.
2. Call `fcm_terminal_view` after processing input. Check for `NULL` before
   reading the view. Its pointers are borrowed until the next call on this
   terminal. Paint or copy the data before then. A view can show a partially
   written frame.
3. With raylib, pass `view->ids` and `columns * rows` to `fcm_surface_update`
   on one matching surface before `BeginDrawing`. IDs track appearance at
   each grid position. Invalidate the surface when changing fonts. For
   text selection across rows `y` and `y + 1`, omit the newline when
   `view->continuation[y + 1]` is true. Wrap flags can change independently
   of cell IDs. See [`selected_text`](examples/input.c) for wide glyphs and padding.
4. On resize, replace the surface when the grid changes. The model accepts
   2–2,048 columns and 2–1,024 rows. The example limits each backing dimension
   to 16,384 pixels; the graphics driver may impose a lower limit.
   If the resize fails and `fcm_terminal_failed()` is false, keep the old
   dimensions and request a fresh view. Destroy a failed model; it emits
   no more bytes.

The [live console](examples/console.c) owns the [PTY and child process](examples/session.c).
It needs exclusive responsibility for reaping its child. Its
[resize handler](examples/window.c) stages the new surface and attempts
to restore the previous PTY size if the model cannot resize.

## Library design

[Clay](https://github.com/nicbarker/clay) lays out the panels on resize.
Drawing and hit testing share the same pixel boundaries.
[raylib](https://github.com/raysan5/raylib) provides the window, input,
and drawing.

Clay treats the center grid as one rectangle. Each cell has a 32-bit ID
representing its appearance. The renderer finds the first and last change
in each row and repaints just that span. If every cell matches, it reuses
the texture without switching framebuffers.

The SDK and default console use patched [libvterm 0.3.3](https://www.leonerd.org.uk/code/libvterm/)
to parse escape sequences, maintain the screen and encode input. FCMCPUx
keeps the scrollback ring and changes the ID at each grid position when its
glyph, style, colors or cursor change. The renderer caches glyph masks in
a gray-alpha texture so one mask can serve multiple text colors. The
2,560 terminal slots use chained lookup and FIFO replacement. Adjacent
new masks share a texture upload. `FCM_DEFAULT_BG` in `FcmCell.style`
distinguishes the default from an explicit `#05080d`, even on erased cells.
The painter fills each run of matching solid backgrounds once and leaves
the rest transparent. The skyline and selection are composed separately,
so toggling **GRID** or extending a selection requires no glyph repaint.

[Local patches](tools/vterm/) apply only to build copies. Use the matching
engine archive: the private cell and pen layouts differ from upstream.
The engine decodes UTF-8 across PTY reads and applies designated character
sets to ASCII. A soft reset (DECSTR) keeps the current screen. A hard reset
(RIS) clears the primary screen, resets the cursor and saved attributes,
and preserves scrollback. Resetting or fully erasing the first row breaks
its soft wrap from history. Selective erase (DECSEL or DECSED) preserves
protected glyphs, including their combining marks and wrap boundaries.
Both engines retain cell protection when restoring rows from history. A
wide glyph can wrap one column early. Selective erase keeps the join
across that padding, including after widening. Overwriting either half
clears the abandoned half's style and protection.
Disabling autowrap cancels a pending wrap.
A wide glyph that cannot fit then leaves the last cell alone. Combining
marks can still join a glyph at the margin across separate reads.
The model uses legacy width ranges for the tested xterm.js Unicode 6
profile. Core Text shapes each cell independently, including fallback and
combining marks. The renderer uses canonical composition (NFC) for
multi-code-point glyphs and file labels. Terminal data, copied text and
filesystem names keep their original encoding. Cells hold eight code points; excess combining marks
replace the last slot with U+FFFD. Width changes crop active rows without
paragraph reflow. History retains its stored width until restored, and
an incomplete wide glyph is blanked at the edge. Erase Saved Lines frees
the history rows; it provides no secure-erasure guarantee. The repeat
character command (REP) follows the xterm/xterm.js glyph-count wrapping
profile. A work-credit budget refilled by input bytes bounds glyph and
bottom-scroll work per burst, so pathological repeat floods drop excess
repetitions instead of stalling the console.

Scrollback stores each cell's own inverse attribute. Global reverse video
(DECSCNM) applies equally to live, scrolled and restored rows.
The Tron profile resolves inverse video first, then maps bold displayed
ANSI foregrounds 0–7 to 8–15. Faint text uses
128/255 opacity. Blink is retained as metadata; the cursor animates.
Bold and italic are synthesized. Underlines may be single, double or curly.

The [directory browser](examples/dashboard.c) uses at most four reusable
workers per process: two scanners, one metadata observer and one Bash path
observer. Each queue holds one waiting request. New navigation supersedes
pending scans. If both scanners block, the newest request waits for a free
scanner. The window can still close and the independent observer can still
report a new shell path. The [instrument panel](examples/grid.c) rebuilds the
cached [skyline](assets/grid/horizon.fs) only when its visible towers
change. The shader softens bright reflections to keep the default text
legible. Application colors and faint text can have lower contrast.
The panel redraws the [globe](assets/grid/globe.fs) on 50 ms boundaries.
It samples macOS CPU tick counters every 500 ms and memory statistics
every 1.5 seconds. It reads 64-bit link counters every second and counts
processes every two seconds. A missing sample, counter reset or change to
the active interface list leaves the rate unavailable until the next valid
interval. Input Lab charts cell updates in place of PTY traffic. Per-process
rankings and individual network interface details remain open.

The live console sets a deadline for each frame on a 60 Hz clock. Between
frames, GLFW dispatches events until that deadline. If drawing overruns,
the clock starts again from the current time. After a completed 1–8 byte
write, the console checks the PTY for a reply with `poll` and a 1 ms
timeout. When several input chunks share a write, the first read can
arrive before the last reply. If the PTY runs dry after that read, the
console can use the remainder of the millisecond for one `pselect` call.
It skips that second wait when the terminal has a reply to send. The OS
can resume the process after the timeout. Idle frames, larger writes and
interrupted or partial writes skip both waits. Input Lab keeps raylib's
frame limiter.

On AArch64 with **Arm NEON**, the row comparison skips matching blocks of
16 cells. A portable C implementation handles other targets. Each optimized
routine must match the portable implementation and demonstrate a repeatable
speed improvement on real hardware.

### fcmcpvterm development build

The development console uses `flynncomm-llc/fcmcpvterm` v0.3.0, the
planned successor to the patched libvterm engine.
The default console, USB monitor, `make check` and SDK still use the
profile above. They work without access to the private repository.

```sh
make -j4 test-fcmcpvterm FCMCPVTERM=../fcmcpvterm
make -j4 fcmcpvterm
make -j4 fcmcpvterm-compat check-migration
```

`FCMCPVTERM` defaults to `../fcmcpvterm`. The first build imports the
pinned SHA-256 commit from that local Git repository. Later builds verify
the cached copy offline. The commands above stop before launching a shell.
Running either development console starts the same [Bash login session](#run-the-live-terminal-on-macos)
as `make terminal`. See the [engine guide](docs/terminal.md) for setup,
cache recovery, linking and compatibility checks.

Both engines share a [model test suite](tests/terminal.c). Choose the
fcmcpvterm profile at link time. The compatibility build uses the SDK's
fixed rows and eight inline scalars. The modern build enables grapheme
clusters and reflow. Both use four-argument scrollback callbacks.

| Behavior | SDK, default console and fcmcpvterm compatibility build | Modern fcmcpvterm console |
| --- | --- | --- |
| Text width | Unicode 6 profile | Unicode 18, including two-cell emoji clusters |
| Resize | Crop active rows; keep saved widths until restoration | Reflow wrapped primary lines including history; DEC double-width lines stay separate |
| REP on a 40-column grid (`A`, `CSI 100 b`, `Z`) | 101 A's, then Z | 40 A's, then Z |
| Existing wrap on an explicit line feed | Clear | Retain |
| Wide glyph at an occupied last cell with wrapping off | Keep the old cell | Clear the cell if the cluster does not fit |
| Numeric CSI parameters | 15 (slot 16 is treated as omitted) | 32 |
| Incomplete UTF-8 interrupted by SGR | Discard the unfinished lead byte | Emit U+FFFD before the style change |
| Return from `CSI ? 1049 h` after moving home on the alternate screen | Restore the cursor without the pending wrap | Restore the pending wrap too |
| Cursor position report in origin mode | Physical coordinates | Relative to the margins |
| Mode queries for 1049, 4 and 20 | Report private mode 1049 as unknown; ignore standard queries for 4 and 20 | Report the state of each mode |
| Foreground `CSI 38:2::11:22:33 m` | `#ff0b16` (legacy treatment of the omitted slot) | `#0b1621` |

All builds expose up to eight scalars per cell with U+FFFD in the last slot on
overflow. All report synchronized output (DEC mode 2026) as unsupported.
The mode query (DECRQM) `CSI ? 2026 $ p` returns `CSI ? 2026 ; 0 $ y`,
even after a request to set or reset the mode. Views reflect each write.
A host that needs an atomic frame must decide when to present it.

Only the modern profile permits applications to toggle grapheme clustering
with DEC mode 2027. With clustering disabled, combining marks still use
the full eight-scalar capacity. On a width change, it pulls at most 262,144 cells of a single
logical line back from history. FCMCPUx rewraps the remaining saved lines
and keeps the row containing the previous top-left cell in view. If that
cell returns to the live screen, the view follows the live screen. The
ring retains the newest 1,500 rows. The engine can evict long clusters
from its cache after 16,383 distinct long clusters; an evicted cell
retains six inline scalars.

`make fcmcpvterm` checks the right-hand column. See
[checking a candidate against the shipping profile](docs/terminal.md#check-shipping-compatibility)
before changing the default.

## Footprint

The code and memory measurements below describe SDK 0.3.1 at
[revision `fda2d6d`](https://github.com/flynncomm/fcmcpux/commit/fda2d6ddd92c8889fae20d13a978d6afec134bfc)
unless noted. For package sizes and commands to measure a current build,
see [source tree and downloads](#source-tree-and-downloads).

FCMCPUx's own modules compiled to **28,152 bytes of machine code**.
A program that filled one pixel through the display API linked 4,992 of
those bytes. Adding the canvas and a button brought that to 18,596 bytes.
Both programs linked only `libSystem` dynamically.

The macOS build targeted arm64 and macOS 13.0 with Apple Clang 21.0.0
and `-O2`. Sizes vary with the toolchain, target and APIs used.

### Framework and desktop SDK

The 16 files in `src/` and `include/` contain 2,011 lines including
comments and blank lines. Object sizes include constants, symbols and
relocations. The last column counts only the Mach-O `__TEXT,__text`
section. The source count includes the four-line `src/clay.c` wrapper;
the compiled Clay implementation appears separately in the SDK breakdown.

| Framework component | Source bytes | Object bytes | Machine code bytes |
| --- | ---: | ---: | ---: |
| Canvas, widgets and application interface | 30,288 | 20,560 | 13,604 |
| Terminal model | 17,966 | 9,616 | 4,860 |
| Layout, changed spans and cached surfaces | 14,667 | 10,048 | 4,696 |
| Portable display and touch protocol | 13,357 | 7,560 | 4,992 |
| **Total** | **76,278** | **47,784** | **28,152** |

The [desktop SDK](#embedding) bundles the framework and its dependencies
in `build/sdk/lib/libfcmcpux.a`. The linker selects individual object files.

| Static library contents | Bytes | Share |
| --- | ---: | ---: |
| raylib including GLFW | 2,455,072 | 85.02% |
| Clay | 180,024 | 6.23% |
| Archive index, headers and alignment | 126,416 | 4.38% |
| libvterm | 78,272 | 2.71% |
| FCMCPUx | 47,784 | 1.65% |
| **Total** | **2,887,568** | **100%** |

We compiled and ran each program below. Linker maps identify the code
drawn from the SDK, including dependencies. Executable sizes include
the program itself, data, file headers, alignment and linking metadata.

| macOS program | Machine code from SDK, bytes | Executable bytes |
| --- | ---: | ---: |
| Empty `main` | 0 | 16,848 |
| Display fill | 4,992 | 34,144 |
| Display, canvas and button | 18,596 | 52,368 |
| Terminal model and libvterm | 49,996 | 108,320 |
| Panel layout and Clay | 113,264 | 185,312 |
| [Combined headless consumer](tests/consumer.c) | 182,280 | 262,824 |

The [graphical starter](tools/starter/main.c) linked a 1,193,448-byte
executable. Its link map omitted raylib's audio and 3D model objects.
The locally signed `Console.app` totaled 1,253,244 bytes including licenses.

### Memory per instance

The portable display, canvas and stage use caller-owned storage and make
no heap allocations. On this build `sizeof(FcmDisplay)` was 64 bytes and
`sizeof(FcmStage)` was 2,464 bytes, including its 56-byte `FcmCanvas`.
With exact contact names in this checkout, the arm64 Mac measurement
is 2,720 bytes per stage, including the same 56-byte canvas.
Budget separately for pixels: a tightly packed RGB565 frame takes two
bytes per pixel, or 768,000 bytes at 800 × 480 and 1,296,000 at 1200 × 540.

For the desktop components we summed the requested sizes of live heap
allocations at each step. Clearing the terminal's history released
7,128,000 bytes. Destroying each instance released all remaining allocations.

| Desktop component and state | Live bytes requested |
| --- | ---: |
| Five-panel layout including Clay's arena | 5,785,448 |
| 99 × 20 terminal, empty | 308,933 |
| Same terminal with 1,500 scrollback lines | 7,436,933 |
| After clearing scrollback | 308,933 |

These counts exclude allocator overhead, graphics resources and other
process memory. See the [application measurements](#application-measurements)
for the physical footprint of the running console and its child processes.

### Source tree and downloads

The desktop SDK includes the native starter. The portable kit includes
Studio, Meter, the display examples and the Android test hosts. Both
archives exclude application catalogs, screenshots and signing identities.
These sizes were measured locally on macOS arm64 with Apple Clang 21.0.0
at [revision `fde78b7`](https://github.com/flynncomm/fcmcpux/commit/fde78b7eec5ca6abad76197c03bb237b1236f82d)
using SDK and display kit version 0.4.0. Documentation is part of the
archives. Toolchain and compression differences can also change file sizes.

| Package | Compressed bytes | Sum of unpacked file sizes, bytes |
| --- | ---: | ---: |
| `fcmcpux-sdk.tar.gz` with starter | 1,151,280 | 3,109,749 |
| `fcmcpux-display.tar.gz` | 124,067 | 383,492 |

To measure a current build on macOS, print each archive's compressed
and unpacked byte counts, then read `__text` for the portable objects:

```sh
make -j4 BUILD=build/footprint package display-kit
python3 - <<'PY'
from pathlib import Path
import tarfile
for path in sorted(Path("build/footprint").glob("fcmcpux-*.tar.gz")):
    with tarfile.open(path) as archive:
        print(path.name, path.stat().st_size, sum(f.size for f in archive if f.isfile()))
PY
wc -c build/footprint/sdk/lib/libfcmcpux.a
size -m build/footprint/display.o build/footprint/canvas.o build/footprint/stage.o
```

## GRID rendering measurements

An 8.5-point cell pitch puts alternate edges on half-points. Passing the
fractional pointer position to both selection and skyline picking removed
169,386 selection errors at 2×. At 1×, sampling the terminal layer half a
texel to the right also resolved ties between neighboring texels. The
panorama stays fixed. Across 78 × 16, 99 × 20 and 145 × 33 grids the final
read-back matched selection and stripe centers at all 1,430,877 sampled
1× positions and 5,723,508 sampled 2× positions, including row-end padding.
The initial 1× counts were 50,022 selection and 34,671 sampling errors.

On an Apple M4 at 2×, the default foreground had a measured minimum of **5.344750:1**
contrast against the skyline across four tested grids, from 78 × 16 to
145 × 33, including a short 145 × 14 grid. With the tower locator active,
the lowest ratio in the 1-, 2-, 7- and 32-folder fixtures was **5.208814:1**.
Cached updates matched full redraws in 100,389,828 pixel comparisons.
Across six scenes, 6,360,297 background samples stayed fixed while the
text changed. A separate grid of `M` glyphs had zero changes in 144,540
solid foreground pixels. These checks cover the default foreground;
programs can choose lower-contrast colors.

### Directory measurements and drawing

In a 300-frame window test with seven folders, `directory_update` took
a median **1.084 µs** on 290 ordinary frames and **6.500 µs** on nine
frames that scheduled a metadata check. The first update included a skyline
rebuild and took **3.119 ms**. The globe updated 101 times with no missed
50 ms intervals. All 120 retained chart samples matched the inputs. The
median frame time including the pacing wait was 16.666 ms; the longest
was 65.952 ms. This test used synthetic output and no shell.

Worker times below cover enumeration, measurement and sorting, excluding
thread creation, handoff and drawing. Each cell is the median of 25 scans
on local storage. The large fixture contained 1,024 regular files with
2,197,504 logical bytes.

| Directory | ITEMS | TREE BYTES |
| --- | ---: | ---: |
| Project with 7 visible folders | 21.625 µs | 1,762.208 µs |
| Fixture with 4,096 folders | 5,168.667 µs | 54,584.167 µs |

The cache drew 240 changed panoramas and skipped all 240,000 unchanged
calls. With **GRID** off, 100 changes required one redraw when re-enabled.
Median time per cache hit was 13.125 ns for seven towers and 34.209 ns
for 32, timed in groups of 1,000. A changed panorama took 687.854 µs and
657.521 µs respectively through GPU completion.

### Revised city versus the first directory skyline

Twelve alternating pairs of offscreen runs compared the two city designs
on a 99 × 20 terminal. Each run warmed up for 20 frames per case and
measured 100. Across 7,200 measured frames the two versions repainted
the same number of cells on each corresponding frame.

| Screen | Submission, µs | Process CPU, µs | Through `glFinish`, µs | Faster completion |
| --- | ---: | ---: | ---: | ---: |
| Prompt | 14.688 → 15.562 | 15.000 → 16.000 | 664.073 → 662.343 | 6/12 |
| Full, unchanged | 13.990 → 14.500 | 14.500 → 15.000 | 638.438 → 653.250 | 8/12 |
| Scrolling | 124.510 → 128.677 | 131.500 → 134.000 | 828.395 → 854.302 | 3/12 |

These are medians of run medians. The last column compares each pair
directly. **Scrolling regressed:** the median within-pair change through
`glFinish` was +6.646 µs. Both panoramas were cached. The test includes
terminal updates and composition, and excludes directory scans, parsing,
PTY traffic, instruments, frame pacing and display presentation.

We repeated the comparison in 12 alternating ABBA/BAAB blocks (48 runs,
14,400 frames). A is the first city and B the revised version. Each
block supplies two adjacent A/B comparisons and one identical-binary
comparison in the middle. All repaint counts matched. Scrolling completion
was faster with B in 8 of 24 pairs. The median signed difference was
+5.864 µs, with a median absolute difference of 59.105 µs between versions
and 46.584 µs between identical runs. Submission rose by a paired median
of 1.875 µs. The repeat confirms the direction of the median change;
run-to-run variation makes the size of the rendering cost uncertain.

### Earlier directory comparison

We alternated the fixed procedural skyline and the directory skyline in
12 pairs of 99 × 20 offscreen runs. Times are medians of run medians in
microseconds, with 20 warmup and 100 measured frames per case. Submission
includes the text cache update and drawing commands. Completion includes
`glFinish`. Both panoramas were already cached.

| Screen | Submission, procedural → directory | Completion, procedural → directory |
| --- | ---: | ---: |
| Prompt | 14.573 → 14.563 | 693.792 → 614.770 |
| Full, unchanged | 12.781 → 11.552 | 641.427 → 607.344 |
| Scrolling | 114.760 → 114.333 | 811.782 → 813.500 |

Scrolling completion improved in six pairs and regressed in six.
These results show no consistent scrolling speedup. The comparisons
exclude directory work, parsing, PTY traffic, instruments, frame pacing
and display presentation.

### Earlier fixed-background comparison

An earlier 12-pair run measured the change from hiding the procedural
skyline during output to keeping it fixed. It used the same grid size
and sampling procedure.

| Screen | Submission, previous → fixed | Completion, previous → fixed |
| --- | ---: | ---: |
| Prompt | 72.313 → 18.354 | 824.573 → 753.510 |
| Full, unchanged | 16.927 → 18.156 | 581.854 → 721.604 |
| Scrolling | 163.781 → 145.969 | 926.917 → 954.697 |

The previous renderer hid the city on full and scrolling screens. Keeping
it visible increased completion time in 9 of 12 pairs for each of those
cases. These measurements exclude parsing, PTY traffic, instruments, frame
pacing and display presentation.

## Application measurements

**No guessing. No estimating. Measure, always.**

### Native controls

Three separate experiments used four alternating pairs each on the M4.
Each run sent 60 timed characters during 12 seconds of colored output,
using a visible Bash and the native console's input and drawing paths.
Times below are medians of the run medians, or of the run 95th percentiles
where marked. The first draw is the submission that includes the numbered
reply. Composition includes drawing the terminal layer onto the window.

| Change | Measurement | Before | After | Improved pairs |
| --- | --- | ---: | ---: | ---: |
| Short-write poll | Callback to first draw | 17.340 ms | 0.369 ms | 4/4 |
| Short-write poll | Callback to first draw, p95 | 34.458 ms | 17.293 ms | 4/4 |
| Short-write poll | Scheduled key to composition | 35.341 ms | 16.891 ms | 4/4 |
| Frame deadlines | Frames in 12 s | 705 | 720 | 4/4 |
| Frame deadlines | Scheduled key to first draw | 12.699 ms | 11.569 ms | 4/4 |
| Frame deadlines | Scheduled key to first draw, p95 | 32.392 ms | 28.917 ms | 4/4 |
| Frame deadlines | Scheduled key to composition | 20.001 ms | 17.949 ms | 3/4 |
| Frame deadlines | Frame interval, p95 | 17.254 ms | 17.483 ms | 2/4 |
| Second read for joined input | Callback to first draw, p95 | 16.619 ms | 1.397 ms | 4/4 |
| Second read for joined input | Scheduled key to first draw | 12.504 ms | 8.817 ms | 4/4 |
| Second read for joined input | Scheduled key to first draw, p95 | 29.915 ms | 16.138 ms | 4/4 |
| Second read for joined input | Scheduled key to composition | 20.148 ms | 15.598 ms | 3/4 |
| Second read for joined input | Frame interval, p95 | 17.754 ms | 17.771 ms | 1/4 |

The three experiments used different revisions. Their changes cannot be
added together. In the deadline trials, 54 of 84 characters sent alongside
a batch request took over 10 ms from callback to first draw. None of 156
characters sent alone did. In the third experiment, 60 of 87 concurrent
requests exceeded 10 ms with a single poll. With the second read, zero
of 81 did. The second wait found more data 47 times. This is a fixed-rate
workload. A separate correctness test checks every line in batches of 1,000.

The second read has a cost when the first read already contains the whole
reply. Four alternating socket pairs covered 960 exchanges. For two queued
chunks with the reply already available, median pump time rose from
0.001146 to 1.257406 ms. The median paired increase was **1.256052 ms**.
With a silent foreground Bash, the final pump took medians of 0.002813,
1.143792, 1.143604 and 0.008459 ms for 0, 1, 8 and 9 bytes respectively
(30 samples each).

We also tried limiting the **second** wait to 125 µs. Across four alternating
socket pairs, median time for two chunks with a ready reply fell from
1.256354 to 0.163469 ms. The cost showed up on split replies. With the
second write requested after 125, 250 or 500 µs, the existing wait caught
40/40 tails in the same pump at each delay. The shorter wait caught 0/40
at each. Both received every byte within two pumps. In four alternating
live pairs the scheduled-to-draw median fell from 9.293 to 8.982 ms, but
callback-to-draw p95 rose from 1.391 to 1.433 ms and reached 16.185 ms in
one shortened run. The console retains the shared 1 ms deadline.

### Matched application workload

We alternated which application launched first in six pairs. Each launch
ran one visible Bash with the same fixed script, 240 numbered batches of
50 lines, one warmup reply and 60 measured replies. The test used a
1,920 × 1,173 logical viewport at 2× and Share Tech Mono at size 15.
Both terminals measured 145 × 33 cells, or 2,465 × 1,386 device pixels.
The [optimized eDEX-UI renderer][reference] ran in Electron with its
live dashboard. The native harness used the production terminal, PTY,
window timing and dashboard code. It injected test characters directly
into the character callback at frame starts. Electron received trusted
Chromium DevTools key events and used a renderer timer for batch requests.
Neither test measures physical keyboard or display latency.

#### Final six pairs: joined input and window visibility checks

Both applications checked focus and macOS window visibility before
starting Bash. The native harness also checked its window every frame;
Electron checked at every accounting sample. All 720 timed replies and
2,880 batches completed. The table reports medians across launches and
how often the native value was lower.

| Measurement | Electron | Native | Native lower |
| --- | ---: | ---: | ---: |
| CPU, percent of one core | 35.177 | 13.046 | 6/6 |
| Physical footprint, MiB | 664.655 | 403.775 | 6/6 |
| Scheduled key to callback | 1.500 ms | 8.350 ms | 0/6 |
| Callback to reply parsed | 0.400 ms | 0.146 ms | 6/6 |
| Callback to reply draw | 10.325 ms | 0.202 ms | 6/6 |
| Callback to reply draw, p95 | 27.400 ms | 1.246 ms | 6/6 |
| Scheduled key to reply draw | 11.875 ms | 9.046 ms | 6/6 |
| Scheduled key to reply draw, p95 | 28.650 ms | 16.023 ms | 6/6 |
| Batch request to parsed marker | 0.800 ms | 0.658 ms | 6/6 |
| Frame interval, p95 | 18.200 ms | 18.117 ms | 5/6 |

The native harness waited longer before delivering each scheduled key.
Its draw measurement ends when it submits the terminal texture update.
Drawing that layer onto the window took the native median from 9.046 to
13.174 ms after schedule, with p95 at 20.432 ms. The Electron measurement
ends at the xterm WebGL glyph draw. There is no equivalent Electron
composition timestamp in these trials.

All 360 native injections occurred at the first sampled frame on or after
their deadline. Waiting for that frame accounted for 99.830% of cumulative
schedule-to-callback time. The driver imposed that wait; GLFW can dispatch
real events between frames.

The machine was busy. One-minute load averages at launch ranged from
19.48 to 55.31 on the ten-core M4. The host CPU counters recorded zero
idle ticks during all six Electron intervals. Only Electron recorded
those host counters. Each application logged 720–721 frames per run
with no gap over 25 ms, 240–241 globe ticks and 24 CPU, 8 memory,
12 network and 6 process samples.

Four earlier attempts stopped when macOS reported the Electron window
occluded. Two stopped before opening a PTY. We retained the interrupted
trials and their unmatched launches separately. None enter either table.

#### Earlier six pairs: first read and frame deadlines

This series predates the second read and the additional native visibility
check. It also completed 720 timed replies and 2,880 batches. Host CPU
usage during the Electron intervals ranged from 24.23% to 34.48%.
The different host conditions prevent isolating the effect of a change
by comparing these two tables. See [Native controls](#native-controls)
for the paired experiments on individual changes.

| Measurement | Electron | Native | Native lower |
| --- | ---: | ---: | ---: |
| CPU, percent of one core | 51.692 | 29.586 | 6/6 |
| Physical footprint, MiB | 664.952 | 403.868 | 6/6 |
| Scheduled key to callback | 1.750 ms | 8.255 ms | 0/6 |
| Callback to reply parsed | 0.700 ms | 0.254 ms | 6/6 |
| Callback to reply draw | 11.575 ms | 0.523 ms | 6/6 |
| Callback to reply draw, p95 | 24.950 ms | 16.983 ms | 6/6 |
| Scheduled key to reply draw | 13.725 ms | 12.227 ms | 5/6 |
| Scheduled key to reply draw, p95 | 26.100 ms | 29.612 ms | 2/6 |
| Batch request to parsed marker | 1.150 ms | 0.976 ms | 6/6 |
| Frame interval, p95 | 18.550 ms | 17.645 ms | 6/6 |

The native median to terminal-layer composition was 8.187 ms from callback
and 19.514 ms from schedule.
The two applications each recorded 720–721 frame starts or animation
callbacks, 240–241 globe ticks and no frame intervals over 25 ms per run.
Each completed 24 CPU, 8 memory, 12 network and 6 process samples.

#### Scope of both comparisons

CPU is the change in process-tree CPU time divided by wall time between
clean samples. It includes reaped children and excludes the measurement
helpers. Physical footprint sums the tracked processes at each sample.
Each run recorded 49 samples. The dashboards do different work: Electron
also queries battery, chassis, system, temperature and interface details.
Input delivery, animation callbacks and the measurement code differ.
These results describe the workload above. General application speed
and feature parity remain open.

### Native input delivery

In a separate four-pair experiment, the second driver posted tagged
key-down and key-up events to the test window's private AppKit queue.
Only matching key-downs reaching the GLFW character callback counted.
Each launch used the 12-second workload above. The test verified each
811,882-byte Bash stream against the request order, including all 12,000
rows, 240 batch markers and 60 timed replies.

| Median across launches | Frame-start injection | AppKit queue |
| --- | ---: | ---: |
| Schedule to callback | 8.754 ms | 1.945 ms |
| Callback to reply draw | 0.530 ms | 5.690 ms |
| Schedule to reply draw | 9.404 ms | 8.860 ms |
| Schedule to reply draw, p95 | 16.882 ms | 16.637 ms |
| Schedule to terminal-layer composition | 15.916 ms | 14.919 ms |

Earlier delivery moved much of the wait after the callback. Of 240 queued
events, 238 replies reached the first frame following the callback. Two
queued runs had frame intervals above 25 ms (25.088 and 35.361 ms).
The timer, event queue, PTY and rendering all contribute to these timings.
The experiment did not measure a hardware key press or display presentation.

### Replaying interrupted streams

The test writes each batch number above the scrolling region. That number
can stay on screen while the next batch scrolls. In a later run, all
586,572 captured bytes matched the requests. Batch 173 was still visible
after 1,292 bytes of batch 174, so the last complete line was row 18.
The old test expected row 49. Replaying the same stream up to each of the
173 batch ends produced row 49 every time. The revised test checks the
last complete line at each observed marker and replays each batch end
separately. It also accounts for two markers arriving in one frame.

Two other launches missed the next key deadline. Both had received
737,462 correct bytes, with a full 3,374-byte batch still ahead of the
reply. In one, three consecutive batches each took four frames to read:
1,024, 1,024, 1,024 and 302 bytes. The driver requests a new batch every
50 ms. A trial that allowed one extra 125 µs wait after a 1,024-byte read
still missed the final batch deadline. These incomplete runs are excluded
from the timing tables. Sustained output can delay interactive replies.
The [socket tests](tests/session.c) reproduce the four reads and check
all 3,374 characters across the screen and scrollback. They also split
a UTF-8 character and a cursor position request across reads and check
that a continuous writer cannot exceed 256 KiB of parsing per frame.

### Reading between frames

We tested one additional nonblocking read after drawing. The first
prototype kept a separate buffer. In four alternating pairs on the M4,
scheduled-to-draw p95 fell from 48.016 to 16.534 ms, lower in all four
pairs. The median changed from 9.227 to 9.223 ms, lower in two pairs.
Frame interval p95 rose from 17.364 to 18.093 ms, lower in two pairs.
Each stream matched the expected bytes. The earlier version had 157
frames that consumed just one 1,024-byte chunk. The prototype had six.
The one-minute load at launch ranged from 23.670 to 34.088 on ten cores.

We then put the extra read into the console's session code, sharing a
16 KiB buffer with the next frame. We alternated versions within each
delivery method and reversed the order in successive blocks. **Five of
16 launches missed a deadline.** The control missed three: one reply and
two final batches. The candidate missed two final batches. In both it
had read another 1,024 bytes that the next frame had yet to parse.
Every received byte, including both unparsed tails, matched the requests.

Only two of four pairs per delivery method finished on both sides.
The table gives the median of those two per-launch values, from the
control to the single-read candidate. Gaps are
counts across both launches. Each p95 uses the nearest rank.

| Delivery | Scheduled key to draw | Scheduled key to draw, p95 | Frame interval, p95 | Gaps over 25 ms |
| --- | ---: | ---: | ---: | ---: |
| Frame start | 11.619 → 11.877 ms | 40.449 → 39.352 ms | 18.398 → 17.436 ms | 0 → 0 |
| AppKit queue | 26.627 → 13.998 ms | 104.832 → 38.108 ms | 18.335 → 17.585 ms | 1 → 3 |

The extra read improved the AppKit p95 in both completed pairs, but it
still missed deadlines. The console does not use this single-read change.

#### Multiple reads during the frame wait

The next experiment let the console read again after each GLFW wake while
data kept arriving. It stopped at the first dry read, a full 16 KiB buffer
or the original frame deadline. The next frame parsed those bytes within
the existing 256 KiB limit. All eight controls and eight candidates finished.
We verified 12,990,112 bytes, 3,840 batches and 960 timed replies.

| Delivery, four pairs each | Scheduled key to draw, median | Scheduled key to draw, p95 | Scheduled key to composition, p95 | CPU, % of one core |
| --- | ---: | ---: | ---: | ---: |
| Frame start | 8.994 → 8.758 ms | 15.999 → 15.999 ms | 20.824 → 21.340 ms | 11.029 → 14.586 |
| AppKit queue | 8.861 → 8.899 ms | 16.133 → 16.275 ms | 21.169 → 21.770 ms | 10.704 → 16.532 |

Each entry compares the median of four control values with the median of
four candidate values. The candidate drew 480/480 replies in the first
eligible frame, compared with 476/480 for the control. Eligibility starts
at the first frame on or after the scheduled time for frame-start input,
or on or after the callback for AppKit input. The four late replies each
took one extra frame. All four eligible reads stopped exactly at the end
of the output preceding the reply.

No callback had more than one batch ahead of it. All 89,142 bytes read
between frames were batch output. CPU time was higher in seven pairs,
and in six pairs the parent already used more CPU time during startup.
These trials cannot isolate the CPU cost of the extra reads.

#### When output builds up

A separate diagnostic queued four batches together every 200 ms, then
scheduled a key 13 ms later. We alternated the extra reads off and on in
the same executable and shell, reversing the order in a second session.
Both sessions stopped early with the extra reads off. The two unfinished
groups still had 2,350 and 1,326 bytes of output ahead of the reply.
In **all 24 frames** of those groups, a read returned `EAGAIN` and a
zero-timeout `poll` found the PTY readable by the end of drawing. Across
the 12 frames in each group, 133.706 and 134.326 ms elapsed between those
readiness checks and the next frame starts or cutoff. The console waited
for its next frame while more data was available.

With extra reads off, 17 of 19 groups finished; with them on, 17 of 17
finished. Across the 17 complete adjacent pairs, median scheduled-to-draw
time fell from 46.717 to 12.960 ms, lower in 16 pairs. The longest frame
interval per group rose from a median of 17.245 to 17.595 ms. Sixteen
pairs came from the first session. These partial runs establish a delay
under grouped output. The full comparison above showed no consistent p95
improvement, so the production timing remains unchanged.

The [socket regression](tests/session.c) replays the nine refills of a
completed group, including 13,496 bytes of colored output and a 32-byte
reply. It checks the visible batch and reply at every step without relying
on wall-clock timing.

## Origins and licensing

Gabriel “Squared” Saillard created [eDEX-UI](https://github.com/GitSquared/edex-ui).
The FLYNNCOMM Globe builds on Robert Scanlon's [globe and hexasphere work][globe].

Original FCMCPUx code and documentation are licensed under [MIT](LICENSE).
eDEX-UI is licensed under [GPLv3][gpl]. Third-party code, fonts and
artwork retain their applicable licenses and credits. The starter SDK
excludes the example logo and fallback font, whose redistribution terms
still need review.

The three supplied regular faces retain their SIL Open Font Licenses:
[Share](assets/fonts/Share-OFL.txt), [Share Tech](assets/fonts/ShareTech-OFL.txt)
and [Share Tech Mono](assets/fonts/ShareTechMono-OFL.txt). The terminal also
loads `fira_mono.woff2` from the [reference] for missing glyphs, including
private-use symbols. See the [font credits](assets/fonts/fonts.txt)
and [fallback license](assets/fonts/OFL.txt). The 16 ANSI colors
come from the reference's resolved Tron palette. Paul Evans's libvterm
is [MIT licensed](https://github.com/neovim/libvterm/blob/0a15c6e983b0db7ef8276e0792414a805d01bdaf/LICENSE).
The build stages the relevant notices alongside each example. See the
[component inventory](NOTICE.md) for revisions, credits and the terms
that still need review before distribution.

The globe uses public-domain [Natural Earth](https://www.naturalearthdata.com/)
land polygons. The [map converter](tools/land.py) pins the source revision
and checks its hash. See the [map credits](assets/grid/credits.txt).

[reference]: https://github.com/anjaustin/edex-ui/tree/3f3586fe1654073bbfd511137d1c9ba958590e8b
[globe]: https://github.com/anjaustin/edex-ui/blob/3f3586fe1654073bbfd511137d1c9ba958590e8b/src/assets/licenses/globe.txt
[gpl]: https://github.com/anjaustin/edex-ui/blob/3f3586fe1654073bbfd511137d1c9ba958590e8b/LICENSE
