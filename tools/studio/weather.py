"""On-demand NOAA products for Observatory. No network work on the render loop."""
import base64
import csv
from datetime import datetime, timezone
import gzip
import io
import json
import math
import queue
import re
import struct
import threading
import time
from urllib.request import Request, urlopen

SWPC = "https://services.swpc.noaa.gov/"
URLS = (SWPC + "json/ovation_aurora_latest.json",
        SWPC + "text/drap_global_frequencies.txt",
        "https://aviationweather.gov/data/cache/metars.cache.csv.gz",
        SWPC + "json/planetary_k_index_1m.json",
        SWPC + "products/noaa-scales.json",
        SWPC + "json/goes/primary/xrays-6-hour.json")
PERIOD = (300, 120, 300, 120, 120, 120)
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
            if (row["energy"] != "0.1-0.8nm" or row.get("electron_contamination")
                    or row.get("electron_contaminaton")):
                continue
            value = row["flux"]
            if type(value) in (int, float) and 1e-9 <= value <= 1:
                history[minute(row["time_tag"])] = math.floor(value*1e9+.5)
        else:
            value = row["estimated_kp"]
            if type(value) in (int, float) and 0 <= value <= 9:
                history[minute(row["time_tag"])] = math.floor(value*3+.5)
    at = max(history)
    samples = [history.get(t, 0 if xray else 255) for t in range(at-359, at+1)]
    return at, struct.pack(">360I", *samples) if xray else bytes(samples)


def scales(data):
    now = json.loads(data)["0"]
    levels = [now[k]["Scale"] for k in "GSR"]
    if any(str(n) not in ("0", "1", "2", "3", "4", "5") for n in levels):
        raise ValueError("Missing current NOAA scale")
    return minute(now["DateStamp"] + "T" + now["TimeStamp"]), bytes(map(int, levels))


def decode(kind, data):
    if kind in (3, 5):
        at, body = series(data, xray=kind == 5)
    else:
        at, body = {0: aurora, 1: radio, 2: surface, 4: scales}[kind](data)
    if at <= 0:
        raise ValueError("Invalid NOAA time")
    return at, struct.pack(">BI", kind, at) + body


def fetch(kind):
    request = Request(URLS[kind], headers={"User-Agent": "FCMCPUx-Observatory/0.3 (flynncomm.com)"})
    with urlopen(request, timeout=10) as response:
        data = response.read(LIMIT+1)
    if len(data) > LIMIT:
        raise ValueError("Large NOAA response")
    if data.startswith(b"\x1f\x8b"):
        with gzip.GzipFile(fileobj=io.BytesIO(data)) as stream:
            data = stream.read(LIMIT+1)
    if len(data) > LIMIT:
        raise ValueError("Large NOAA product")
    return decode(kind, data)


class Client:
    def __init__(self, offline=False):
        self.offline = offline
        self.finished = queue.SimpleQueue()
        self.due = [0] * len(URLS)
        self.last = [0] * len(URLS)
        self.failed = 0

    def download(self, kind):
        try:
            stamp, packet = fetch(kind)
        except Exception as error:
            print(f"Weather: {URLS[kind]}: {error}", flush=True)
            stamp, packet = 0, None
        self.finished.put((kind, stamp, packet, time.monotonic()))

    def inputs(self, request):
        """Local sky always needs UTC. Only new weather packets enter the replay log."""
        now, utc = time.monotonic(), int(time.time() // 60)
        if not request and not any(self.due) and not self.failed:
            return [utc, 0]
        updates = []
        # Leaving Weather stops new requests. Completed downloads still belong
        # in the cache and replay stream, including after sleep or a long pause.
        while not self.finished.empty():
            kind, at, packet, finished = self.finished.get()
            if packet and self.last[kind] <= at <= utc+5:
                self.last[kind] = at
                self.failed &= ~(1 << kind)
                self.due[kind] = finished + PERIOD[kind]
                updates.append(base64.b64encode(packet).decode("ascii"))
            else:
                self.failed |= 1 << kind
                self.due[kind] = finished + 60
        for kind, due in enumerate(self.due):
            if request & (1 << kind) and now >= due:
                if self.offline:
                    self.failed |= 1 << kind
                else:
                    self.due[kind] = math.inf
                    threading.Thread(target=self.download, args=(kind,), daemon=True).start()
        return [utc, self.failed, *updates]
