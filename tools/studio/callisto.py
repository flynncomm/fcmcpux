"""Read the e-CALLISTO archive's 4 Hz, 200-channel, uncalibrated solar spectra."""
from datetime import datetime, timedelta, timezone
import re
import struct


ROOT = "https://soleil.i4ds.ch/solarradio/data/2002-20yy_Callisto/"
BURST = "BIR_20240518_104500_01.fit.gz"
# Approximate local noon UTC and a conservative observing window in minutes.
# Prefer a station near noon within the newest quarter-hour of observations.
STATIONS = {"NZ-WAIRAKEI-DLR 02": (15, 240), "TAIWAN-NCU 59": (235, 240),
            "INDIA-OOTY 01": (415, 270), "EGYPT-SpaceAgency 01": (595, 240),
            "HUMAIN 59": (700, 180), "BIR 01": (750, 180),
            "MEXICO-FCFM-UNACH 62": (1090, 270), "MEXART 59": (1125, 270)}
FILE = r"([A-Za-z0-9-]{1,20})_([0-9]{8})_([0-9]{6})_([0-9]{2})\.fit\.gz"
BLOCK = 2880
# In a 200-row descending sweep the lowest eight positions can hold
# counters, gain and a broadband average, even with unique MHz labels.
SPECTRAL_ROWS = 200 - 8


def candidates(index, now, day):
    """Only reconstruct known station filenames, never follow arbitrary links."""
    latest = {}
    date = day.strftime("%Y%m%d")
    for m in re.finditer('href="' + FILE + '"', index.decode("latin1")):
        site = m[1] + " " + m[4]
        if site not in STATIONS or m[2] != date:
            continue
        try:
            start = day.replace(hour=int(m[3][:2]), minute=int(m[3][2:4]), second=int(m[3][4:]))
        except ValueError:
            continue
        seconds = int(start.timestamp())
        age = now-seconds
        noon, window = STATIONS[site]
        distance = abs((start.hour*60+start.minute+7-noon+720) % 1440-720)
        if 900 <= age < 4500 and distance <= window:
            rank = (-((seconds+450)//900), distance, age, m[0][6:-1])
            if site not in latest or rank < latest[site]:
                latest[site] = rank
    return [v[-1] for v in sorted(latest.values())]


def fetch(read, now, archive):
    if archive:
        return decode(BURST, read(ROOT+"2024/05/18/"+BURST, 800000))
    today = datetime.fromtimestamp(now, timezone.utc)
    for day in (today, today-timedelta(days=1)):
        if (today-day).days and today.hour*60+today.minute >= 75:
            break
        url = ROOT + day.strftime("%Y/%m/%d/")
        try:
            names = candidates(read(url, 2000000), now, day)
        except (OSError, ValueError):
            continue  # The archive may not have created today's index yet.
        for name in names[:3]:
            try:
                return decode(name, read(url+name, 800000))
            except (OSError, ValueError):
                continue
    raise ValueError("No recent supported e-CALLISTO spectrum")


def header(data, start):
    fields = {}
    for pos in range(start, min(start+2*BLOCK, len(data)-79), 80):
        card = data[pos:pos+80].decode("latin1")
        key = card[:8].strip()
        if key == "END":
            return fields, (pos//BLOCK+1)*BLOCK
        if card[8:10] != "= " or key in ("COMMENT", "HISTORY"):
            continue
        if key in fields:
            raise ValueError("Duplicate FITS card")
        value = card[10:].strip()
        fields[key] = (value[1:].split("'")[0] if value.startswith("'") else value.split("/")[0]).strip()
    raise ValueError("Missing FITS END")


def decode(name, data):
    """The nonuniform channel centers and the time vector are in the FITS extension."""
    m = re.fullmatch(FILE, name)
    if not m or m[1]+" "+m[4] not in STATIONS:
        raise ValueError("Unknown receiver")
    h, image = header(data, 0)
    expected = dict(SIMPLE="T", BITPIX="8", NAXIS="2", NAXIS2="200", OBJECT="Sun",
                    INSTRUME=m[1], BUNIT="digits", CTYPE1="Time [UT]", CTYPE2="Frequency [MHz]")
    n = int(h.get("NAXIS1", "0"))
    if (not 3480 <= n <= 3600 or any(h.get(k) != v for k, v in expected.items())
            or "BLANK" in h or float(h.get("CDELT1", 0)) != .25
            or float(h.get("BSCALE", 1)) != 1 or float(h.get("BZERO", 0)) != 0):
        raise ValueError("Unsupported CALLISTO image")
    date = datetime.strptime(m[2]+m[3], "%Y%m%d%H%M%S").replace(tzinfo=timezone.utc)
    stamp = h.get("DATE-OBS", "")+" "+h.get("TIME-OBS", "")
    if not re.fullmatch(date.strftime(r"%Y/%m/%d %H:%M:%S")+r"\.[0-9]{3}", stamp):
        raise ValueError("Wrong CALLISTO time")
    start = int(date.timestamp())*1000 + int(stamp[-3:])
    table, axes = header(data, image+(n*200+BLOCK-1)//BLOCK*BLOCK)
    expected = dict(XTENSION="BINTABLE", BITPIX="8", NAXIS="2", NAXIS1=str((n+200)*8),
                    NAXIS2="1", PCOUNT="0", GCOUNT="1", TFIELDS="2", TTYPE1="TIME",
                    TTYPE2="FREQUENCY", TFORM1=f"{n}D8.3", TFORM2="200D8.3")
    if (len(data) != axes+((n+200)*8+BLOCK-1)//BLOCK*BLOCK
            or any(table.get(k) != v for k, v in expected.items())
            or any(float(table.get(f"TSCAL{i}", 1)) != 1 or float(table.get(f"TZERO{i}", 0)) != 0
                   for i in (1, 2))):
        raise ValueError("Unsupported FITS axes")
    if any(t != i*.25 for i, (t,) in enumerate(struct.iter_unpack(">d", data[axes:axes+n*8]))):
        raise ValueError("Irregular FITS time")
    frequencies = struct.unpack_from(">200d", data, axes+n*8)
    if any(not 1 <= x <= 2000 for x in frequencies):
        raise ValueError("Invalid MHz")
    khz = [int(x*1000+.5) for x in frequencies]
    if any(a < b for a, b in zip(khz, khz[1:])):
        raise ValueError("Unordered frequencies")
    bins = n//12
    rows = bytearray()
    count = 0
    for j in reversed(range(SPECTRAL_ROWS)):
        if khz.count(khz[j]) != 1:
            continue
        first = image+j*n
        row = data[first:first+bins*12]
        valid = sorted(row.translate(None, b"\x00\xff"))
        if not valid:
            continue
        peaks = bytearray()
        for i in range(0, len(row), 12):
            samples = row[i:i+12]
            if 0 in samples or 255 in samples:
                peaks.extend((0, 0))
            else:
                peak = max(samples)
                peaks.extend((peak, samples.index(peak)))
        if any(peaks):
            rows.extend(struct.pack(">IB", khz[j], valid[(len(valid)-1)//2]))
            rows.extend(peaks)
            count += 1
    if count < 32:
        raise ValueError("Too few valid radio channels")
    end = (start+bins*3000-250)//60000
    return end, struct.pack(">QHB24s", start, bins, count, (m[1]+" "+m[4]).encode("ascii")) + rows
