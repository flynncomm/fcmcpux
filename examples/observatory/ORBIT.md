# Orbit data and calculations

Orbit predicts positions from public general perturbations (GP) elements.
The app has no receiver, imaging schedule or spacecraft health feed.
Use the predictions for exploration. They are unsuitable for navigation,
collision avoidance, antenna safety or commanding a spacecraft.

## Sources and time

`orbit.c` contains a small offline snapshot retrieved on **2026-12-27 UTC**
from [CelesTrak](https://celestrak.org/NORAD/documentation/gp-data-formats.php).
The nine objects, in adapter order, are ISS (25544), Landsat 8 (39084),
Landsat 9 (49260), Hubble (20580), NOAA 20 (43013), NAVSTAR 78 (44506),
GOES 18 (51850), GOES 19 (60133) and SES-1 (36516).

Studio and Android request one object at a time, by catalog number, using
`https://celestrak.org/NORAD/elements/gp.php?CATNR=25544&FORMAT=JSON`.
Orbit and Scope's Doppler view request elements for the selected spacecraft
only. This includes the default ISS at startup. Neither location nor pass queries go to
CelesTrak. Each adapter records attempts and stores the last validated GP
JSON locally (Android app files or `~/.cache/fcmcpux/orbits/` in Studio).
The refresh interval is six hours per object, including after errors.
`./fcm dev --offline` allows cache reads and disables network requests.
Headless tests and replay use only their supplied inputs and bundled data.

Epoch is the time to which the orbital elements refer. Age is measured
against the wall clock even when exploring another time. The newer of the
bundled and received solutions takes precedence. **Stale GP** appears
after 72 hours. Beyond 14 days from epoch, the default switches to an
**Archive UTC** preview at the element epoch. A missing clock also uses
the archive. Scrubbing is bounded to 16 days either side of epoch. The
limits are display policies, not error bounds. Maneuvers, drag and new
solutions can change a prediction even within a few hours. Unselected
map markers use the best locally available solution for each object.

The two adapters convert the OMM-compatible JSON to a product byte
(6–14), epoch minute and NORAD number (unsigned 32-bit), followed by
eight binary64 values in `Elements` order. All fields are big endian.
The validator accepts only the supported range of low-eccentricity orbits.
Studio records the normalized packets and UTC to the second. Replay
does not consult the network, local cache or system clock.

## Geometry

- SGP4 uses WGS-72 constants, improved mode and the deep-space branch
  where applicable. Speed is the magnitude of the TEME velocity. The
  period is 1 / mean motion; mean apsides use the recovered semimajor
  axis and the model Earth radius.
- Greenwich mean sidereal time rotates TEME into Earth-fixed axes. UTC
  approximates UT1; polar motion and nutation corrections are omitted.
  The map and observer use WGS-84 geodetic coordinates. The observer is
  at sea level. Azimuth runs clockwise from true north. Positive range
  rate means receding. Orbit and Scope calculate first-order Doppler shift
  in Hz as `−reference_Hz × range_rate_km_s / 299792.458`. The user selects
  a [reference frequency](#doppler-references).
  Scope samples the pass at 361 evenly spaced times. It calculates the
  cursor position directly with SGP4 and refines closest approach by
  bisecting a change in range rate from negative to positive.
- Passes use geometric elevation, without terrain or refraction. Search
  starts at the selected UTC, includes a pass in progress and lists up to
  four passes in 24 hours. The scan step is the smaller of 180 seconds and
  1/240 period. Threshold crossings and peaks are refined to 0.1 second.
  Brief grazing events can fall between samples. AOS and LOS indicate
  elevation-mask crossings. Actual reception depends on the radio link.
- The coverage ring uses a sphere of radius 6,371 km. The terminator and
  cylindrical Earth shadow use the same solar approximation as Weather.
  There is no penumbra, cloud or brightness model. Dark sky at pass peak
  means the Sun is at least 6° below the observer's horizon. The Sky
  preview projects each topocentric direction into the chart's J2000
  frame using inverse precession. The displayed horizon uses the nearest
  UTC minute. The GEO plot is relative to the current subpoint; drift
  measures longitude change over 24 hours.

## Doppler references

The labels describe nominal downlink frequencies. Neither a predicted
pass nor a frequency label verifies a transmission, contact or mode.
**Reference** denotes a user-selected frequency for comparison.

- [ARISS](https://www.ariss.org/contact-the-iss.html) lists 145.800 MHz
  for ISS voice, 145.825 and 437.825 MHz for packet, 437.800 MHz for the
  repeater downlink and 437.550 MHz for SSTV.
- [ESA's GPS signal plan](https://gssc.esa.int/navipedia/index.php/GPS_Signal_Plan)
  gives 1575.420, 1227.600 and 1176.450 MHz for L1, L2 and L5.
- GOES 18 and 19 use the GOES-R series center frequencies:
  [1694.100 MHz for HRIT/EMWIN](https://www.goes-r.gov/users/hrit.html)
  and [1686.600 MHz for GRB](https://www.goes-r.gov/users/grb.html).

## Landsat WRS-2

Source: USGS [Landsat WRS-2 descending path/row shapefile](https://www.usgs.gov/media/files/landsat-wrs-2-descending-path-row-shapefile),
public domain. `wrs.inc` stores the four corners of each of the 124 row
polygons on path 1 (rows 1–122, 247 and 248). Successive paths shift
west by 360/233 degrees. The generator checks every source vertex
except artificial cuts at ±180° against the corresponding rotated edges
in all 28,892 scenes. Maximum distance in longitude/latitude space for
this archive: 0.000837°. Regenerate with Python's standard library:

```sh
python3 -B tools/studio/wrs.py WRS2_descending_0.zip > examples/observatory/wrs.inc
```

A tap chooses the nearest four-corner mean by great-circle distance.
Scenes overlap and the nearest center can be outside the tapped area,
especially near the poles. The nearby grid is a local subset. Overflight
search refines minima of the distance from the propagated Landsat
subpoint to the scene center over a repeat cycle. It reports the first
descending approach within 92.5 km, using half the nominal swath.
This does not establish whether an image will be acquired or published.
See [USGS acquisition planning](https://www.usgs.gov/landsat-missions/landsat-acquisitions).

## SGP4 software notice

`SGP4.c` and `SGP4.h` come from the [C port by aholinch](https://github.com/aholinch/sgp4/tree/552cb1489a52c3023ae70cb6c7e239e84c5950fe/src/c)
of David Vallado's SGP4 implementation, with a source note and whitespace
normalization. `tests/canvas.c` checks cases 6251 and 24208 from the
accompanying Vallado verification data. See also
[Revisiting Spacetrack Report #3](https://celestrak.org/publications/AIAA/2006-6753/).

This is free and unencumbered software released into the public domain.

Anyone is free to copy, modify, publish, use, compile, sell, or
distribute this software, either in source code form or as a compiled
binary, for any purpose, commercial or non-commercial, and by any
means.

In jurisdictions that recognize copyright laws, the author or authors
of this software dedicate any and all copyright interest in the
software to the public domain. We make this dedication for the benefit
of the public at large and to the detriment of our heirs and
successors. We intend this dedication to be an overt act of
relinquishment in perpetuity of all present and future rights to this
software under copyright law.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR
OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.

For more information, please refer to <http://unlicense.org>
