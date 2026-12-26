# Observatory · offline map data

The C code is MIT licensed, © 2026 FLYNNCOMM, LLC. The separate
`gazetteer.inc` table contains an adaptation of [GeoNames](https://www.geonames.org/)
under [Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/)
and public-domain data. Keep these credits and the license link with
copies and identify any further changes. Public-domain material remains
in the public domain. The display kit includes this file. Keep it next
to `gazetteer.c` when copying the example; the Android builder includes
it as `assets/PLACES.md`. The desktop SDK and firmware omit the table.

## Sources and coverage

The map uses a snapshot taken on December 25, 2026. Dates of individual
measurements and facility records vary. These locations are approximate
reference points. Use current official sources for navigation, access,
transit service and flight operations.

- **Cities, towns and stations:** [GeoNames geographical database](https://download.geonames.org/export/dump/readme.txt),
  `allCountries.zip`, CC BY 4.0, provided as is without warranty. The globe
  lists populated places with at least 100,000 residents, national capitals
  and first-order administrative seats with at least 25,000 residents.
  Local maps add smaller first-order seats and towns with at least 5,000
  residents (1,000 in the US). These are population and feature-code
  filters; a label can describe a municipality, district or settlement.
  International rail, metro and bus stations use `RSTN`, `MTRO` and
  `BUSTN`. Coverage is uneven, especially for bus stations.
- **Aviation:** [OurAirports](https://ourairports.com/data/),
  [airports.csv](https://github.com/davidmegginson/ourairports-data/blob/0923161ce2b82aa6eb3f6342c404ecd1ea5d0874/airports.csv),
  public domain. Includes heliports, medium and large airports, and small
  airports with an IATA code or scheduled service. A helicopter landing
  site may be private, restricted or for emergencies only.
- **US passenger facilities:** US Department of Transportation, Bureau
  of Transportation Statistics, [National Transportation Atlas Database,
  Intermodal Passenger Connectivity Database](https://services.arcgis.com/xOi1kZaI0eWDREZv/arcgis/rest/services/NTAD_Intermodal_Passenger_Connectivity_Database/FeatureServer/0),
  public domain. This **2022** inventory supplements GeoNames with
  intercity bus stops and terminals, light and heavy rail, intercity and
  commuter rail. Names and operations may have changed since collection.
- **US ZIP areas:** US Census Bureau [2025 national Gazetteer file](https://www2.census.gov/geo/docs/maps-data/data/gazetteer/2025_Gazetteer/2025_Gaz_zcta_national.zip),
  public domain. Lookup uses the representative internal point of each
  of 33,791 [ZIP Code Tabulation Areas](https://www.census.gov/programs-surveys/geography/guidance/geo-areas/zctas.html).
  The point can be many kilometers from an address. Some valid postal
  codes have no Census area. The keypad accepts five digits including
  leading zeros.
- **Shorelines:** [Natural Earth](https://www.naturalearthdata.com/),
  public domain, [5.1.2](https://github.com/nvkelso/natural-earth-vector/tree/f1890d9f152c896d250a77557a5751a93d494776/geojson)
  1:50m land and lake outlines for the local map. The globe uses the
  existing 1:110m land mask. Generalization at these scales can omit or
  displace small islands, harbors and other features.

## Coordinates and display

The generator selects features, rounds coordinates to 0.00001°, groups
matching points within a category, abbreviates or truncates names for the
ASCII stroke alphabet and adds country, US state or airport codes. It
transliterates Latin letters such as `ø` and `Æ`. For an airport name
outside that alphabet it uses the facility ID and available municipality.
The number of decimal places indicates storage precision. Source accuracy
varies. The generator also extracts the shoreline rings. The tables are
read-only; only the application links them.

The globes use an orthographic projection with north up. The gold dots
mark major city locations from the index. In the location editor the center
is the pending observing site. Rings mark quarters of the displayed radius
(200, 40, 10 or 2 km). Distances use great circles on a sphere of radius
6,371 km. Arrows show initial directions from the center; at a pole or
coincident point the arrow becomes a dot. At local scale the list skips
landmarks within one meter of the center. Pan to refine the crosshair
without snapping to a marker. **Apply** updates Orbit, Sky and Weather together.

## Rebuild

Normal builds use the checked-in table, with no downloads. To regenerate,
run from the repository or extracted kit root:

```sh
python3 -B tools/gazetteer.py --fetch --check
python3 -B tools/gazetteer.py --check
```

The first command downloads missing or mismatched inputs (about 440 MB
for a fresh cache) into `build/places/data`. Only downloads that match
the pinned SHA-256 replace cached files. The second command verifies and
uses that cache offline. Set `--cache` to use another directory.
Some upstream URLs serve changing snapshots, especially the
daily GeoNames export. If an input changes, exact reproduction requires
the original cached snapshot. To adopt an update, review its terms and
fields, update the corresponding pin in `tools/gazetteer.py`, regenerate
without `--check`, review the changes and run `make test-canvas test-studio`.
