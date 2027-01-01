# Launch and Deep Space Network data

The clock at upper right is UTC from the host or phone. The age beneath it
is the schedule download age (LL2) or the age of NASA's antenna report
(DSN). These views run independently of the Orbit clock and Signal replay.
Downloads are public HTTPS requests and omit the observer's coordinates.
No account or API key is needed. Studio's offline mode disables all requests.

## Schedule and mission reports

[Launch Library 2](https://thespacedevs.com/llapi) by The Space Devs
supplies launch sites, windows, vehicles, missions, webcast flags, updates,
[status](https://ll.thespacedevs.com/2.3.0/config/launch_statuses/) and
[time precision](https://ll.thespacedevs.com/2.3.0/config/net_precisions/).
While the schedule is open, one detailed query returns up to 32 launches
in order of nominal launch time (NET), starting at midnight UTC five
days ago. The list can end before later missions. The free service allows
15 requests per hour. Phones on the same Wi-Fi can share that allowance.
Routine refreshes are 20 minutes apart, allowing four active phones to
make 12 scheduled requests in an hour. Earlier releases, other clients
and retries can use more of the allowance. The UTC clock and countdown
continue to tick between downloads.

On Android, **Rate limited** means Launch Library returned HTTP 429.
Android and Studio use the provider's `Retry-After` delay (seconds or HTTP date,
bounded to one minute through 24 hours), or 20 minutes without a usable
header. Connection errors normally retry after five minutes. A response
that fails validation still counts against the normal refresh interval.
Both retain the remaining wait across restarts. Android shows a retry
timer; Studio prints the delay when a download fails.
Requests resume automatically when **Pads**, **Plan** or **Objects**
is open. Switching to **F9 replay**, **DSN** or another tab stops new
schedule requests.

If a refresh fails or the download is 20 minutes old, **Saved schedule**
shows the time of the last successful download. Mission status and videos
belong to that snapshot. The live webcast indicator and countdown stay
off until a fresh schedule arrives. Saved schedules expire after 24 hours.
On a first install there may be no snapshot to show during a rate limit.

**Go** means the provider has a launch time. Only launches with second
or minute precision count down. At zero, **Awaiting report** remains
until the source changes. **In flight**, **Deployed**, **Success** and
failure states come from the provider. Elapsed time is calculated from
the listed T-0. The latest available update can lag the flight.

**Brief** and **History** share a bounded text field per launch: up to
1,280 characters of description and 25 dated reports of up to 200
characters each, in provider order, within 1,800 bytes including timestamps
and separators. Text is normalized for the stroke alphabet. A refresh
keeps the selected launch by ID and the selected report by timestamp
when available.

**Videos** offers up to three distinct YouTube, X broadcast or Weibo Live
links. The adapters keep only recognized video identifiers and titles.
Observatory builds HTTPS addresses from fixed hosts. Selecting a YouTube
title loads the standard YouTube player. Tap **Play** to start or **Open
on YouTube** to leave the app. X and Weibo links open externally. Headless
replay and offline Studio never load a player or open a link. **Video
listed** and **Webcast live** are provider flags and can appear without
a supported link.

**Plan** displays the first 40 named whole-second offsets within a week
of T-0, sorted chronologically. Markers are spaced by sequence. Their
positions have no altitude or distance scale. All are scheduled events,
including events whose scheduled times have passed. The launch feed
provides no universal live rocket position, velocity or stage telemetry.

## Newly catalogued objects

[CelesTrak's last 30 days of launches](https://celestrak.org/NORAD/elements/gp.php?GROUP=last-30-days&FORMAT=JSON)
supplies GP elements. Observatory retains up to 1,024 supported objects
by highest catalog number. It matches the year and launch number in the
international designator, for example `2026-293` and `2026-293A`. A match
identifies the launch, not the role of the object. Stages and debris may
appear alongside payloads. Publication can lag deployment; some orbits
are absent, unnamed or outside the supported range in `elements.h`.

Subpoints, altitude, speed, passes and Doppler are calculated with
[SGP4](ORBIT.md). The object view hides predictions farther than 14 days
from the element epoch. Orbit can still show the epoch as an archive.
The selected object follows its catalog number and full designator
through updates; a missing or older solution leaves the selection intact.
The nine built-in spacecraft remain available from Orbit's picker.

The recent object list refreshes at most once per six hours. Like the
launch list, the last good response and attempt time are kept in Studio's
`~/.cache/fcmcpux/orbits` or the app's private cache. The recent object
list expires after 24 hours.

## Falcon 9 replay

The Iridium NEXT 8 mission launched on 2019-01-11 at 15:31:33 UTC.
Credit: SpaceX webcast, captured by shahar603 in the public-domain
[Telemetry-Data archive](https://github.com/shahar603/Telemetry-Data/tree/b245d3b81aa36b7941ec10f3f4b508999d106a6d/Iridium%20NEXT%208/JSON).
The app downloads `stage1 raw.json` once per session on demand. It uses
first-stage readings only. The event buttons use rounded times from
`events.json`, including the start of the landing burn. No touchdown
time is inferred.

The archive has 12,593 readings through T+426.967 s. For each whole
second from 0 through 426 we keep the nearest sample within 100 ms.
Studio and Android require readings for at least 400 of those seconds.
Altitude in km and speed in m/s are rounded to tenths. The lines stop
at gaps (194–196 s and 253–255 s). As a transcription of a webcast,
the data can include display rounding, delays and reading errors.

## NASA Deep Space Network

[DSN Now](https://eyes.nasa.gov/apps/dsn-now/dsn.html) from NASA/JPL
provides the [antenna report](https://eyes.nasa.gov/dsn/data/dsn.xml).
The app requests another snapshot five seconds after a successful
download while DSN is open. It retries failures after a minute and hides
reports older than 45 seconds. A maintenance interval, test, mistaken
signal lock or pipeline outage can change the displayed activity.
The status alone cannot establish spacecraft health.

- Goldstone, Madrid and Canberra use representative site coordinates.
  Azimuth is clockwise from north; elevation is above the local horizon.
  The globe projects the dish direction onto the screen. Beam length and
  pulse speed are illustrative. The tip is not a spacecraft position.
  Dish shows a generic reflector aligned to the reported angles.
- Only active signals contribute readings. Separate rows preserve bands,
  directions and simultaneous receivers. A dish with no active signals
  can still report pointing angles, activity and wind in km/h. A blank
  wind field is unavailable; a reported zero is displayed as zero.
  Rates are bits per second with decimal prefixes. A dash means no
  positive rate or no reported measurement. If NASA marks a rate or
  power reading as `NaN`, the link and its other readings remain visible.
  [DSN Now's units](https://eyes.nasa.gov/apps/dsn-now/javascripts/main.js)
  are kW for transmitted power and dBm for received power.
- The DSN feed often omits valid ranging data. For supported negative
  spacecraft IDs, [JPL Horizons](https://ssd-api.jpl.nasa.gov/doc/horizons.html)
  supplies a separate **calculated** distance. The app requests a UTC day
  of geometric vector ranges relative to Earth's center (`500@399`,
  `VEC_TABLE=6`, km), including both midnights. It linearly interpolates
  ten-minute samples to NASA's timestamp. One-way light time is distance
  divided by 299,792.458 km/s. This excludes station offset, motion during
  transit and propagation delays. It is not a measured round trip.
- At most one new Horizons lookup starts per snapshot, with only one
  outstanding request. A result can appear on a later refresh. Tables
  are cached in memory by target and UTC day. A failed query delays new
  queries for a minute and that target for an hour. Without a valid
  solution the antenna report remains available.

Studio recordings store the normalized samples and report times. Replay
uses those inputs offline. Product numbers 0–19 retain their meanings;
20–23 are the schedule, DSN, recent GP list and booster respectively.
The additional navigation tabs change frame checksums relative to older
builds. Use the recording's original build for exact pixel verification.
