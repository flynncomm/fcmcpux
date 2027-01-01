# Observatory and FCMCPUx Studio

On an ARM64 Android phone, [install the signed APK](#install-the-signed-apk)
to run Observatory without Studio or USB.

Run these commands at the repository or display kit root. The preview
requires a C11 compiler (`cc`, or set `CC` to a command such as `xcrun clang`), Python
3.9+ and a browser. It runs offline on macOS with Command Line Tools.

```sh
./fcm dev
```

## First light

On startup, a satellite circles the Observatory mark as the star field
slows. The mark moves into the navigation bar, the panels draw in and
the ISS ground track comes into focus. The first orbit request starts
during the opening. Subsequent launches of the signed Android app open
on the last tab you used. The animation runs offline, too.

Touch to go straight to the controls. The touch goes to its usual target.
Each new viewer sharpens once per session. Switching back, updating a
report or moving the camera keeps the picture sharp. The opening and
entrances follow elapsed time independently of Hold and playback speed.
Studio Inspect and Android's **Remove animations** setting skip them.
Compatible Studio reloads keep the animation's place. Observatory now
uses state schema 13; use the original build for pixel-exact replay of
older recordings.

## Launch

**Pads** opens the worldwide schedule from Launch Library 2. Tap a mission
in the list, use the page arrows or tap a pad on Earth. Tap again to cycle
launches at the same pad. Drag or flick Earth, choose **Spin** for continuous
rotation, or **Recenter** to return to the pad. The card shows the launch
window, status, webcast availability and latest report. At zero the
countdown waits for a provider update.

Schedules normally refresh every 20 minutes while open. Phones sharing
Wi-Fi can share Launch Library's hourly limit. If **Rate limited** appears
on Android, leave **Pads** open for the automatic retry or return after the
timer runs out. **Saved schedule** shows the last successful download for
up to 24 hours. Check its UTC timestamp before relying on a launch time.
[Refresh intervals and provider limits](MISSIONS.md#schedule-and-mission-reports)

- Tap **Brief** for the mission description, or **History** for dated
  reports. Choose a report to read it, **Overview** to see the description
  again, or **Back** to return to the previous view.
- Tap **Videos** or **Live video** and choose a YouTube title. In Studio
  and Observatory 1.1.0 or later, tap **Play** when it appears to watch
  alongside the mission. **Close** returns to the full launch view.
  If Android can't reach YouTube, check your connection and tap **Retry**
  to reload the same video. **Open on YouTube** is available while the
  player loads. X and Weibo Live open externally. Android versions 1.0.0
  and 1.0.1 of Observatory open all video links externally.
- **Plan** shows scheduled milestones. Tap a step or drag across the
  diagram or lower bar to inspect the planned offset from T-0.
- **Objects** looks up recently catalogued objects by launch designator.
  Try **Latest matched launch** if the selected flight has no match yet.
  Tap a dot on the globe, tap again to cycle overlapping dots, or step
  through all matches with the arrows. **Track in Orbit** selects one
  for the ground track, globe, pass preview in Sky and Doppler in Scope.
- **F9 replay** shows the 2019 Iridium NEXT 8 first-stage webcast readings.
  Choose 1×, 10× or 30×, hold or resume, jump between events or drag the
  graph to seek. Gaps in the traces mark missing readings.

## Deep Space Network

**DSN** opens NASA's antenna reports. Choose **Goldstone**, **Madrid** or
**Canberra**, then select a dish and signal. A pulsing beam shows the
direction of the selected transmission. **Dish** switches to the reflector
view. Drag to rotate the camera and use **Reset** to face north. **Freeze**
stops the pulses and continuous spin while reports keep updating.

In Studio and Android builds from this source, `--` marks a missing
measurement or a zero data rate. An active downlink can still show
received power when its rate is missing. **No active link** means the
dish has no active signals in that report. You can still see its
pointing angles, activity and wind in km/h when reported.

Check the report age in the upper right. **Unavailable** means the first
report failed to load. Leave **DSN** open to retry after one minute.
Observatory marks a report **Stale** and hides its readings if the
timestamp is over 45 seconds old or more than 5 seconds ahead of the
device clock. Distance and one-way light time come from a separate
JPL Horizons calculation. [Sources and limits](MISSIONS.md#nasa-deep-space-network)

## Satellite tracking

**Orbit → Track** opens on the ISS. Tap the name to choose among nine
spacecraft or tap a marker on Earth. Drag the map, tap to recenter and
use **−**, **+** or **World** to change scale. The dashed line shows the
preceding orbit and the solid line predicts the next one. Both are
calculated from CelesTrak elements. The circle shows geometric coverage
at the selected elevation mask. Shading separates day from night.
Drag the timeline by up to one period either way. **Hold** freezes UTC;
**Now** returns to the device clock. All four views share the time.

- Choose **Location** for azimuth, elevation, slant range and range rate.
  **Passes** lists up to four passes in 24 hours. Tap **Mask** for 0°,
  10° or 20°. Tap a row or **Show pass in Sky** to see the path against
  the star catalog. Drag the lower bar from rise to set. **Back to Orbit**
  keeps that time for inspection. The ordinary Sky chart keeps its selection.
- For Landsat 8 or 9, tap a place to zoom to the nearest WRS-2 descending
  scene. Tap the path/row above the map for a predicted overflight in UTC.
- **Details** shows the element epoch and orbital parameters. A local
  observer can tap the Doppler reference to change it. GEO spacecraft
  include a magnified ground track and a 24-hour longitude change.
- With **Globe**, use **Find satellite** to center the selected subpoint.
  Drag Earth to bring a place under the crosshair. A flick keeps it
  spinning; touch once to stop. The coordinates, city lights and nearest
  major city follow the globe. To land precisely, drag a point into the
  center ring and lift when **On target** appears. Choose **Use center**
  to review the location, or tap any point on the stationary globe to
  preview it directly. **Auto spin** resumes the slow camera rotation.

The selected satellite's public elements refresh in the background up to
once per six hours. Orbit starts from a bundled snapshot and keeps the last
good download. **Bundled** identifies the built-in elements; **CelesTrak**
indicates a downloaded solution, which may be cached. **Offline** flags
a failed refresh. **Archive UTC** means the preview is using the element
epoch because the device clock is missing or more than 14 days away.
See [Orbit data, assumptions and limits](ORBIT.md). Positions, lighting
and events are predictions. No telemetry or reception is measured.

## Scope

Choose a view along the bottom. **Drag across the plot** to inspect both
curves at the same UTC. The readout shows month-day and time. The trace
colors match the readouts and the scales at the sides of the plot.

### Satellite Doppler

**Doppler** predicts the frequency shift of a radio signal over a pass.
Tap the satellite name to change spacecraft, **Mask** to change the minimum
elevation, or the **MHz** field to cycle through references. All spacecraft
offer 145.80, 437, 1575.42 and 2200 MHz. The ISS, NAVSTAR 78 and GOES 18/19
also offer [named channels](ORBIT.md#doppler-references). The app predicts
the shift at a nominal frequency. It has no radio receiver.

- The left axis shows elevation in degrees. On the right, positive Hz
  means the spacecraft is approaching; negative Hz means it is receding.
  **Closest** finds the zero crossing of the range rate. This can occur
  at a different time from maximum elevation. If the pass has no crossing,
  **Peak** selects maximum elevation.
- **Pass** cycles through up to four passes over the next 24 hours,
  including one already underway. For continuous coverage the plot spans
  24 hours. **Auto** follows the current time during the selected pass and
  previews closest approach or peak elevation for a future one.
- Orbit and Scope share the satellite, reference frequency, mask, observer
  and Orbit's time setting. Try **Orbit → Passes**, tap a pass, then open
  **Scope**. Dragging in Scope leaves Orbit's time alone. **Now** releases
  a held time. The [Orbit data limits](ORBIT.md#sources-and-time) also
  apply here, including **Archive UTC** for old elements.
- Without a site, Scope labels and uses an example at Griffith Observatory
  (34.1182° N, 118.3003° W). This leaves the other tabs' location unset.
  Choose **Location** to calculate predictions for your own site.

### Solar activity and space weather

Choose **1 H**, **3 H** or **6 H** for 60, 180 or 360 one-minute samples.
**Latest** returns to automatic updates. A break in a curve or a dash in
the readout means no valid sample at that minute. Check each source's
age below the chart. The replay speed and Orbit time have no effect
on the NOAA data.

- **Solar activity** plots [GOES 0.1–0.8 nm X-ray flux](https://services.swpc.noaa.gov/json/goes/primary/xrays-6-hour.json)
  in W/m² on a logarithmic scale. The second trace is a trailing mean
  requiring 15 consecutive valid samples. The right axis gives the
  equivalent GOES class. **Peak flux** selects the highest reading in
  view. White ticks mark [NOAA-reported flare peaks](https://services.swpc.noaa.gov/json/goes/primary/xray-flares-7-day.json).
  **Flares** steps back through those events. The flare list age measures
  time since retrieval; each peak has its own class and UTC.
- **Space weather** plots upstream [solar wind proton speed](https://services.swpc.noaa.gov/json/rtsw/rtsw_wind_1m.json)
  in km/s and the [north–south magnetic field component](https://services.swpc.noaa.gov/json/rtsw/rtsw_mag_1m.json)
  (Bz in geocentric solar magnetospheric coordinates) in nanoteslas.
  NOAA selects the active instrument for each product at the Sun–Earth
  L1 point. The traces use observation times, with no propagation delay
  applied. **Latest** selects the newest common minute within five minutes
  of the newest sample, otherwise the newest sample alone. **Max speed**
  and **Min Bz** locate the extremes. Sustained negative Bz can favor
  geomagnetic activity. For a local aurora forecast, see **Weather**.

## Signal

**Signal → Recent** replays a solar radio observation from the
[e-CALLISTO network](https://www.e-callisto.org/). The station and receiver
code appear above the gain dial. The clock above the waterfall shows the
selected sample in UTC. **End** gives the age of the last observation in
the file. Stations upload in batches, usually about 15 minutes long.

- **3D** shows up to 50 rows, oldest at the back. Drag across the plot
  or the channel slider to select a measured frequency. Tap the arrows
  beside the MHz reading to step one channel at a time. Drag vertically
  in the plot or turn the gain dial to change display amplification.
- **2D** shows the whole file. Time increases to the right and frequency
  increases upwards. Drag to read a sample. Drag the lower bar in either
  view to seek. **Hold** freezes playback independently of Orbit. Tap
  **Play** to resume, and **Replay** to cycle through 15×, 30× and 60×.
- Each row shows three seconds of peak receiver counts. **Change** is the
  selected peak minus the channel median. Height and color show positive
  differences. **Peak** jumps to the highest mean excess in this file.
  Interference can produce strong peaks. The counts are uncalibrated and
  cannot establish a solar burst on their own.
- **X-rays** opens Scope's GOES chart at the selected UTC minute when
  both instruments have data. **No match** means that comparison is
  unavailable. A coincident X-ray reading does not identify the radio source.
- **Burst 2024** loads a separate observation from Birr, Ireland. The
  line above the overview marks the catalogued Type III burst on
  May 18, 2024, 10:50–10:53 UTC. Try **2D → Peak** to see the event.

Recent spectra refresh every 15 minutes during playback. **Cached** marks
a failed refresh; **Stale** hides files older than an hour. If the station
or network is unavailable, Signal leaves the plot empty. Both views need
an initial download. A Studio recording with the data can replay offline.
See [radio sources, processing and credits](RADIO.md).

## Sky and galaxy planes

Tap **Sky** to explore an offline J2000 atlas in Studio or on Android.
The sky extends to every edge behind the translucent controls. Drag the
exposed sky to pan, or tap an object to center it between the controls.
**+** and **−** change the width of that central field from 166° to 0.25°.
**Center** finds the selected object again. **Prev** and **Next** follow
the active filter, starting with a short tour. **Find** searches all 22,846
entries by common name or ID using the touch keyboard. Try `M31`, `M51`,
`NGC4565`, `M42`, `LMC` or `Sirius`.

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
  the adapted data is CC BY-SA 4.0. The atlas works without a location or
  a network connection.

## Observer location

Open the editor from **Orbit** at the point you chose, or tap **Location**
in **Launch**, **DSN**, **Sky**, **Scope** or **Weather** to start at your current site or the Weather
crosshair.

1. **Spin the globe** as in Orbit, or tap to center a point. Hold still
   before lifting for small adjustments. The coordinates and five closest
   major cities update as you move. Arrows point toward
   each city. Distances are measured from the crosshair, so they can be
   large in sparsely populated regions. **Weather aim** copies the point
   under the Weather crosshair into the editor.
2. **Pick a city** for a 40 km view, or tap **Zoom in** to explore a
   200 km area around the crosshair. The distance between **−** and **+**
   is the radius. Zoom down to 2 km or tap **Globe** to return.
3. **Tap a marker, label or list entry** to center a town, airport,
   helipad, rail station or bus stop. Drag to fine-tune the point.
   **All** shows the closest example of each available category, then
   fills empty rows by distance. Tap a category for up to five matches.
4. **US ZIP** appears beside **Apply** when zoomed in. Enter five digits
   (try `02108` for Boston) and choose **Show ZIP**. This previews an
   approximate point inside a Census ZIP area. Some postal codes have
   no matching area. **Back** leaves the previous point in place.

You can also go straight to a location:

- **Latitude** or **Longitude:** Tap either number to open the keypad.
  Enter signed decimal degrees (latitude −90 to 90, longitude −180 to 180).
  Use **+/−** for south or west. Tap a field to replace it, **Delete**
  to trim one digit, or **Clear** to empty that field. **Done** returns
  to the map. Try `34.118219, -118.300293` for Griffith Observatory.
- **Address / paste:** Paste two decimal numbers in latitude, longitude
  order and choose **Use coordinates**. A space also works as a separator.
  For an address, city or landmark, choose **Search online**, then pick
  one of up to four matches. Include the city and country to narrow the
  results. The dialog appears on standalone Android or in the Studio
  browser, including when the phone is a USB preview.

Check the coordinates and map preview, then **Apply** to set the local sky
and center both Orbit and Weather at that site. **Cancel** leaves the
previous site alone. **Clear site** removes it and returns Orbit to its
initial rotation. The signed Android app remembers the applied coordinates
on this device. Studio and test APKs keep the site for the session, including
compatible Studio reloads. No GPS permission is needed.

The [offline place index](PLACES.md) includes GeoNames data under CC BY 4.0.
Coverage varies by country. Transport locations can be historical or
private. Check an operator's current information before travelling.

**Privacy:** Map browsing, ZIP lookup, the keypad and coordinate paste work offline. Only
**Search online** sends the search text to [Photon](https://photon.komoot.io/)
over HTTPS. Results use © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright).
The public server is for occasional searches and may be unavailable.
Studio and Android pass only the selected coordinates to the C scene.
The NOAA requests use global products and contain no site coordinates.
Studio recordings include selected coordinates and touches, which can
reveal a ZIP or draft location even if you cancel. Keep recordings private
when needed.

### Reading the local sky

Select an object or open **Find** to see its current altitude and bearing.
The arrow on the compass points toward the object, measured clockwise
from true north. The gold dot points toward the Sun and becomes a ring
when the Sun is below the horizon. The violet line on the atlas marks
your horizon; the dim side lies below it. The chart keeps its celestial
orientation as the horizon moves.

The altitude curve runs from now to 24 hours ahead, with ticks every six
hours. Mint marks the part above the horizon; gold shading marks daylight.
**Rise**, **Set** and **Peak** (upper transit) give the next occurrence
of each event in UTC. A trailing **+** means the next UTC day. **Always
above** and **Always below** indicate no horizon crossing. Tap **?>**
for the legend. **Compare planes** shows angles to your horizon, including
the selected disk tilt when available. Switch between **Catalog** and
**Local sky** to compare the original measurements with your view.

Sky uses the current UTC minute regardless of playback settings.
The [calculation notes](SKY.md#local-horizon-and-event-times)
explain geometric limits. Terrain, cloud, atmospheric refraction and
sky brightness can all affect what you see.

## Earth and solar weather

Tap **Weather** in Studio or the standalone Android app. Drag, flick and
stop the globe as in Orbit, or tap a point to center it under the crosshair.
Choose **Location** → **Weather aim** to preview that point. **North** and
**South** put a pole at the center. **Day** centers the point where the Sun
is directly overhead. The gold line is the current day/night boundary,
computed from the device or host UTC clock. The replay speed and Hold
controls have no effect on weather.

With an observer location, **Site** labels the crosshair and changing
layers keeps it centered there. Moving the globe switches the label to
**Aim** and leaves the site marked in violet when it faces you. Tap
**My site** to return. **Reset** opens Aurora at your site or, without
one, over northern Canada.

| Layer | How to read it |
| --- | --- |
| **Aurora** | NOAA SWPC [OVATION](https://www.swpc.noaa.gov/products/aurora-30-minute-forecast) model intensity on a 0–100 scale. The square-root color ramp brings out faint parts of the oval. Input and forecast times are separate. Equal times indicate a nowcast. Local visibility also depends on darkness and clouds. |
| **HF radio** | NOAA SWPC [D-RAP](https://www.swpc.noaa.gov/products/d-region-absorption-predictions-d-rap) estimates the highest frequency affected by 1 dB of ionospheric absorption. The local readout and global maximum are in MHz. The ramp saturates at 30 MHz. A valid zero leaves the globe uncolored. |
| **Surface** | NOAA Aviation Weather Center [METAR and SPECI reports](https://aviationweather.gov/data/api/). Markers show thunderstorms, snow or ice, rain or drizzle, and fog or mist, in that priority order. Gray points mark other reports. Aim near a station to see its ID, temperature in °C, wind and gust in knots, and report time. A dash indicates a missing reading. Stations can be sparse; an empty area gives no information about weather there. |

The aurora and radio readouts interpolate between adjacent grid points.
The surface layer draws individual reports received in the latest station
cache, excluding observations over 90 minutes old. At **Site** it shows
the closest reporting station within 250 km and its approximate distance.
Conditions at your site can differ from the station's. In **Aim** mode
the crosshair selects the closest report within 12 logical pixels.
**Newest** refers to the latest observation anywhere in the cache. Check
**Report** for the selected station's actual observation time.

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

Tap the **Kp** or **GOES X-ray** chart to inspect one, three or six hours
of readings. Drag to a UTC minute, jump to the peak or choose **Latest**.
The X-ray view includes reported flare peaks. Tap a **NOAA scales** row
for that storm's thresholds and possible effects. Use the bottom tabs
to switch between these views or **Map** to return to the same layer and
crosshair. These controls leave Scope's chart and cursor unchanged.

### Refresh and offline use

The renderer requests NOAA data in Weather, Scope and Signal's Recent view. In a Studio
session the host fetches public HTTPS products; standalone Android fetches
them on the phone. No location, account or API key is required. Only the
selected Weather layer, its chart and the scales, the two products for the
current NOAA view in Scope, or GOES X-rays for Signal are requested. Allow time for
the initial downloads. Source timestamps are UTC and publication can lag.

- The aurora and surface layers refresh every five minutes. HF, charts,
  scales and the Scope feeds refresh every two minutes. Each NOAA product retries independently
  after a minute on failure. The interval starts when the download finishes.
  A result can enter the cache after you leave a view. When you return,
  overdue products are requested immediately.
- **Unavailable** means no successful download. **Cached** marks a recent
  reading retained after a failed refresh. **Stale** hides readings after
  15 minutes (30 for the newest METAR) or when an aurora forecast expires.
  The base globe and calculated sunlight remain usable.
- `./fcm dev --offline` disables mission, weather, solar radio, orbital and address requests.
  Tests and replay never contact data providers. Standalone Android keeps
  the last successful NOAA products in memory for the life of the activity.
- After the tab animation settles, Observatory reuses the rendered frame
  until the touch moves or lifts, a display setting or product changes,
  or the UTC minute advances. Holding a finger still on the Weather map
  or a Sky, Scope or paused Signal chart keeps the frame. Doppler also updates each second
  when following a live pass. Pausing after a drag still slows the globe
  before release. On Android, an idle view checks the clock and retries about
  twice a second. A touch, location reply or completed weather request
  wakes it for the next display frame.

## The edit loop

1. Open `examples/observatory/tracking.c`. Change the map legend or
   the color of the footprint in `path`. Save. Studio recompiles while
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
   by the phone. Studio's footer shows Mac CPU usage from non-idle ticks
   over the last sample and RAM usage from active, wired and compressed
   memory as a fraction of physical RAM.

**Pause** follows the active view. Orbit and Doppler share a clock. Signal,
F9 replay, Launch's continuous spin and DSN motion each have their own
pause state. Studio shows the playback rates for the current view and
disables controls that do not apply. Pausing an animation leaves the
schedule clock and DSN updates running.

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
renderer when you save a correction. Studio keeps the latest download
for each product while the renderer is down. If the renderer rejects a
refresh, Studio keeps the last accepted data and retries that product
when requested again after its retry interval. Only build sources you trust.

## On an Android phone

| To do this | Use | Android package |
| --- | --- | --- |
| Install or update the standalone app | [Signed release APK](#install-the-signed-apk) | `com.flynncomm.observatory` |
| Try a C scene or connect to Studio | [`./fcm build` and `./fcm deploy`](#building-for-studio) | `com.flynncomm.fcmcpux.observatory` |
| Use the display panel or Showcase | `examples/display/android` builds | `com.flynncomm.fcmcpux.display` |

The three package IDs have separate storage and can coexist. All Studio
scenes share one test installation. Display and Showcase replace each
other. The standalone release has its own version and signing identity.

Observatory 1.1.1 (version code `10101`) uses the final
finger position for quick drags on mission timelines, the antenna and
solar radio controls. Swiping across a landmark pans the zoomed location
map, even near the poles. Tap to select the landmark. [Falcon 9 replay](MISSIONS.md#falcon-9-replay)
requires readings for at least 400 distinct seconds.

This update includes the [in-app mission videos](#launch) and compact
button labels from 1.1.0. Tap anywhere on a button, including its icon
or label. The app converts saved Sky selections from 1.0.x to catalog IDs.

### Install the signed APK

1. On the phone, [download the signed Observatory 1.1.1 APK](https://github.com/flynncomm/fcmcpux/releases/download/observatory-v1.1.1/Observatory-1.1.1-arm64-v8a.apk).
   [GitHub Releases](https://github.com/flynncomm/fcmcpux/releases) also lists earlier versions.
2. To verify the download on a Mac, put the APK and its
   [checksum](https://github.com/flynncomm/fcmcpux/releases/download/observatory-v1.1.1/Observatory-1.1.1-arm64-v8a.apk.sha256)
   in the same folder. Run `shasum -a 256 -c Observatory-1.1.1-arm64-v8a.apk.sha256`
   there and look for `OK`.
3. Open the APK from Downloads. Android may ask you to allow installs
   from the app that opened the file. Review the source, tap **Install**
   or **Update**, and revoke that app's installation permission afterward.
4. Open **Observatory** in landscape. The release has a globe with an
   amber satellite and a **Display** button showing the version. If the
   Studio test app is also installed, its footer says **USB / Studio**.
   They have separate storage. Set **Location** once in the release.

For an update, download the newer APK and choose **Update**. Keep the
existing installation: uninstalling or clearing storage erases the site's
coordinates and other settings. If Android rejects an update, check the
package, version and signing certificate before proceeding.

One APK supports ARM64 Android 8.0 (API 26) and later. It targets API 35,
aligns native code for 16 KiB pages and requests only Internet access.
It uses the available landscape window, shifts controls clear of camera
cutouts, and draws extra sky at the sides on wide displays. A narrow
window can have margins. The app resizes again when the window changes.
On a Flip, use the open main display.

**Display** shows the current drawing resolution. **Automatic** uses the
window resolution up to 1440 pixels high, capped at 720 on low-RAM devices
or while Android Battery Saver is active. **High detail** keeps the 1440
cap even in Battery Saver; **Save power** keeps the 720 cap. Small windows
scale down from a minimum 540-pixel drawing height. Controls stay in the
same place when changing detail. The Android app uses Vulkan when available
and can draw the globes entirely on the CPU.

**Storage and privacy.** Android keeps the applied site, theme, tab,
display quality, built-in spacecraft, Orbit view, mask and Doppler reference,
Weather layer, chart windows, Sky selection and pointing, and Signal view
and playback rate in private preferences. An open editor, a draft address,
a held clock and downloaded observations are excluded from preferences.
The [address search](#observer-location) is optional. The existing offline
cache for public orbital elements and launch schedules is separate.
Preferences and files are excluded from Android backup and device transfer.
Selecting a YouTube video loads the player in Android WebView or the Studio
browser. Android starts connecting for the preview image and player icons
at the same time. YouTube may use cookies and web storage. Opening the list
alone makes no request to YouTube.

### Building for Studio

The reference device is a Moto G Power 5G (2023), ARM64 Android 14. The
test app requires API 26 or later. For a first test install, set `JAVA_HOME`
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

`./fcm build` draws the bundled Observatory scene at 2400 × 1080 by
default, the Moto G Power's full landscape resolution. This is the same
as `./fcm build --render-scale 2`. Use `./fcm build --render-scale 1` for
1200 × 540. Both builds use the same app ID and touch coordinates.
Custom scenes and the USB preview stay at 1200 × 540.

The release and 2× build use Vulkan compute for the Launch, DSN, Orbit, Weather and location globes.
The GPU projects the land mask, shades the disk and blends the aurora or
HF radio grid when available. The CPU draws the glow while the GPU works,
then copies the disk into the RGB565 frame and adds the rim and markers.
Station reports, Sky, Scope, Signal and controls stay on the CPU. A retained frame skips
both renderers. Studio, custom apps and the 1× build use the CPU throughout.

The release and 2× Vulkan build use frame pacing by default and target 30 fps for
local animation. It requests 60 Hz for its window and follows the display
rate Android selects. It posts the finished frame at the start of the next
scheduled draw: every two refreshes at 60 Hz, three at 90 Hz or four at
120 Hz. This can smooth motion at the cost of some display latency. Slow
draws still miss refreshes. Touches discard any waiting frame and use
immediate posting through 250 ms after release. The first frame and idle
wake-ups also post immediately. USB preview, 1× and `--cpu-only` use
immediate posting without a refresh rate preference.

The build compiles and validates `android/globe.comp` with the NDK's `glslc`
and `spirv-val`. The CPU draws the first frames while a background thread
prepares Vulkan. The device needs Vulkan 1.1, compute, 16-bit storage buffers
and cached host-visible memory for acceleration. If setup or a dispatch
fails, the app renders the globe in C for the rest of that activity.
Check the `Observatory` log tag for the selected path. GPU floating-point
rounding can change individual pixels, especially along coastlines. For
CPU reference pixels or a build without Vulkan, use
`./fcm build --cpu-only`.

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

### Signing and publishing an update

Keep `com.flynncomm.observatory` and its signing certificate stable. Change
`version` in [android/release.json](android/release.json) before each new
publication. Use `major.minor.patch` with a major version from 1 to 99,999
and minor and patch versions from 0 to 99. Omit leading zeroes. The Android
version code is `major × 10000 + minor × 100 + patch` (1.1.1 → 10101).
Increase it for every update, including a rollback built from older sources.
The offline tests check [published versions and digests](android/published.json).
Signing requires a higher version than every entry and refuses to overwrite
either a versioned APK or its checksum.

Use the JDK, SDK and NDK listed above. Run `python3 -B tests/release.py`
for the offline checks. `make -C examples/display/android check-release`
compiles and inspects an unsigned release in temporary storage without
accessing a keystore. Run `./fcm release` on the signing Mac. The build
verifies the certificate fingerprint before signing and on the signed APK,
checks the manifest and 16 KiB alignment, and writes the versioned APK and
its `.apk.sha256` file in `examples/display/android/build/`. Use a fresh
test device or profile for the clean install. On a device with the previous
release, install the update in place and verify that settings survive.

Before tagging, run `./fcm verify-release /path/to/verification.json` with
the Android tools and GitHub CLI access to this repository. Record the
actual install results in that local JSON object:

| Fields | Values |
| --- | --- |
| `previous`, `version` | Latest published version and candidate version strings |
| `sha256`, `certificate_sha256` | Candidate APK and signing certificate SHA-256, lowercase hex |
| `clean_install`, `in_place_upgrade`, `preferences_retained` | Boolean `true` for each check that passed |

The command validates this record against the signed APK, checks alignment
and the manifest, and verifies both GitHub asset digests for every recorded
rollback version. It performs no device operations or uploads.
Tag the tested commit `observatory-v<version>` and publish the APK and
checksum in GitHub Releases. Download both assets and verify the checksum
and signer again. Append the version and verified APK digest to
`android/published.json`. Keep previous releases available.

The encrypted PKCS12 keystore lives outside the checkout at
`~/Library/Application Support/Observatory/Signing/observatory.p12`
(mode `0600`, alias `observatory`). The login Keychain item uses service
`com.flynncomm.observatory.release` and account `observatory`. Back up the
encrypted file to a private offline volume and store its password separately
in a recovery vault. Verify the backup on a trusted machine by pointing
`OBSERVATORY_KEYSTORE` to the restored file and running
`./fcm release --verify-recovery` in an interactive terminal. The tool
prompts for its password, checks the pinned certificate and signs and
verifies a temporary APK. Never put either secret in Git, a release, a command
argument or a CI log. Losing either can prevent future in-place updates.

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
That adapter provides UTC, handles explicit address lookups and fetches
the NOAA, CelesTrak, e-CALLISTO and [mission products](MISSIONS.md) the scene requests.
An empty list skips both services and the weather cache. Projects without
`fcm.json` keep the original defaults: both services and the USB button
are enabled. Disabling `usb_button` frees the lower-right touch area on
Android; use `./fcm dev -s "$phone" --app ../meter` to connect and stop
the host to disconnect. Remove the corresponding label from your scene.

Studio watches the descriptor, the listed sources, sibling `.h` and `.inc`
files, the shared application headers and the framework sources. It also
tracks compiler-reported project includes, including nested headers. The initial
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
to lift before accepting the next press, even if the contact began while
the renderer was down. The app should draw a complete
frame. By default Android reserves the lower right (`950 ≤ x < 1160`,
`y ≥ 473`) for USB connection control.

Studio and custom Android scenes use a 1200 × 540 `FcmFrame`. Other targets can
use the graphics library independently with their own sizes, strides and
clockwise rotation. Include `fcmcpux_stage.h` and compile `src/canvas.c`
and `src/stage.c` with C11 and `-lm`, or link the macOS SDK. The caller
owns the framebuffer and zero-initialized `FcmStage`. Call `fcm_begin`,
draw through `stage.canvas`, then call `fcm_end`. Optional `fcm_region`
entries take stable unique string IDs and rectangular bounds. Check
`FCM_PRESS`, `FCM_HIT` (including drags outside) and `FCM_RELEASE`.
The last position of a fast drag may arrive with `FCM_RELEASE` alone.
Observatory treats a release at `(0,0)` as having no position for
compatibility with older recordings.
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

`fcm_reuse` requires no contact in either of the last two samples. To
reuse a frame while a finger rests on a particular control, call
`fcm_reuse_contact(stage, id)` with its region ID. It accepts only a
stationary press already captured by that region. Keep any gesture timers
or velocity updates running and redraw when their visible effects change.

## Test without a screen

These checks run locally without a browser, Android tools or a phone.
Choose fresh output paths for the PNGs.

```sh
./fcm test --frames 48 --out opening.png
./fcm test --frames 140 --out orbit.png
python3 -B tests/studio.py
```

## Record and replay input

Recording is interactive. The first command opens Studio. Exercise the
scene, then stop Studio with Ctrl+C. The second command verifies the
recording offline and writes the last frame:

```sh
./fcm dev --record demo.jsonl
./fcm test --replay demo.jsonl --out replay.png
```

Recordings store per-frame input, settings, sampled Mac statistics and
CRC-32 of the encoded tile update. With the weather service enabled they
also record fractional UTC minutes, feed status and normalized product updates.
The location dialog records a ticket on dismissal or a ticket and selected
coordinate pair on confirmation. Search text and result labels stay out
of the recording. A recording starts with a fresh app
and ends at the first successful reload or session exit. Use a new path
and replay with the same app, compiler and machine. A different floating
point implementation can change pixel rounding. Replay reports the first
different frame and exits nonzero. Replay needs no USB device or browser.

## Compare the Android and desktop implementations

For an optional cross-platform check, set `JAVA_HOME` and `ANDROID_HOME`
as above and run `python3 -B tests/studio.py --weather-java /path/to/android-json.jar`.
CI uses `com.vaadin.external.google:android-json:0.0.20131108.vaadin1` from
Maven Central for the host JVM only. This check compares nine NOAA products,
nine GP packets, two solar radio and four mission products byte for byte and exercises
FITS validation, telescope selection, retries, a long absence from Weather,
Android touch cancellation, resizing, cutouts, display modes, coordinate
parsing and place results.

The globe uses Natural Earth 5.1.2 public-domain 1:110m land data. The
source checkout can regenerate `land.inc` with `python3 -B tools/earth.py`.
The stroke alphabet and original code are MIT licensed, © 2026 FLYNNCOMM, LLC.
