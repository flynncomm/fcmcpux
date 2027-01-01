"""On-demand Observatory products. No network work on the render loop."""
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
import threading
import time
from urllib.request import Request
import zlib

import callisto
import download
import launch_schedule
import missions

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
SPECTRUM, BURST = len(URLS), len(URLS)+1
URLS += (callisto.ROOT, callisto.ROOT+"2024/05/18/"+callisto.BURST)
LAUNCHES, DSN, FLEET, BOOSTER = range(len(URLS), len(URLS)+4)
URLS += (missions.LIBRARY, missions.NETWORK, missions.RECENT, missions.IRIDIUM)
REFRESH = 6*3600
PERIOD = (300, 120, 300, 120, 120, 120) + (REFRESH,)*len(NORAD) + (120, 120, 120, 900, math.inf)
PERIOD += (launch_schedule.PERIOD, 5, REFRESH, math.inf)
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


def elements(catalog, record):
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
        record, = json.loads(data)
        at, body = elements(NORAD[kind-GP], record)
    elif kind == LAUNCHES:
        at, body = missions.launches(data, int(time.time()//60) if now is None else now)
    elif kind == FLEET:
        at, body = missions.fleet(data, int(time.time()//60) if now is None else now, elements)
    elif kind == DSN:
        at, body = missions.network(data)
    elif kind == BOOSTER:
        at, body = missions.booster(data)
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


def read_product(url, limit, compress=False):
    request = Request(url, headers={"User-Agent": "FCMCPUx-Observatory/0.3.2 (https://github.com/flynncomm-llc/fcmcpux)"})
    if compress:
        request.add_header("Accept-Encoding", "gzip")
    data = download.read(request, limit, timeout=45 if url.startswith(missions.LIBRARY) else 10)
    if data.startswith(b"\x1f\x8b"):
        try:
            with gzip.GzipFile(fileobj=io.BytesIO(data)) as stream:
                data = stream.read(limit+1)
        except (EOFError, gzip.BadGzipFile, zlib.error) as error:
            raise ValueError("Invalid gzip") from error
    if len(data) > limit:
        raise ValueError("Large product")
    return data


def background(job, args):
    threading.Thread(target=job, args=args, daemon=True).start()


def fetch(kind, ranges=None):
    if kind in (SPECTRUM, BURST):
        at, body = callisto.fetch(read_product, int(time.time()), kind == BURST)
        return at, struct.pack(">BI", kind, at) + body
    if kind == DSN:
        data = read_product(missions.NETWORK+f"?r={int(time.time()//5)*5000}", 65536)
        # The optional range request must not delay publication of the dish report.
        resolve = (lambda t, ids: ranges.resolve(read_product, t, ids, background)) if ranges else None
        at, body = missions.network(data, resolve)
        return at, struct.pack(">BI", kind, at) + body
    if kind == LAUNCHES:
        return read_product(missions.LIBRARY+"&net__gte="+missions.day(time.time()-5*86400)+"T00%3A00%3A00Z",
                            launch_schedule.LIMIT, True)
    if kind == FLEET:
        return read_product(missions.RECENT, 2_000_000, True)
    orbit = GP <= kind < WIND
    large = kind in (WIND, IMF)
    data = read_product(URLS[kind], 16384 if orbit else 6_000_000 if large else LIMIT, large)
    return data if orbit else decode(kind, data)


def orbital_data(kind, folder, offline, first=False):
    # Remember attempts as well as successes across Studio restarts. Never
    # evict the last good solution on an HTTP, validation or clock error.
    if kind == LAUNCHES:
        return launch_schedule.load(folder, offline, first, lambda: fetch(kind),
                                    lambda data, at: decode(kind, data, at))
    cached = {FLEET: ("fleet", 2_000_000)}
    name, limit = cached[kind] if kind in cached else (NORAD[kind-GP], 16384)
    path = folder / f"{name}.json"
    attempt = path.with_suffix(".attempt")
    now = time.time()
    saved = None
    try:
        if path.stat().st_size <= limit:
            saved = decode(kind, path.read_bytes(), int(path.stat().st_mtime//60))
            if saved[0] > now//60+5:
                saved = None
    except (OSError, LookupError, AttributeError, TypeError, ValueError, OverflowError, RecursionError, struct.error):
        pass
    last = attempt.stat().st_mtime if attempt.exists() else 0
    if offline or (0 < last <= now and now-last < PERIOD[kind]):
        failed = not saved or (offline and kind in cached) or (
            not offline and path.stat().st_mtime < last)
        return saved, failed, PERIOD[kind] if offline else PERIOD[kind]-(now-last)
    folder.mkdir(parents=True, exist_ok=True)
    attempt.touch()
    try:
        data = fetch(kind)
        product = decode(kind, data)
        if product[0] > now//60+5 or (kind not in cached and saved and product[1][9:17] < saved[1][9:17]):
            raise ValueError("Regressed or future orbit epoch")
        launch_schedule.write(path, data, time.time())
        return product, False, PERIOD[kind]
    except Exception as error:
        print(f"Product: {URLS[kind]}: {error}", flush=True)
        return saved, True, PERIOD[kind]


class Client:
    def __init__(self, offline=False):
        self.offline = offline
        self.finished = queue.SimpleQueue()
        self.due = [0] * len(URLS)
        self.last = [0] * len(URLS)
        self.spectrum_ms = 0
        self.dsn_time = 0
        self.ranges = missions.Ranges()
        self.failed = 0
        self.first_schedule = True

    def download(self, kind):
        try:
            if GP <= kind < WIND or kind in (LAUNCHES, FLEET):
                result, failed, delay = orbital_data(kind, Path.home()/".cache/fcmcpux/orbits",
                                                     self.offline, self.first_schedule)
                if kind == LAUNCHES:
                    self.first_schedule = False
                self.finished.put((kind, *(result or (0, None)), time.monotonic(), failed, delay))
                return
            stamp, packet = fetch(kind, self.ranges) if kind == DSN else fetch(kind)
        except Exception as error:
            print(f"Weather: {URLS[kind]}: {error}", flush=True)
            stamp, packet = 0, None
        self.finished.put((kind, stamp, packet, time.monotonic()))

    def rejected(self, mask, products):
        """Roll back freshness to the renderer's last accepted data and retry."""
        self.failed |= mask
        now = time.monotonic()
        for kind in range(len(URLS)):
            if not mask & (1 << kind):
                continue
            packet = products.get(kind, b"")
            self.last[kind] = int.from_bytes(packet[1:5], "big")
            if kind == SPECTRUM:
                self.spectrum_ms = int.from_bytes(packet[5:13], "big")
            if kind == DSN:
                self.dsn_time = int.from_bytes(packet[5:9], "big")
            # Respect an orbital provider's existing retry window.
            if not (GP <= kind < WIND or kind in (LAUNCHES, FLEET)):
                self.due[kind] = now + 60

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
            start = int.from_bytes(packet[5:13], "big") if packet and kind == SPECTRUM else None
            stamp = int.from_bytes(packet[5:9], "big") if packet and kind == DSN else self.dsn_time
            if (packet and self.last[kind] <= at <= int(utc)+5
                    and stamp >= self.dsn_time and (start is None or start >= self.spectrum_ms)):
                self.dsn_time = stamp
                if start is not None:
                    self.spectrum_ms = start
                self.last[kind] = at
                self.failed &= ~(1 << kind)
                if status and status[0]:
                    self.failed |= 1 << kind
                delay = PERIOD[kind]
                updates.append(base64.b64encode(packet).decode("ascii"))
            else:
                self.failed |= 1 << kind
                delay = PERIOD[kind] if GP <= kind < WIND or kind in (LAUNCHES, FLEET) else 60
            self.due[kind] = finished + (status[1] if len(status) > 1 else delay)
        for kind, due in enumerate(self.due):
            if request & (1 << kind) and now >= due:
                if self.offline and not (GP <= kind < WIND or kind in (LAUNCHES, FLEET)):
                    self.failed |= 1 << kind
                else:
                    self.due[kind] = math.inf
                    background(self.download, (kind,))
        return [utc, self.failed, *updates]
