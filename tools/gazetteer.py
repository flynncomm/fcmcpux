"""Build the offline Observatory gazetteer. Only --fetch uses the network."""
import argparse
import csv
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import tempfile
import unicodedata
from urllib.parse import urlencode
from urllib.request import urlopen
from zipfile import ZipFile

from string_pool import StringPool


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "examples/observatory/gazetteer.inc"
GITHUB = "https://raw.githubusercontent.com/"
EARTH = GITHUB + "nvkelso/natural-earth-vector/f1890d9f152c896d250a77557a5751a93d494776/geojson/"
IPCD = ("https://services.arcgis.com/xOi1kZaI0eWDREZv/arcgis/rest/services/"
        "NTAD_Intermodal_Passenger_Connectivity_Database/FeatureServer/0/query?")
INPUTS = {
    "allCountries.zip": ("https://download.geonames.org/export/dump/allCountries.zip",
                         "ee0a1fd0445a400824768bf87aa2947a3b65d57830efa82fbfebf0ddbf936879"),
    "airports.csv": (GITHUB + "davidmegginson/ourairports-data/0923161ce2b82aa6eb3f6342c404ecd1ea5d0874/airports.csv",
                     "6580b6598505f8965c96f48dd2409a5891d18250860ab2b519ca6466d7b2dc5b"),
    "ipcd.json": (IPCD, "aea2c3a9b774b966126c720771ea4ab95e96ad66d8716e66181f6ad7e3cda4a5"),
    "zcta.zip": ("https://www2.census.gov/geo/docs/maps-data/data/gazetteer/2025_Gazetteer/2025_Gaz_zcta_national.zip",
                 "51516a4283bab5cd2376eec75609ddc4b363a18297e8adeeaac7b03cf7c84dbe"),
    "land.json": (EARTH + "ne_50m_land.geojson", "e874b27a51d146452be360cafb3cc50c86001074a67d534113e6534682f9826b"),
    "lakes.json": (EARTH + "ne_50m_lakes.geojson", "d350b75978b26fe839b797c2c529b2fb8f47fb3983c03f4964e36d5df9378a52"),
}


def download(url, out):
    if url != IPCD:
        with urlopen(url, timeout=120) as source:
            shutil.copyfileobj(source, out)
        return
    rows = []
    while True:
        params = dict(where="1=1", outFields="OBJECTID,FAC_TYPE,FAC_NAME,CITY,STATE,LATITUDE,LONGITUDE,MODE_RAIL,BUS_I",
                      orderByFields="OBJECTID", resultOffset=len(rows), resultRecordCount=2000,
                      returnGeometry="false", f="json")
        with urlopen(IPCD + urlencode(params), timeout=60) as source:
            page = json.load(source)
        rows.extend(f["attributes"] for f in page["features"])
        if not page["features"] or not page.get("exceededTransferLimit"):
            break
    out.write(json.dumps(rows, sort_keys=True, separators=(",", ":")).encode())


def checksum(path):
    digest = sha256()
    with path.open("rb") as source:
        while block := source.read(1024 * 1024):
            digest.update(block)
    return digest.hexdigest()


def inputs(cache, fetch):
    cache.mkdir(parents=True, exist_ok=True)
    for name, (url, expected) in INPUTS.items():
        path = cache / name
        actual = checksum(path) if path.exists() or not fetch else None
        if actual == expected:
            continue
        if fetch:
            with tempfile.TemporaryDirectory(dir=cache) as tmp:
                part = Path(tmp) / name
                with part.open("wb") as out:
                    download(url, out)
                actual = checksum(part)
                if actual == expected:
                    part.replace(path)
                    continue
        raise ValueError(f"{name}: {actual} differs from the snapshot; see PLACES.md")


def position(lat, lon):
    a, b = float(lat), float(lon)
    if not (-90 <= a <= 90 and -180 <= b <= 180):
        raise ValueError(f"Invalid coordinates {a}, {b}")
    return round(a * 100000), round(b * 100000)


# Some Latin letters have no base letter in Unicode decomposition.
LATIN = str.maketrans({"Æ": "AE", "Ø": "O", "Œ": "OE", "Ð": "D",
                       "Đ": "D", "Ł": "L", "Þ": "TH"})


def label(text, suffix=""):
    # The canvas alphabet is ASCII. Preserve the jurisdiction and airport code.
    text = unicodedata.normalize("NFKD", text.upper()).translate(LATIN)
    text = text.encode("ascii", "ignore").decode()
    text = re.sub("[^A-Z0-9./+ -]", " ", text.replace("'", "").replace("&", " AND "))
    text = " ".join(text.split())
    size = 31 - len(suffix)
    if len(text) > size:
        text = text[:size-3].rstrip() + "..."
    return text + suffix if text else ""


def points(cache):
    groups = {k: {} for k in ("cities", "towns", "airports", "heliports", "rail", "bus")}
    with ZipFile(cache / "allCountries.zip") as archive, archive.open("allCountries.txt") as source:
        for row in source:
            if not any(tag in row for tag in (b"\tP\tPPL", b"\tS\tRSTN\t", b"\tS\tMTRO\t", b"\tS\tBUSTN\t")):
                continue
            data = row.split(b"\t")
            kind, country = data[7], data[8]
            name = data[2].decode()
            if "DUPLICATE OF" in name:
                continue
            if kind in (b"RSTN", b"MTRO", b"BUSTN"):
                group = "bus" if kind == b"BUSTN" else "rail"
                name = label(name)
            elif kind in (b"PPL", b"PPLC", b"PPLA", b"PPLA2", b"PPLA3", b"PPLA4", b"PPLA5"):
                population = int(data[14] or 0)
                if population >= 100000 or kind == b"PPLC" or (kind == b"PPLA" and population >= 25000):
                    group = "cities"
                elif kind == b"PPLA" or population >= (1000 if country == b"US" else 5000):
                    group = "towns"
                else:
                    continue
                area = data[10] + b" " + country if country == b"US" else country
                name = label(name, " / " + area.decode())
            else:
                continue
            if name:
                groups[group].setdefault(position(*data[4:6]), name)

    with (cache / "airports.csv").open(encoding="utf-8", newline="") as source:
        for row in csv.DictReader(source):
            kind, code = row["type"], row["iata_code"]
            if kind == "heliport":
                group = "heliports"
            elif kind in ("medium_airport", "large_airport") or (
                    kind == "small_airport" and (code or row["scheduled_service"] == "yes")):
                group = "airports"
            else:
                continue
            text = re.sub(r" (Airport|Heliport|Helipad)$", "", row["name"], flags=re.I)
            text = re.sub(r"\bInternational\b", "Intl", text, flags=re.I)
            if code and len(text) > 25:
                text = text.split("/")[0].strip()
            name = label((code + " / " if code else "") + text)
            if not name or name.endswith(" /"):
                # Keep a recognizable facility ID if its name is outside the alphabet.
                name = label((code or row["ident"]) + " / " + row["municipality"]).rstrip(" /")
            groups[group][position(row["latitude_deg"], row["longitude_deg"])] = name

    # Intercity bus facilities, light/heavy rail, intercity and commuter rail.
    for row in sorted(json.loads((cache / "ipcd.json").read_bytes()), key=lambda r: r["FAC_TYPE"]):
        kind = row["FAC_TYPE"]
        if kind not in (2, 8, 9, 10, 11):
            continue
        name = row["FAC_NAME"] or row["CITY"]
        if name in ("Amtrak Station", "Greyhound Station", "Bus Station"):
            name = row["CITY"] + " " + name
        if len(name) > 31:
            name = re.sub(r" (?:Lines? )?Station$", "", name, flags=re.I)
        group = "bus" if kind == 2 else "rail"
        groups[group][position(row["LATITUDE"], row["LONGITUDE"])] = label(name)
    return groups


def generate(cache):
    yield "/* Generated by tools/gazetteer.py. GeoNames CC BY 4.0 and public domain. See PLACES.md. */"
    names = StringPool()
    tables = []
    for kind, rows in points(cache).items():
        print(kind, len(rows))
        tables.append(f"static const Place {kind}[] = {{")
        for (lat, lon), name in sorted(rows.items()):
            if len(name) > 31:
                raise ValueError(f"oversized place label: {name}")
            tables.append(f"{{{lat},{lon},{names.offset(name)}}},")
        tables.append("};")
    yield from names.definition("PlaceStrings", "place_strings")
    yield from tables
    with ZipFile(cache / "zcta.zip") as archive:
        rows = archive.read("2025_Gaz_zcta_national.txt").decode().splitlines()[1:]
    print("US ZIP areas", len(rows))
    yield "static const struct { int code, lat, lon; } postal[] = {"
    for row in sorted(rows):
        fields = row.split("|")
        lat, lon = position(*fields[-2:])
        yield f"{{{int(fields[0])},{lat},{lon}}},"
    yield "};"
    yield "static const struct { int lat, lon; } shores[] = {"
    for name in ("land.json", "lakes.json"):
        for feature in json.loads((cache / name).read_bytes())["features"]:
            shape = feature["geometry"]
            polys = shape["coordinates"]
            for poly in [polys] if shape["type"] == "Polygon" else polys:
                for ring in poly:
                    for lon, lat in ring:
                        a, b = position(lat, lon)
                        yield f"{{{a},{b}}},"
                    yield "{INT_MAX,0},"
    yield "};"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=ROOT / "build/places/data")
    parser.add_argument("--fetch", action="store_true", help="download missing or mismatched pinned inputs")
    parser.add_argument("--check", action="store_true", help="compare with the checked-in data")
    args = parser.parse_args()
    try:
        inputs(args.cache, args.fetch)
        data = "".join(line + "\n" for line in generate(args.cache)).encode("ascii")
        if args.check:
            if OUTPUT.read_bytes() != data:
                raise ValueError(f"{OUTPUT} differs")
        else:
            OUTPUT.write_bytes(data)
        print(OUTPUT.name, sha256(data).hexdigest())
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
