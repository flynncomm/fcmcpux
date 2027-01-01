"""Normalize Launch Library, DSN Now, Horizons and an archived Falcon 9 webcast."""
from datetime import datetime, timezone
import json
import math
import queue
import re
import struct
import unicodedata
import uuid
from xml.etree import ElementTree as ET


LIBRARY = "https://ll.thespacedevs.com/2.3.0/launches/?format=json&ordering=net&mode=detailed&limit=32"
NETWORK = "https://eyes.nasa.gov/dsn/data/dsn.xml"
RECENT = "https://celestrak.org/NORAD/elements/gp.php?GROUP=last-30-days&FORMAT=JSON"
IRIDIUM = ("https://raw.githubusercontent.com/shahar603/Telemetry-Data/"
           "b245d3b81aa36b7941ec10f3f4b508999d106a6d/Iridium%20NEXT%208/JSON/stage1%20raw.json")
HORIZONS = ("https://ssd.jpl.nasa.gov/api/horizons.api?format=json&COMMAND=%27-{}%27"
            "&CENTER=%27500@399%27&OBJ_DATA=NO&EPHEM_TYPE=VECTORS&VEC_TABLE=6&CSV_FORMAT=YES"
            "&TIME_TYPE=UT&START_TIME={}&STOP_TIME={}&STEP_SIZE=144")


def day(seconds):
    return datetime.fromtimestamp(seconds, timezone.utc).date().isoformat()


def field(value, size):
    # The native stroke alphabet is ASCII. Reserve one byte for the terminator.
    text = (value or "").translate(str.maketrans("‘’“”–—", "''\"\"--"))
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()
    text = " ".join(re.sub(r"""[^a-zA-Z0-9.+:/?!%#&'"(),;=_ -]""", " ", text).split())
    return text.encode()[:size-1].ljust(size, b"\0")


def timestamp(s):
    if not s:
        return 0
    dt = datetime.fromisoformat(s.replace("Z", "+00:00"))
    if dt.tzinfo is None or not 2000 <= dt.year < 2100:
        raise ValueError("Invalid launch UTC")
    return int(dt.timestamp())


def events(rows):
    entries = []
    for row in rows or []:
        m = re.fullmatch(r"(-?)P(?:(\d+)D)?(?:T(?:(\d+)H)?(?:(\d+)M)?(?:(\d+)S)?)?",
                         row.get("relative_time") or "")
        name = (row.get("type") or {}).get("abbrev")
        if not m or not name or not any(m.groups()[1:]):
            continue
        t = sum(int(s or 0)*k for s, k in zip(m.groups()[1:], (86400, 3600, 60, 1)))
        label = field(name, 32)
        if t <= 604800 and label[0]:
            entries.append((-t if m[1] else t, label))
    entries.sort(key=lambda row: row[0])
    return entries[:40]


def details(row, now):
    # Only pass video identifiers to the renderer. It constructs the HTTPS
    # destinations from known prefixes, including when reading a recording.
    videos = {}
    for item in row.get("vid_urls") or []:
        url = item.get("url") or ""
        for service, pattern in enumerate((
                r"https://(?:(?:www\.)?youtube\.com/(?:watch\?v=|live/)|youtu\.be/)([\w-]{11})(?:[?&].*)?",
                r"https://x\.com/i/broadcasts/([a-zA-Z0-9]{1,39})(?:\?.*)?",
                r"https://weibo\.com/l/wblive/p/show/1022:([0-9]{1,39})(?:\?.*)?"), 1):
            match = re.fullmatch(pattern, url, re.ASCII)
            if match:
                videos.setdefault((service, match[1]), item.get("title"))
                break
        if len(videos) == 3:
            break
    out = bytearray([len(videos)])
    for (service, key), title in videos.items():
        out.extend(struct.pack(">B40s64s", service, key.encode(), field(title, 64)))

    # Variable-size text keeps even a full schedule below MAX_PACKET.
    def line(text, limit):
        value = field(text, limit+2).rstrip(b"\0")
        return (value if len(value) <= limit else value[:limit-3]+b"...") + b"\0"

    notes = bytearray(line((row.get("mission") or {}).get("description"), 1280))
    count = len(notes)
    notes.append(0)
    for item in row.get("updates") or []:
        report = line(item.get("comment"), 200)
        try:
            at = timestamp(item.get("created_on"))
        except (ValueError, TypeError):
            continue
        if not 0 < at <= (now+6)*60 or len(report) == 1:
            continue
        if len(notes)+4+len(report)>1800 or notes[count]==25:
            break
        notes.extend(struct.pack(">I", at)+report)
        notes[count] += 1
    return out + notes


def launches(data, now):
    rows = json.loads(data)["results"]
    if not isinstance(rows, list) or not 1 <= len(rows) <= 32:
        raise ValueError("Invalid launch count")
    out = bytearray([0x80 | len(rows)])  # extended schedule
    seen = set()
    for row in rows:
        key = uuid.UUID(row["id"]).bytes
        status = row["status"]["id"]
        net = timestamp(row["net"])
        start, end = timestamp(row.get("window_start")), timestamp(row.get("window_end"))
        edited = timestamp(row["last_updated"])
        if (key in seen or not 1 <= status <= 9 or not net or not 0 < edited <= (now+6)*60
                or (start and end and end < start)):
            raise ValueError("Invalid launch")
        seen.add(key)
        note = (row.get("updates") or [{}])[0]
        reported = timestamp(note.get("created_on"))
        if reported > (now+6)*60:
            raise ValueError("Future launch report")
        cast = 2 if row.get("webcast_live") is True else int(bool(row.get("vid_urls")))
        pad = row.get("pad") or {}
        lat, lon = pad.get("latitude"), pad.get("longitude")
        a = b = 0xffffffff
        if lat is not None and lon is not None:
            lat, lon = float(lat), float(lon)
            if not (-90 <= lat <= 90 and -180 <= lon <= 180):
                raise ValueError("Invalid launch site")
            a, b = math.floor(lat*1e5+.5)+9000000, math.floor(lon*1e5+.5)+18000000
        precision = (row.get("net_precision") or {}).get("id", 255)
        out.extend(struct.pack(">16s5I3B2I", key, net, start, end, edited, reported,
                               status, precision, cast, a, b))
        designator = row.get("launch_designator") or ""
        out.extend(field(designator if re.fullmatch(r"\d{4}-\d{3}", designator) else "", 9))
        rocket, _, name = row["name"].partition(" | ")
        mission = row.get("mission") or {}
        agency = row.get("launch_service_provider") or {}
        title = field(name or mission.get("name") or rocket, 64)
        out.extend(title if title[0] else field("UNNAMED MISSION", 64))
        out.extend(field(rocket, 32))
        out.extend(field(agency.get("abbrev") or agency.get("name"), 24))
        out.extend(field((mission.get("orbit") or {}).get("abbrev"), 12))
        out.extend(field((pad.get("country") or {}).get("alpha_3_code"), 4))
        out.extend(field((pad.get("location") or {}).get("name"), 64))
        out.extend(field(pad.get("name"), 48))
        out.extend(field(note.get("comment"), 112))
        plan = events(row.get("timeline"))
        out.append(len(plan))
        for offset, label in plan:
            out.extend(struct.pack(">I32s", offset+604800, label))
        out.extend(details(row, now))
    return now, out


def fleet(data, now, elements):
    # Send complete international designators. The native side does the join
    # so a refresh or replay cannot reassign an orbit by list position.
    rows = json.loads(data)
    if not isinstance(rows, list):
        raise ValueError("Invalid recent GP list")
    recent = {}
    for row in rows:
        try:
            oid, catalog = row["OBJECT_ID"], row["NORAD_CAT_ID"]
            if (not re.fullmatch(r"\d{4}-\d{3}[A-Z]{1,4}", oid) or type(catalog) is not int
                    or not 0 < catalog < 1_000_000_000):
                continue
            at, body = elements(catalog, row)
            if at <= now+5:
                name = field(row.get("OBJECT_NAME"), 28)
                recent[catalog] = body + field(oid, 13) + (name if name[0] else field(oid, 28))
        except (ValueError, TypeError, KeyError, OverflowError):
            continue  # Includes eccentric or otherwise unsupported orbits.
    if not recent:
        raise ValueError("No supported objects")
    return now, b"".join(recent[n] for n in sorted(recent)[-1024:])


def booster(data):
    raw = json.loads(data)
    times, heights, speeds = (raw[k] for k in ("time", "altitude", "velocity"))
    if not (len(times) == len(heights) == len(speeds) == 12593 and times[0] == 0 and times[-1] == 426.967):
        raise ValueError("Incomplete Iridium NEXT 8 webcast")
    nearest = [101]*427
    samples = bytearray(b"\xff" * (427*4))
    last = -1
    for t, h, v in zip(times, heights, speeds):
        if not (last < t <= 426.967 and 0 <= h <= 120 and 0 <= v <= 2500):
            raise ValueError("Invalid booster sample")
        last = t
        ms = math.floor(t*1000+.5)
        i = (ms+500)//1000
        if i < 427 and abs(ms-i*1000) < nearest[i]:
            nearest[i] = abs(ms-i*1000)
            struct.pack_into(">HH", samples, 4*i, math.floor(h*10+.5), math.floor(v*10+.5))
    if sum(distance <= 100 for distance in nearest) < 400:
        raise ValueError("Insufficient booster coverage")
    return 25787011, samples


def distances(data, target, midnight):
    obj = json.loads(data)
    text = obj["result"]
    if (obj["signature"]["version"] != "1.2" or "error" in obj or "JDUT" not in text
            or not re.search(rf"Target body name:[^\n]*\(-{target}\)", text)
            or not re.search(r"Center body name:\s*Earth \(399\)", text) or "KM-S" not in text):
        raise ValueError("Unexpected Horizons solution")
    if "$$SOE" not in text or "$$EOE" not in text:
        raise ValueError("Missing range table")
    rows = text.split("$$SOE", 1)[1].split("$$EOE", 1)[0].strip().splitlines()
    if len(rows) != 145:
        raise ValueError("Incomplete Horizons day")
    km = []
    for i, line in enumerate(rows):
        jd, _, _, rg, *_ = line.split(",")
        if not (abs(float(jd)-2440587.5-(midnight+i*600)/86400) < 1e-7 and 0 < float(rg) < 1e11):
            raise ValueError("Unexpected Horizons epoch or range")
        km.append(float(rg))
    return km


class Ranges:
    """At most one new Horizons query per DSN refresh, one solution per target/day."""
    def __init__(self):
        self.midnight = self.retry = 0
        self.tables = {}
        self.failed = {}
        self.pending = False
        self.results = queue.SimpleQueue()

    def _load(self, read, target, midnight):
        table = None
        try:
            url = HORIZONS.format(target, day(midnight), day(midnight+86400))
            table = distances(read(url, 100000), target, midnight)
        except (OSError, ValueError, IndexError, TypeError, KeyError):
            pass
        finally:
            self.results.put((midnight, target, table))

    def _receive(self, seconds):
        if self.pending and not self.results.empty():
            midnight, target, table = self.results.get()
            self.pending = False
            if midnight != self.midnight:
                return
            if table:
                self.tables[target] = table
            else:
                self.retry = seconds+60
                self.failed[target] = seconds+3600

    def resolve(self, read, seconds, targets, submit=None):
        midnight = seconds-seconds % 86400
        if midnight != self.midnight:
            self.midnight, self.tables, self.failed = midnight, {}, {}
        self._receive(seconds)
        for target in targets:
            if self.pending or seconds < self.retry:
                break
            if (target in self.tables or not 0 < target <= 999 or len(self.tables) >= 64 or
                    seconds < self.failed.get(target, 0)):
                continue
            self.pending = True
            if submit:
                submit(self._load, (read, target, midnight))
            else:
                self._load(read, target, midnight)
                self._receive(seconds)
            break
        i, remainder = divmod(seconds-midnight, 600)
        return {k: a[i]+(a[i+1]-a[i])*remainder/600 for k, a in self.tables.items() if a}


def angle(s, limit):
    if not s:
        return 65535
    value = float(s)
    if not 0 <= value <= limit:
        raise ValueError("Invalid dish angle")
    return math.floor(value*10+.5)


def signal_reading(value, missing):
    # DSN Now can report a missing reading as "NaN" on an active link.
    return missing if not value or value == "NaN" else float(value)


def network(data, resolve=None):
    text = data.decode("utf-8")
    if "<!" in text or len(text) > 65536:
        raise ValueError("Invalid DSN XML")
    try:
        root = ET.fromstring(text)
    except ET.ParseError as error:
        raise ValueError("Malformed DSN XML") from error
    if root.tag != "dsn":
        raise ValueError("Missing DSN root")
    seconds = int(root.findtext("timestamp") or 0)//1000
    links = []
    conditions = {}
    stations = set()
    dishes = set()
    station = None
    for dish in root:
        if dish.tag == "station":
            station = ("gdscc", "mdscc", "cdscc").index(dish.get("name"))
            stations.add(station)
        if dish.tag != "dish":
            continue
        name = dish.get("name", "")
        if station is None or name in dishes or not re.fullmatch("DSS[1-9][0-9]", name):
            raise ValueError("Invalid dish")
        dishes.add(name)
        number = int(name[3:])
        wind = dish.get("windSpeed") or ""
        speed = float(wind) if re.fullmatch(r"[0-9]{1,3}(?:\.[0-9]+)?", wind) else -1
        conditions[number] = struct.pack(">H64s", math.floor(speed*10+.5) if speed>=0 else 65535,
                                         field(dish.get("activity"), 64))
        az, el = angle(dish.get("azimuthAngle"), 360), angle(dish.get("elevationAngle"), 90)
        before = len(links)
        for signal in dish:
            if signal.tag not in ("downSignal", "upSignal") or signal.get("active") != "true":
                continue  # Inactive rows often carry old rates and powers.
            direction = 1 if signal.tag == "downSignal" else 2
            code = field(signal.get("spacecraft"), 12)
            band = field(signal.get("band"), 5)
            rate = signal_reading(signal.get("dataRate"), -1)
            power = signal_reading(signal.get("power"), -1000)
            target = -int(signal.get("spacecraftID") or 0)
            if not (code[0] and -1 <= rate <= 1e12 and -1000 <= power <= 10000):
                raise ValueError("Invalid DSN link")
            links.append((station, number, direction, az, el, code, band, rate, power, target))
        if before == len(links):
            links.append((station, number, 0, az, el, b"", b"", -1, -1000, 0))
    if not (946684800 <= seconds < 4102444800 and len(stations) == 3 and 0 < len(links) <= 96):
        raise ValueError("Incomplete DSN snapshot")
    ranges = resolve(seconds, [x[-1] for x in links]) if resolve else {}
    out = bytearray(struct.pack(">IB", seconds, 255))  # extended dish rows
    for link in links:
        out.extend(struct.pack(">BBBHH12s5sddd", *link[:-1], ranges.get(link[-1], 0)))
        out.extend(conditions[link[1]])
    return seconds//60, out
