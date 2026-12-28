# Observatory Sky · catalog and credits

The C code is MIT licensed, © 2026 FLYNNCOMM, LLC. The adapted data tables
`catalog.inc` and `sky_v1.inc` are distributed separately under
[Creative Commons Attribution-ShareAlike 4.0 International](https://creativecommons.org/licenses/by-sa/4.0/).
Keep these credits and the license link with the data, identify changes,
and share adaptations of the database under the same terms. The upstream
public-domain facts remain public domain. This notice ships in the display
kit and in `assets/SKY.md` inside the Observatory APK. When copying the
example to a new project, keep `SKY.md` beside `catalog.c` and `sky.c`;
the Android builder includes the project's own notice. The desktop SDK
and the portable rendering libraries contain no sky catalog.

## What the chart shows

The fixed J2000 equatorial atlas covers the celestial sphere by panning.
Choose **Location** in Sky or Weather to add a time-dependent horizon
and Sun. Directions are stereographically projected
with celestial north up and east left at the chart center. The degree
readout measures the width of the unobstructed chart above the filter row.
The projection continues behind the controls to the edges of the display.
Faint lines mark right ascension and declination. A position
angle (PA) runs from local north through east, modulo 180°. The chart
transforms that local direction with the differential of its projection.

| Mark | Meaning |
| --- | --- |
| Cyan band | Galactic equator, normal at RA 192.85948°, Dec +27.12825° ([ICRS Galactic pole](https://github.com/liberfa/erfa/blob/master/src/icrs2g.c)). The glow is a visual guide. |
| Gold line | J2000 mean ecliptic (Earth's orbital plane), obliquity 23°26′21.448″, pole RA 270°, Dec +66.560709° ([JPL reference frames](https://naif.jpl.nasa.gov/pub/naif/toolkit_docs/C/req/frames.html)). |
| Dashed pink line | Direction of the Sun's equatorial plane, pole RA 286.13°, Dec +63.87° ([IAU Sun, JPL planetary constants](https://naif.jpl.nasa.gov/pub/naif/generic_kernels/pck/pck00011.tpc)). It is tilted about 7.25° to the ecliptic. |
| Violet line and shading | Local geometric horizon and the part of the sky below it. **Zenith** is the point directly overhead. Compass labels mark bearings on the horizon. |
| Stars, gold circles, pink crosses | Stars, clusters and nebulae. Stellar brightness and color are stylized from apparent magnitude and B−V where available. |
| Cyan axis | Projected major axis. The magnified diagram uses the apparent axis ratio when available. An elliptical image alone cannot establish a disk tilt. |
| Mint grid | A circular disk model, foreshortened by cos(inclination). Zero is face-on, 90° is edge-on. Zoom or use **Disks** to see the orientations in a crowded field. |
| White dashed outline | Approximate apparent dimensions at chart scale, when resolved and both diameters and orientation are available (or the diameters are equal). The ellipse follows the image PA, labeled **Size PA** when different from the displayed axis. The selection reticle, disk symbols and other markers have illustrative sizes. |

**Compare planes** translates the planes to a common origin and shows their
orientations at illustrative radii. Each line through the center is a plane
normal. The angles are the acute separations of the planes in 3D. Given
line of sight `s`, local east `e`, north `n`, position angle `p` and
inclination `i`, the two candidate normals are
`s cos(i) ± (e cos(p) − n sin(p)) sin(i)`. The table does not identify the
near side or direction of rotation. **Flip tilt** swaps these solutions;
they coincide as planes for face-on and edge-on entries. **Earth view**
looks along the selected sight line. If a disk is unavailable the diagram
omits it. **Plane offset** on the catalog card
is the absolute angular distance from a sight line to each great circle.

## Local horizon and event times

`observer.c` takes a site in decimal degrees (north and east positive)
and a UTC Unix minute from the adapter. It adds longitude to Greenwich
mean sidereal time to build east, north and zenith vectors of date, then
applies inverse [IAU 1976 precession](https://github.com/liberfa/erfa/blob/master/src/prec76.c)
to put them in the J2000 catalog frame. Projecting a sight line onto
these axes gives geometric altitude and true azimuth. Azimuth is undefined
at the zenith, nadir and geographic poles. The Sun uses the same approximate
solar ephemeris as the Weather terminator. The plane comparison reports
the acute angle between the zenith and each plane normal, treating opposite
normal directions as equivalent.

For latitude `φ`, declination of date `δ` and hour angle `H`, the daily
arc follows `sin(alt) = sin(φ) sin(δ) + cos(φ) cos(δ) cos(H)`. Solve for
the two zero-altitude crossings and upper transit (`H = 0`) at a sidereal
rate of 360.985647° per mean solar day. Each event is the next one, rounded
to the nearest minute; `+` marks a change of UTC day. A tangent gives
no crossing. A fixed altitude gives no unique peak. The graph samples
every ten minutes. Daylight starts with the Sun's center above 0°;
twilight boundaries are −6°, −12° and −18°.

These are estimates for planning a view. UTC approximates UT1. The model
omits nutation, aberration, parallax, stellar proper motion, observer
height, terrain and refraction. It includes no Moon or planet ephemerides.
Azimuth near the zenith and event times near a grazing horizon are
particularly sensitive to small errors.

## Sources and transformations

The catalog contains 22,846 entries, including 9,026 HYG stars and
11,935 individual galaxy entries. There are also galaxy systems, stellar
associations, open and globular clusters, double stars, several types of
nebulae, H II regions, novae and supernova remnants. These are catalog
entries; different surveys can resolve a system into different components.
11,921 individual galaxies have a projected PA. 2,621 have a disk model.
12,107 entries have a distance estimate. These are selected samples with
different selection effects, precision and underlying methods. Check the
original sources and their uncertainties before scientific use.

- **HYG**: David Nash (Astronomy Nexus),
  [HYG 4.1](https://github.com/astronexus/HYG-Database/tree/c7f7f883fe678cc7680169a50ccd7dcc49b060ce/hyg),
  CC BY-SA 4.0, compiled from Hipparcos, the Yale Bright Star Catalogue
  and Gliese. Included stars through V = 6.5 plus fainter named entries,
  excluding the Sun. Prefer HIP numbers, falling back to HYG IDs.
  Convert RA hours to degrees. Exclude distance sentinels ≥100,000 pc
  and ambiguous zero radial velocities.
- **OpenNGC**: Mattia Verga,
  [OpenNGC and addendum](https://github.com/mattiaverga/OpenNGC/tree/d839b002484f4de9b3c3ead060df2bf12bc1e072),
  [doi:10.21938/y.1ejWUD_MQ6b_eDFoVbbw](https://doi.org/10.21938/y.1ejWUD_MQ6b_eDFoVbbw),
  CC BY-SA 4.0. Convert sexagesimal coordinates to degrees; keep the first
  common name, constellation, Messier designation, class, morphology,
  diameters, PA, V magnitude (B fallback), radial velocity and redshift
  where supplied. Drop duplicates, nonexistent objects, single-star entries,
  unclassified entries except M73, and the invalid PA sentinel 32767.
  M102 is marked as a duplicate in this source. We retain 109 Messier IDs.
  Upstream credits: NASA/IPAC Extragalactic Database (NED), operated by
  the Jet Propulsion Laboratory, California Institute of Technology, under
  contract with NASA; HyperLEDA; SIMBAD, operated at CDS, Strasbourg,
  France; NASA HEASARC; Harold Corwin's NGC/IC positions and notes; and
  common names from sources including Wikipedia. See the original
  `Sources` column for individual field credits.
- **CS4G**: [Complete Spitzer Survey of Stellar Structure in Galaxies](https://irsa.ipac.caltech.edu/data/SPITZER/S4G/overview.html),
  [doi:10.26131/IRSA425](https://doi.org/10.26131/IRSA425), public data
  under [IRSA terms](https://irsa.ipac.caltech.edu/data_use_terms.html)
  (CC0). See Sheth et al. (2010), Muñoz-Mateos et al. (2013), Querejeta
  et al. (2015), Watkins et al. (2022) and Sánchez-Alarcón et al. (2025).
  This research has made use of the NASA/IPAC Infrared Science Archive,
  which is funded by the National Aeronautics and Space Administration
  and operated by the California Institute of Technology. This work is
  based on observations made with the Spitzer Space Telescope, operated
  by the Jet Propulsion Laboratory, California Institute of Technology
  under a contract with NASA. The table includes literature values
  from HyperLEDA and NED.

  `cs4gcat` adds estimated distances (Mpc converted to pc), morphology,
  PA and catalog inclinations. Accept inclinations only for unambiguous
  spiral or lenticular types. Catalog inclinations can themselves be
  estimates from photometry. For NGC 216 keep the reduction with the
  measured axis ratio. Match individual galaxies by ID or duplicate alias
  **and** separation ≤1 arcminute. Keep conflicting positions or object
  classes separate. Unmatched rows use CS4G coordinates, B magnitude,
  velocity, and diameters from `logd25` and nonzero `logr25`. Since
  `pa=0` includes missing values in this table, fall back to OpenNGC PA
  (including a valid zero) or, when absent, the 3.6 μm isophotal
  `pa1_25p5` fit with positive ellipticity (tagged **IR**).
  Retain the OpenNGC PA with its angular dimensions where available.
  Omit 14 disk inclinations with simultaneous zeros for PA, inclination
  and `logr25`: we cannot distinguish a face-on disk from missing data.
  A catalog value of 90° is an edge-on model limit. The precision of the
  printed number does not imply an exactly edge-on measurement.
- **VDM19**: [van der Marel et al. 2019](https://arxiv.org/html/1805.04079v2),
  adopted parameters for M31 (770 kpc, PA 37.5°, inclination 77.5°)
  and M33 (794 kpc, PA 21.1°, inclination 49°). These replace the
  corresponding OpenNGC PAs for the disk models.
- **Clouds**: for the Large Magellanic Cloud, [van der Marel & Cioni
  (2001)](https://arxiv.org/abs/astro-ph/0105339) measured a line of
  nodes at 122.5° ± 8.3° and an inclination of 34.7° ± 6.2° using stellar
  brightness variations. The visible major axis in OpenNGC is 170°. The
  circular grid represents the tilt only; the galaxy has an intrinsically
  elongated disk. Adopt eclipsing-binary distances of 49.59 kpc for the
  LMC ([Pietrzyński et al. 2019](https://arxiv.org/abs/1903.08096)) and
  62.44 kpc for the SMC ([Graczyk et al. 2020](https://arxiv.org/abs/2010.08754)).
  The SMC has only a projected axis here.
- **K06**: for M104, adopt the Sombrero disk PA of 90° and inclination of
  84° used by [Krause, Wielebinski & Dumke (2006)](https://arxiv.org/html/astro-ph/0510796v1).
  CS4G gives 89.5° and 59.42° for the galaxy. The disk is much flatter
  in projection than the galaxy with its prominent bulge.
- **Hubble**: 51 additional rounded distance facts in light-years from
  [NASA's Hubble Messier Catalog](https://science.nasa.gov/mission/hubble/science/explore-the-night-sky/hubble-messier-catalog/).
  See the `messier-N/` page for each `HUBBLE_LY` entry in the generator.
  No photos or descriptive text are included.

## Rebuilding and extending the example

Normal builds and tests use the checked-in table offline. From the root:

```sh
python3 -B tools/sky.py --fetch --check   # populate build/sky and verify
python3 -B tools/sky.py --check           # same check with cached CSVs
python3 -B tools/sky.py                   # regenerate after a reviewed change
```

`--cache PATH` selects another input directory. SHA-256 pins cover all four
CSV inputs including the exact ordered IRSA TAP result. A new upstream
revision or changed server serialization requires review. The generator
normalizes names for the instrument alphabet, removes numeric padding on
common IDs and places a short tour first. The remaining entries are
ordered by Messier status, naming, apparent magnitude and ID.

`tools/string_pool.py` stores each distinct text value once in `catalog.inc`.
The first five fields of each `SkyObject` are byte offsets. Use `sky_id`,
`sky_name`, `sky_kind`, `sky_subtype` and `sky_constellation` to read the
corresponding strings. Missing text returns an empty string. The table and
strings are read-only and require no allocation or decoding at startup.

The Android preference schema 2 saves the selected object's full ASCII ID
separately from the chart center. `sky_v1.inc` contains only the IDs from
the 1.0.0 and 1.0.1 catalog, in the original order, so the reader can
translate each old row number. Keep this table frozen when regenerating
the catalog. If an ID disappears, the reader keeps the pointing and site
and returns the selection to the first object.

Use `SkyObject` in `sky.h` as a baseline for a new adapter. Provide a
stable ID, source, class and J2000 coordinates. Retain the band with
apparent magnitude, diameters in arcminutes, PA and inclination in degrees,
distance in parsecs, heliocentric velocity in km/s and dimensionless
redshift when available. Leave unknown numeric measurements as `NAN`;
the UI shows `--`. Store the PA for the apparent dimensions in `image_pa`
when the disk model uses a separate PA. Never infer distance from a
velocity alone. Add a source flag, credits, unit conversions and cross-match rules in the
generator, then update the validation counts and the Observatory state
schema if IDs change order. `catalog.c` provides the read-only objects,
filters, search and projections. `sky.c` contains the chart, gestures,
data cards and plane diagram. `observer.c` handles the location editor
and local geometry. None of these files is needed by firmware.
