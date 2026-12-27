"""On-demand NOAA and CelesTrak products. No network work on the render loop."""
import base64
import csv
from datetime import datetime, timezone
import gzip
import io
import json
import math
from pathlib import Path
import queue
import re
import struct
import tempfile
import threading
import time
from urllib.request import Request

import download

SWPC = "https://services.swpc.noaa.gov/"
URLS = (SWPC + "json/ovation_aurora_latest.json",
        SWPC + "text/drap_global_frequencies.txt",
        "https://aviationweather.gov/data/cache/metars.cache.csv.gz",
        SWPC + "json/planetary_k_index_1m.json",
        SWPC + "products/noaa-scales.json",
        SWPC + "json/goes/primary/xrays-6-hour.json")
GP = len(URLS)
NORAD = (25544, 39084, 49260, 20580, 43013, 44506, 51850, 60133, 36516)
URLS += tuple(f"https://celestrak.org/NORAD/elements/gp.php?CATNR={n}&FORMAT=JSON" for n in NORAD)
WIND, IMF, FLARES = range(len(URLS), len(URLS)+3)
URLS += (SWPC + "json/rtsw/rtsw_wind_1m.json",
         SWPC + "json/rtsw/rtsw_mag_1m.json",
         SWPC + "json/goes/primary/xray-flares-7-day.json")
REFRESH = 6*3600
PERIOD = (300, 120, 300, 120, 120, 120) + (REFRESH,)*len(NORAD) + (120, 120, 120)
LIMIT = 2_000_000
MAX_PACKET = 5 + 8192*16  # largest normalized product in weather.h


def minute(stamp):
    dt = datetime.fromisoformat(stamp.rstrip("Z"))
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=timezone.utc)
    return int(dt.timestamp() // 60)


def aurora(data):
    obj = json.loads(data)
    at, valid = minute(obj["Observation Time"]), minute(obj["Forecast Time"])
    grid = bytearray([255]) * (360*181)
    for x, y, value in obj["coordinates"]:
        if not (0 <= x < 360 and -90 <= y <= 90 and 0 <= value <= 100):
            raise ValueError("Invalid OVATION sample")
        i = (90-y)*360+x
        if grid[i] != 255:
            raise ValueError("Duplicate OVATION location")
        grid[i] = value
    if 255 in grid or not at <= valid <= at+180:
        raise ValueError("Incomplete OVATION forecast")
    return at, struct.pack(">I", valid) + grid


def radio(data):
    text = data.decode("ascii")
    stamp = re.search(r"Product Valid At\s*:\s*([0-9-]+ [0-9:]+) UTC", text)
    if not stamp:
        raise ValueError("Missing D-RAP time")
    rows = [s for s in text.splitlines() if s.strip() and not s.startswith(("#", "--"))]
    if len(rows) != 91 or list(map(int, rows[0].split())) != list(range(-178, 180, 4)):
        raise ValueError("Unexpected D-RAP grid")
    grid = bytearray()
    for n, line in enumerate(rows[1:]):
        y, values = line.split("|")
        cells = [math.floor(float(v)*10 + .5) for v in values.split()]
        if int(y) != 89-2*n or len(cells) != 90 or min(cells) < 0 or max(cells) > 1000:
            raise ValueError("Invalid D-RAP row")
        grid.extend(struct.pack(">90H", *cells))
    return minute(stamp[1]), grid


def condition(wx):
    if "TS" in wx:
        return 3
    if any(code in wx for code in ("SN", "SG", "PL", "IC", "FZRA", "FZDZ")):
        return 2
    if "RA" in wx or "DZ" in wx:
        return 1
    return 4 if "FG" in wx or "BR" in wx else 0


def reading(value, offset=0):
    if value:
        n = math.floor(float(value) + .5) + offset
        if 0 <= n < 255:
            return n
    return 255


def surface(data):
    reports = bytearray()
    latest = 0
    for row in csv.DictReader(io.StringIO(data.decode("utf-8"))):
        try:
            code = row["station_id"]
            if not re.fullmatch("[A-Z0-9]{4}", code):
                continue
            lat, lon = float(row["latitude"]), float(row["longitude"])
            if not (-90 <= lat <= 90 and -180 <= lon <= 180):
                continue
            at = minute(row["observation_time"])
            if not (row["temp_c"] or row["wind_speed_kt"] or row["wx_string"]):
                continue
            report = struct.pack(">4sIHHBBBB", code.encode("ascii"), at,
                                 math.floor(lat*100+.5)+9000, math.floor(lon*100+.5)+18000,
                                 reading(row["temp_c"], 100), reading(row["wind_speed_kt"]),
                                 reading(row["wind_gust_kt"]), condition(row["wx_string"]))
        except (TypeError, ValueError, OverflowError, struct.error):
            continue  # a station can lack coordinates or a weather field
        reports.extend(report)
        latest = max(latest, at)
    if not 0 < len(reports) <= 8192*16:
        raise ValueError("Invalid METAR station count")
    return latest, reports


def series(data, xray=False):
    history = {}
    for row in json.loads(data):
        if xray:
            # SWPC has also published the flag with the spelling "contaminaton".
            if (row["energy"] != "0.1-0.8nm" or row.get("electron_contamination", False) is not False
                    or row.get("electron_contaminaton", False) is not False):
                continue
            value = row.get("flux")
            if type(value) in (int, float) and 1e-9 <= value <= 1:
                history[minute(row["time_tag"])] = math.floor(value*1e9+.5)
        else:
            value = row.get("estimated_kp")
            if type(value) in (int, float) and 0 <= value <= 9:
                history[minute(row["time_tag"])] = math.floor(value*3+.5)
    at = max(history)
    samples = [history.get(t, 0 if xray else 255) for t in range(at-359, at+1)]
    return at, struct.pack(">360I", *samples) if xray else bytes(samples)


def solar_wind(kind, data):
    """SWPC selects the primary instrument independently for each minute and product."""
    history = {}
    for row in json.loads(data):
        quality = row.get("overall_quality")
        if row.get("active") is not True or type(quality) not in (int, float) or quality != 0:
            continue
        v = row.get("proton_speed" if kind == WIND else "bz_gsm")
        if type(v) not in (int, float):
            continue
        if kind == WIND and .1 <= v <= 4000:
            value = math.floor(v*10 + .5)
        elif kind == IMF and -300 <= v <= 300:
            value = math.floor(v*100 + .5) + 30000
        else:
            continue
        history[minute(row["time_tag"])] = value
    at = max(history)
    return at, struct.pack(">360H", *(history.get(t, 65535) for t in range(at-359, at+1)))


def flares(data, now):
    rows = json.loads(data)
    if not isinstance(rows, list):
        raise ValueError("Invalid GOES report")
    peaks = {}
    for row in rows:
        if row["max_time"] is None and row["max_class"] is None:
            continue
        t = minute(row["max_time"])
        level = re.fullmatch(r"([ABCMX])([0-9]{1,3})\.([0-9])", row["max_class"])
        if not level or not 0 < t <= now+5:
            raise ValueError("Invalid GOES flare peak")
        peaks[t] = struct.pack(">IcH", t, level[1].encode("ascii"), 10*int(level[2])+int(level[3]))
    return now, b"".join(peaks[t] for t in sorted(peaks)[-256:])


def scales(data):
    now = json.loads(data)["0"]
    levels = [now[k]["Scale"] for k in "GSR"]
    if any(str(n) not in ("0", "1", "2", "3", "4", "5") for n in levels):
        raise ValueError("Missing current NOAA scale")
    return minute(now["DateStamp"] + "T" + now["TimeStamp"]), bytes(map(int, levels))


def elements(kind, data):
    record, = json.loads(data)
    catalog = NORAD[kind-GP]
    if (record["NORAD_CAT_ID"] != catalog or record.get("MEAN_ELEMENT_THEORY", "SGP4") != "SGP4"
            or record.get("TIME_SYSTEM", "UTC") != "UTC" or record.get("REF_FRAME", "TEME") != "TEME"
            or record.get("CENTER_NAME", "EARTH") != "EARTH"):
        raise ValueError("Wrong orbital solution")
    date = datetime.fromisoformat(record["EPOCH"].rstrip("Z"))
    if date.tzinfo or not 2000 <= date.year < 2100:
        raise ValueError("Bad orbit epoch")
    epoch = date.replace(tzinfo=timezone.utc).timestamp()
    values = [record[key] for key in ("MEAN_MOTION", "ECCENTRICITY", "INCLINATION",
                                      "RA_OF_ASC_NODE", "ARG_OF_PERICENTER", "MEAN_ANOMALY", "BSTAR")]
    if not (all(type(v) in (int, float) for v in values)
            and .95 <= values[0] <= 16.5 and 0 <= values[1] < .02 and 0 <= values[2] <= 120
            and all(0 <= v < 360 for v in values[3:6]) and abs(values[6]) < .1):
        raise ValueError("Invalid GP elements")
    return int(epoch//60), struct.pack(">I8d", catalog, epoch, *values)


def decode(kind, data, now=None):
    if GP <= kind < WIND:
        at, body = elements(kind, data)
    elif kind in (WIND, IMF):
        at, body = solar_wind(kind, data)
    elif kind == FLARES:
        at, body = flares(data, int(time.time()//60) if now is None else now)
    elif kind in (3, 5):
        at, body = series(data, xray=kind == 5)
    else:
        at, body = {0: aurora, 1: radio, 2: surface, 4: scales}[kind](data)
    if at <= 0:
        raise ValueError("Invalid NOAA time")
    return at, struct.pack(">BI", kind, at) + body


def fetch(kind):
    request = Request(URLS[kind], headers={"User-Agent": "FCMCPUx-Observatory/0.3 (flynncomm.com)"})
    orbit = GP <= kind < WIND
    limit = 16384 if orbit else LIMIT
    if kind in (WIND, IMF):
        # These 24-hour multi-spacecraft lists exceed the usual limit.
        request.add_header("Accept-Encoding", "gzip")
        limit = 6_000_000
    data = download.read(request, limit, timeout=10)
    if data.startswith(b"\x1f\x8b"):
        with gzip.GzipFile(fileobj=io.BytesIO(data)) as stream:
            data = stream.read(limit+1)
    if len(data) > limit:
        raise ValueError("Large product")
    return data if orbit else decode(kind, data)


def orbital_data(kind, folder, offline):
    # Remember attempts as well as successes across Studio restarts. Never
    # evict the last good solution on an HTTP, validation or clock error.
    path = folder / f"{NORAD[kind-GP]}.json"
    attempt = path.with_suffix(".attempt")
    now = time.time()
    saved = None
    try:
        if path.stat().st_size <= 16384:
            saved = decode(kind, path.read_bytes())
            if saved[0] > now//60+5:
                saved = None
    except (OSError, KeyError, TypeError, ValueError):
        pass
    if offline or (attempt.exists() and now-attempt.stat().st_mtime < REFRESH):
        return saved, not saved or (not offline and path.stat().st_mtime < attempt.stat().st_mtime)
    folder.mkdir(parents=True, exist_ok=True)
    attempt.touch()
    try:
        data = fetch(kind)
        product = decode(kind, data)
        if product[0] > now//60+5 or (saved and product[1][9:17] < saved[1][9:17]):
            raise ValueError("Regressed or future orbit epoch")
        with tempfile.NamedTemporaryFile(dir=folder, delete=False) as f:
            f.write(data)
        Path(f.name).replace(path)
        return product, False
    except Exception as error:
        print(f"Orbit: {URLS[kind]}: {error}", flush=True)
        return saved, True


class Client:
    def __init__(self, offline=False):
        self.offline = offline
        self.finished = queue.SimpleQueue()
        self.due = [0] * len(URLS)
        self.last = [0] * len(URLS)
        self.failed = 0

    def download(self, kind):
        try:
            if GP <= kind < WIND:
                result, failed = orbital_data(kind, Path.home()/".cache/fcmcpux/orbits", self.offline)
                self.finished.put((kind, *(result or (0, None)), time.monotonic(), failed))
                return
            stamp, packet = fetch(kind)
        except Exception as error:
            print(f"Weather: {URLS[kind]}: {error}", flush=True)
            stamp, packet = 0, None
        self.finished.put((kind, stamp, packet, time.monotonic()))

    def inputs(self, request):
        """Local sky always needs UTC. Only new weather packets enter the replay log."""
        now, utc = time.monotonic(), int(time.time()) / 60
        if not request and not any(self.due) and not self.failed:
            return [utc, 0]
        updates = []
        # Completed downloads still belong in the cache and replay stream,
        # even after a change of tab, sleep or a long pause.
        while not self.finished.empty():
            kind, at, packet, finished, *status = self.finished.get()
            if packet and self.last[kind] <= at <= utc+5:
                self.last[kind] = at
                self.failed &= ~(1 << kind)
                if status and status[0]:
                    self.failed |= 1 << kind
                self.due[kind] = finished + PERIOD[kind]
                updates.append(base64.b64encode(packet).decode("ascii"))
            else:
                self.failed |= 1 << kind
                self.due[kind] = finished + (REFRESH if GP <= kind < WIND else 60)
        for kind, due in enumerate(self.due):
            if request & (1 << kind) and now >= due:
                if self.offline and not GP <= kind < WIND:
                    self.failed |= 1 << kind
                else:
                    self.due[kind] = math.inf
                    threading.Thread(target=self.download, args=(kind,), daemon=True).start()
        return [utc, self.failed, *updates]
