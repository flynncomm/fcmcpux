# Observatory and FCMCPUx Studio

Run these commands at the repository or display kit root. The preview
requires a C11 compiler (`cc`, or set `CC` to the executable), Python
3.9+ and a browser. It runs offline on macOS with Command Line Tools.

```sh
./fcm dev
```

Drag Earth to spin and tilt it. Tap **Aurora** to change satellites or
the little **Downlink** plot to jump to **Scope**. In **Signal**, move
across the waterfall to tune the center frequency, or up and down for
gain. In **Scope**, drag the trace to set the cursor and gain. Drag around
the gain dial to adjust either instrument. **Hold**
freezes the simulation. Select a theme or change the simulation speed
along the bottom. Orbit and signal data are simulated. The Mac CPU and
RAM readings in Studio are real: non-idle CPU ticks over the last sample
and active, wired and compressed memory as a fraction of physical RAM.

## Sky and galaxy planes

Tap **Sky** to explore an offline J2000 atlas in Studio or on Android.
Drag to pan and tap an object to select and center it. **+** and **−**
change the field width from 166° to 0.25°. **Center** finds the selected
object again. **Prev** and **Next** follow the active filter, starting
with a short tour. **Find** searches all 22,846 entries by common name or
ID using the touch keyboard. Try `M31`, `M51`, `NGC4565`, `M42`, `LMC` or `Sirius`.

- Toggle **Milky Way**, **Ecliptic** (Earth's orbit) and **Solar equator**
  independently. **Disks** isolates 2,621 galaxies with both a position
  angle and a catalog inclination. **Galaxies** also shows projected
  axes for objects without a disk model.
- Select Andromeda and tap **Compare planes**. Drag to rotate the shared
  diagram, **Flip tilt** to see the other possible orientation, and
  **Earth view** to look along the sight line. **Star chart** returns
  to the map. The diagram compares angles; it places all planes at the
  same center and uses illustrative radii.
- Find `LMC` and zoom to 20°. The dashed white ellipse follows the
  apparent shape of the Large Magellanic Cloud. The mint grid shows its
  modeled disk. **Size PA** and **PA** give the two directions.
- Tap the source line below the object card for a legend. Read
  [Sky data and credits](SKY.md) for units, conventions, catalog limits,
  licensing and how to regenerate or extend the table. The C code is MIT;
  the adapted data is CC BY-SA 4.0. Sky needs no location or network.

## Earth and solar weather

Tap **Weather** in Studio or the standalone Android app. Drag to rotate
the map, or tap a point to center it under the crosshair. **North** and
**South** put a pole at the center. **Day** centers the point where the Sun
is directly overhead. The gold line is the current day/night boundary,
computed from the device or host UTC clock. **Reset** returns to the
northern aurora view. The simulation speed and Hold controls have no
effect on weather.

| Layer | How to read it |
| --- | --- |
| **Aurora** | NOAA SWPC [OVATION](https://www.swpc.noaa.gov/products/aurora-30-minute-forecast) model intensity on a 0–100 scale. The square-root color ramp brings out faint parts of the oval. Input and forecast times are separate. Equal times indicate a nowcast. Local visibility also depends on darkness and clouds. |
| **HF radio** | NOAA SWPC [D-RAP](https://www.swpc.noaa.gov/products/d-region-absorption-predictions-d-rap) estimates the highest frequency affected by 1 dB of ionospheric absorption. The local readout and global maximum are in MHz. The ramp saturates at 30 MHz. A valid zero leaves the globe uncolored. |
| **Surface** | NOAA Aviation Weather Center [METAR and SPECI reports](https://aviationweather.gov/data/api/). Markers show thunderstorms, snow or ice, rain or drizzle, and fog or mist, in that priority order. Gray points mark other reports. Aim near a station to see its ID, temperature in °C, wind and gust in knots, and report time. A dash indicates a missing reading. Stations can be sparse; an empty area gives no information about weather there. |

The aurora and radio readouts interpolate between adjacent grid points.
The surface layer draws individual reports received in the latest station
cache, excluding observations over 90 minutes old. The station under the
crosshair is the nearest within 12 logical pixels. **Newest** refers to
the latest observation anywhere in the cache. Check **Report** for the
selected station's actual observation time.

**Aurora** and **Surface** chart the last six hours of NOAA's
[estimated planetary Kp](https://services.swpc.noaa.gov/json/planetary_k_index_1m.json)
on a 0–9 scale. **HF radio** instead charts one-minute
[GOES solar X-ray flux](https://www.swpc.noaa.gov/products/goes-x-ray-flux)
in the 0.1–0.8 nm band. A1, B1, C1, M1 and X1 mark successive powers of
ten from 10⁻⁸ to 10⁻⁴ W/m². The letter and number describe the latest
flux level, which can differ from a flare's peak. The graph leaves gaps
for missing samples. The [NOAA scales](https://www.swpc.noaa.gov/noaa-scales-explanation)
show current geomagnetic storms (G), solar radiation storms (S) and radio
blackouts (R), from 0 (none) to 5 (extreme). Use official guidance for
safety or operational decisions.

### Refresh and offline use

The renderer requests data only while Weather is open. In a Studio
session the host fetches public HTTPS products; standalone Android fetches
them on the phone. No location, account or API key is required. Only the
selected layer, its chart and the scales are requested. Allow time for
the initial downloads. Source timestamps are UTC and publication can lag.

- The aurora and surface layers refresh every five minutes. HF, charts
  and scales refresh every two minutes. Each product retries independently
  after a minute on failure. The interval starts when the download finishes.
  A result can enter the cache after you leave Weather. When you return,
  overdue products are requested immediately.
- **Unavailable** means no successful download. **Cached** marks a recent
  reading retained after a failed refresh. **Stale** hides readings after
  15 minutes (30 for the newest METAR) or when an aurora forecast expires.
  The base globe and calculated sunlight remain usable.
- `./fcm dev --offline` disables weather requests. Tests and recording
  replay never contact NOAA. Standalone Android keeps the last successful
  products in memory for the life of the activity.
- After the tab animation settles, Observatory reuses the rendered globe
  until an input, a display setting, a product update or the UTC minute
  changes. Retry scheduling and the simulation clock continue to run.

## The edit loop

1. Open `examples/observatory/app.c`. Change `AURORA` to `MERIDIAN` or
   change the orbit angles in `tracks`. Save. Studio recompiles while
   the old program continues running. A compile error appears above
   the preview. Fix it and save again.
2. Choose **Inspect** or start with `./fcm inspect`. Tap the globe in
   the preview or on the USB screen. Studio shows the region name, bounds,
   draw calls, file, line and a snippet from a project source file. Inspect
   consumes the gesture. The first matching region wins in both modes.
   Exit Inspect to interact.
3. Turn on **Changes** to highlight tiles changed in the latest draw.
   Timings measure C drawing on the host. Draw calls count canvas primitives; writes through
   a raw framebuffer pointer contribute time but do not increment the
   counter. `fcm_region` and `fcm_profile` each start a measurement that
   ends at the next one or `fcm_end`. Use `fcm_profile(stage,"Background")`
   to time drawing without creating a touch target. Both use one of the
   48 region slots. **Frame reused** indicates that the app skipped drawing.
   FPS measures the host loop. USB acknowledgements count frames received
   by the phone.

The browser and phone share one gesture at a time. A lost browser cancels
its contact after two seconds without a heartbeat. Switching tabs or losing
pointer capture also cancels a drag. A cancellation clears gesture capture
without sending `FCM_RELEASE`. Browsers can catch up across 60 frames of
tile changes; older subscribers receive a full image.

Use `--no-open` to print the loopback URL without launching a browser,
`--port 8080` for a fixed port, and `--fps 30` to set the host frame cap
(default 30). Stop with Ctrl+C. The UI and phone sockets listen on IPv4
loopback only. Use a trusted machine. A scene is native code running with
your permissions; process isolation lets Studio recover from a stopped
renderer when you save a correction. Only build sources you trust.

## On an Android phone

The reference device is a Moto G Power 5G (2023), ARM64 Android 14. The
local app requires API 26 or later. For a first install, set `JAVA_HOME`
to JDK 17 and `ANDROID_HOME` to an SDK with `platforms;android-35`,
`build-tools;35.0.0`, `platform-tools` and `ndk;28.2.13676358`. Set `ADB`
to the adb executable if it is outside `PATH` and the SDK. Authorize the
computer for USB debugging and explicitly select the intended serial:

```sh
./fcm devices
phone=REPLACE_WITH_SERIAL
./fcm build
./fcm deploy -s "$phone"
./fcm dev -s "$phone"
```

`-t TRANSPORT_ID` also works. The transport ID can change on reconnect.
`deploy` installs the last built `examples/display/android/build/Observatory.apk`
using `adb install -r`. All scenes built this way share the test app ID
`com.flynncomm.fcmcpux.observatory`. The local signing identity is in
`examples/display/android/build/debug.p12`; keep it private for upgrades.
Display and Showcase have a different app ID. Nothing is installed by `dev`.

Launch **Observatory** normally to render the installed C app entirely on
the phone. During `dev`, the Mac renders and sends changed pixels; touch
travels back to the Mac. ADB maps device TCP 47683 to a temporary host
port without rebinding existing mappings. **USB / Disconnect** returns to
native drawing. Tap **USB / Studio** to reconnect to a running session,
including after resuming the app. Ctrl+C closes the session and removes its
mapping. A cable disconnect may require restarting `dev`. Rebuild and
deploy to keep edits when unplugged.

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

## Your first instrument

```sh
./fcm new ../meter
./fcm dev --app ../meter
./fcm test --app ../meter --frames 60 --out meter.png
```

The new directory contains `app.c` and `fcm.json`. Pass the same `--app`
directory or C file to `build`, `dev`, `test` or `inspect`. Keep this kit
as the build tool. To split out the dial code, for example, create a
sibling `dial.c` and add it to the project:

```json
{
  "schema": 1,
  "sources": ["dial.c"],
  "services": [],
  "usb_button": true
}
```

`sources` lists additional C filenames in that directory. The host and
Android build use the same list. Add `"host_stats"` to `services` for Mac
CPU and RAM samples, or `"weather"` to enable the Observatory adapter.
An empty list skips both services and the weather cache. Projects without
`fcm.json` keep the original defaults: both services and the USB button
are enabled. Disabling `usb_button` frees the lower-right touch area on
Android; use `./fcm dev -s "$phone" --app ../meter` to connect and stop
the host to disconnect. Remove the corresponding label from your scene.

Studio watches the descriptor, the listed sources, sibling `.h` and `.inc`
files, the shared application headers and the framework sources. The initial
build must compile successfully. During a session Studio compiles up to
four files at once. It reuses object files when compiler options and
preprocessed C match, so editing the UI skips rebuilding the catalog.
The temporary objects go away when Studio exits. The host compiler accepts `CC`,
`CPPFLAGS`, `CFLAGS` (default `-O2`) and `LDFLAGS`. For example, use
`CFLAGS="-O1 -g -fsanitize=address,undefined" ./fcm test --frames 30`.

Include `fcmcpux_app.h`. `FCM_APPLICATION("Meter", 1, Meter, draw)` declares a title, state schema,
state type and draw function. State starts zeroed. Keep it self-contained:
no pointers, handles or memory owned by the old executable. Studio transfers
up to 256 KiB of state between builds when title, schema and size match.
Increment the schema after changing a layout or field meaning. A reload
resets the stage's transient gesture capture and waits for a held contact
to lift before accepting the next press. The app should draw a complete
frame. By default Android reserves the lower right (`950 ≤ x < 1160`,
`y ≥ 473`) for USB connection control.

The Mac and Android adapters use a 1200 × 540 `FcmFrame`. Other targets can
use the graphics library independently with their own sizes, strides and
clockwise rotation. Include `fcmcpux_stage.h` and compile `src/canvas.c`
and `src/stage.c` with C11 and `-lm`, or link the macOS SDK. The caller
owns the framebuffer and zero-initialized `FcmStage`. Call `fcm_begin`,
draw through `stage.canvas`, then call `fcm_end`. Optional `fcm_region`
entries take stable unique string IDs and rectangular bounds. Check
`FCM_PRESS`, `FCM_HIT` (including drags outside) and `FCM_RELEASE`.
`fcm_button`, `fcm_scope` and `fcm_gauge` are examples of reusable widgets.
No window system or heap is required for this layer. The full Observatory
scene assumes a contiguous, unrotated frame and a math library.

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

## Test without a screen

```sh
./fcm test --frames 120 --out orbit.png
./fcm dev --record demo.jsonl
# Exercise the scene, then stop with Ctrl+C.
./fcm test --replay demo.jsonl --out replay.png
python3 -B tests/studio.py
```

Recordings store per-frame input, settings, sampled Mac statistics and
CRC-32 of the encoded tile update. Weather sessions also record UTC minutes,
feed status and normalized product updates for offline replay. The samples
are included only when they arrive. A recording starts with a fresh app
and ends at the first successful reload or session exit. Use a new path
and replay with the same app, compiler and machine. A different floating
point implementation can change pixel rounding. Replay reports the first
different frame and exits nonzero. No USB device or browser is needed.

For an optional cross-platform check, set `JAVA_HOME` and `ANDROID_HOME`
as above and run `python3 -B tests/studio.py --weather-java /path/to/android-json.jar`.
CI uses `com.vaadin.external.google:android-json:0.0.20131108.vaadin1` from
Maven Central for the host JVM only. This check compares all six normalized
products byte for byte and exercises retries, a long absence from Weather
and Android touch cancellation.

The globe uses Natural Earth 5.1.2 public-domain 1:110m land data. The
source checkout can regenerate `land.inc` with `python3 -B tools/earth.py`.
The stroke alphabet and original code are MIT licensed, © 2026 FLYNNCOMM, LLC.
