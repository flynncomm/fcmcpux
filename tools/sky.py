"""Build Observatory's read-only J2000 catalog. Only --fetch uses the network."""
import argparse
import csv
from hashlib import sha256
import io
import math
from pathlib import Path
import re
import unicodedata
from urllib.parse import urlencode
from urllib.request import urlopen

from string_pool import StringPool


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "examples/observatory/catalog.inc"
GITHUB = "https://raw.githubusercontent.com/"
NGC = GITHUB + "mattiaverga/OpenNGC/d839b002484f4de9b3c3ead060df2bf12bc1e072/database_files/"
HYG = GITHUB + "astronexus/HYG-Database/c7f7f883fe678cc7680169a50ccd7dcc49b060ce/hyg/CURRENT/"
QUERY = ('SELECT object,ra,dec,type,pa,incl,"distance",logd25,logr25,bt,v,pa1_25p5,ellip1_25p5 '
         'FROM cs4gcat ORDER BY object,ra')
IRSA = "https://irsa.ipac.caltech.edu/TAP/sync?" + urlencode(
    dict(QUERY=QUERY, LANG="ADQL", REQUEST="doQuery", FORMAT="csv"))
INPUTS = {
    "NGC.csv": (NGC + "NGC.csv", "e78523ee0cf278d6e6baa74ea967b2e128f5a4567912d7be56620f860b93f63c"),
    "addendum.csv": (NGC + "addendum.csv", "c93f983dda6780b76b7b2e9271a856a892627710148a982ee98101a54c642fdd"),
    "hyg.csv": (HYG + "hygdata_v41.csv", "d9f69fd86bbf90a4e4d52b4c5c53eacfa6dfc0bfdef85bfd94f095e0bebe4ebd"),
    "cs4gcat.csv": (IRSA, "fb1850d848bca1bcbb9ea3d92d2878dd9ab8497c99df7c6ff716ef3585a42c15"),
}

# Rounded distances in light-years from NASA's Hubble Messier Catalog,
# https://science.nasa.gov/mission/hubble/science/explore-the-night-sky/
# hubble-messier-catalog/messier-<number>/, for entries without a distance.
HUBBLE_LY = {
    1: 6500, 2: 37000, 3: 34000, 4: 5500, 5: 25000, 7: 980, 8: 5200, 9: 25000,
    10: 15000, 11: 6200, 12: 23000, 13: 25000, 14: 29000, 15: 33600, 16: 7000,
    17: 5500, 19: 28500, 20: 5000, 22: 10000, 24: 10000, 27: 1200, 28: 18000,
    30: 27500, 32: 2500000, 35: 2800, 42: 1500, 43: 1600, 44: 600, 45: 445,
    46: 5400, 48: 2500, 53: 59700, 54: 90000, 55: 20000, 56: 33000, 57: 2000,
    62: 22200, 67: 2800, 68: 33000, 69: 29700, 70: 30000, 71: 13000, 72: 50000,
    75: 67500, 76: 3400, 78: 1600, 79: 41000, 80: 28000, 92: 27000, 107: 20000, 110: 2700000,
}


def read(args, name):
    url, expected = INPUTS[name]
    path = args.cache / name
    if args.fetch and not path.exists():
        with urlopen(url, timeout=90) as stream:
            data = stream.read(40_000_000)
    else:
        data = path.read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f"unexpected {name} checksum; review the data before changing the pin")
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return csv.DictReader(io.StringIO(data.decode("utf-8")), delimiter=";" if url.startswith(NGC) else ",")


def angle(text):
    d, m, s = map(float, text.split(":"))
    return math.copysign(abs(d) + m/60 + s/3600, d)


def identifier(name):
    return re.sub(r"^(NGC|IC|M|Mel|UGC|PGC)0+(?=\d)", r"\1", name)


def number(value):
    return float(value) if value else None


def deep_sky(rows):
    for r in rows.values():
        if r["Type"] in ("NonEx", "Dup", "*") or (r["Type"] == "Other" and not r["M"]):
            continue
        pa = number(r["PosAng"])
        yield dict(id=identifier(r["Name"]), name=r["Common names"].split(",")[0],
                   m=int(r["M"] or 0), kind=r["Type"], con=r["Const"], subtype=r["Hubble"],
                   ra=15*angle(r["RA"]), dec=angle(r["Dec"]), source="OPEN_NGC",
                   major=number(r["MajAx"]), minor=number(r["MinAx"]),
                   pa=pa % 180 if pa is not None and 0 <= pa < 360 else None,
                   mag=number(r["V-Mag"] or r["B-Mag"]), band="V" if r["V-Mag"] else "B",
                   rv=number(r["RadVel"]), z=number(r["Redshift"]))


def nearby(a, b):
    """Require positional agreement even when both catalog IDs match."""
    u, v = math.radians(a["dec"]), math.radians(b["dec"])
    delta = math.radians(a["ra"] - b["ra"])
    return math.sin(u)*math.sin(v) + math.cos(u)*math.cos(v)*math.cos(delta) >= math.cos(math.radians(1/60))


def galaxies(objects, ngc, rows):
    for r in rows:
        name = r["object"]
        # CS4G has two discrepant reductions of NGC 216. Keep the one
        # corresponding to the original S4G entry with a measured axis ratio.
        if name == "NGC0216" and not float(r["logr25"]):
            continue
        ref = ngc.get(name)
        if ref and ref["Type"] == "Dup":
            name = "NGC"+ref["NGC"] if ref["NGC"] else "IC"+ref["IC"]
        key = identifier(name)
        g = dict(ra=float(r["ra"]), dec=float(r["dec"]))
        other = objects.get(key)
        if other and other["kind"] == "G" and nearby(g, other):
            g = other
            g["source"] = "OPEN_NGC|CS4G"
        else:
            key = identifier(r["object"])
            if key in objects:
                key = "CS4G " + key
            diameter = 10**float(r["logd25"])/10
            g.update(id=key, name="", m=0, kind="G", con="", source="CS4G",
                     major=diameter, minor=diameter/10**float(r["logr25"]) if float(r["logr25"]) else None,
                     mag=number(r["bt"]), band="B", rv=number(r["v"]))
            objects[key] = g
        g["subtype"] = r["type"] or g.get("subtype", "")
        g["pc"] = 1e6*float(r["distance"]) if r["distance"] else None
        if g.get("pa") is not None:
            g["image_pa"] = g["pa"]  # keep the angle paired with the OpenNGC diameters
        # CS4G pa=0 includes nulls from the original S4G table. Prefer
        # OpenNGC in that case, then the 3.6 micron isophotal fit.
        if float(r["pa"]):
            g["pa"] = float(r["pa"]) % 180
        elif g.get("pa") is None and r["pa1_25p5"] and float(r["ellip1_25p5"] or 0) > 0:
            g["pa"] = float(r["pa1_25p5"]) % 180
            g["source"] += "|IR_AXIS"
        # Ellipticals, irregulars and uncertain classifications don't
        # establish a disk, even when the table supplies an inclination.
        # A joint zero of PA, log axis ratio and inclination gives no
        # independent evidence for a face-on disk, even if an IR PA exists.
        ambiguous = not any(float(r[k] or 0) for k in ("pa", "logr25", "incl"))
        if not ambiguous and g["subtype"].startswith("S") and "?" not in g["subtype"]:
            g["incl"] = number(r["incl"])
    # Keep measured image axes distinct from the disk's line of nodes.
    # M31/M33: van der Marel et al. (2019); LMC: van der Marel & Cioni
    # (2001), Pietrzyński et al. (2019); SMC: Graczyk et al. (2020).
    for key, pc, pa, inc, ref in (("NGC224", 770000, 37.5, 77.5, "VDM"),
                                 ("NGC598", 794000, 21.1, 49.0, "VDM"),
                                 ("ESO056-115", 49590, 122.5, 34.7, "CLOUDS")):
        g = objects[key]
        g.update(pc=pc, image_pa=g["pa"], pa=pa, incl=inc, source="OPEN_NGC|" + ref)
    objects["NGC292"].update(pc=62440, source="OPEN_NGC|CLOUDS")
    # M104's prominent bulge affects its photometric axis ratio. Use the
    # disk geometry adopted by Krause, Wielebinski & Dumke (2006).
    objects["NGC4594"].update(pa=90, incl=84, source="OPEN_NGC|CS4G|KRAUSE")


def stars(rows):
    for r in rows:
        if r["id"] == "0" or (float(r["mag"]) > 6.5 and not r["proper"]):
            continue
        pc = float(r["dist"])
        yield dict(id="HIP"+r["hip"] if r["hip"] else "HYG"+r["id"], name=r["proper"],
                   kind="*", con=r["con"], subtype=r["spect"], m=0, source="HYG",
                   ra=15*float(r["ra"]), dec=float(r["dec"]), mag=float(r["mag"]), band="V",
                   pc=pc if 0 < pc < 100000 else None, bv=number(r["ci"]), rv=number(r["rv"]) or None)


def text(value, size):
    value = unicodedata.normalize("NFKD", value).encode("ascii", "ignore").decode()
    value = re.sub("[^A-Za-z0-9 *+.?:/-]", "", value)
    if len(value) >= size:
        raise ValueError(f"oversized field: {value}")
    return value


def scalar(value):
    if value is None:
        return "NAN"
    if not math.isfinite(value):
        raise ValueError("non-finite observation")
    if value == int(value) and abs(value) < 2**24:
        return str(int(value))
    return f"{value:.7f}".rstrip("0") + "f"


def catalog(args):
    ngc = {r["Name"]: r for path in ("NGC.csv", "addendum.csv") for r in read(args, path)}
    objects = {o["id"]: o for o in deep_sky(ngc)}
    galaxies(objects, ngc, read(args, "cs4gcat.csv"))
    for o in objects.values():
        if o["m"] in HUBBLE_LY and not o.get("pc"):
            o.update(pc=HUBBLE_LY[o["m"]]/3.26156378, source=o["source"]+"|HUBBLE")
    objects.update((s["id"], s) for s in stars(read(args, "hyg.csv")))
    tour = ["NGC224", "NGC598", "NGC5194", "NGC4565", "NGC4594", "NGC3031", "NGC5457",
            "NGC1976", "NGC1952", "Mel22", "NGC6205", "NGC6720", "HIP32349", "HIP27989",
            "HIP91262", "HIP11767", "NGC4486", "ESO056-115", "NGC253"]
    order = {key: i for i, key in enumerate(tour)}
    def rank(o):
        return (order.get(o["id"], len(tour)), o["m"] == 0, not o["name"],
                o["mag"] if o["mag"] is not None else 99, o["id"])
    yield "/* Generated by tools/sky.py. Adapted catalog: CC BY-SA 4.0. See SKY.md. */"
    strings = StringPool()
    rows = []
    ids = set()
    labels = (("id", 24), ("name", 28), ("kind", 7), ("subtype", 16), ("con", 4))
    for o in sorted(objects.values(), key=rank):
        fields = [str(strings.offset(text(o[k], size))) for k, size in labels]
        if fields[0] in ids or not text(o["id"], 24):
            raise ValueError(f"Empty or duplicate persisted Sky ID: {o['id']}")
        ids.add(fields[0])
        fields.extend([str(o["m"]), o["source"], "'" + o["band"] + "'" if o["mag"] is not None else "0"])
        fields.extend(scalar(o.get(k)) for k in ("ra", "dec", "pc", "mag", "bv", "rv", "z",
                                                "major", "minor", "pa", "incl"))
        fields.append(scalar(o.get("image_pa", o.get("pa"))))
        rows.append("{" + ",".join(fields) + "},")
    print(len(rows), "objects")
    yield from strings.definition("SkyStrings", "sky_strings")
    yield "/* id, name, kind, subtype, constellation, M, origin, band, RA, Dec, pc, mag, B-V, RV, z, major, minor, PA, i, image PA */"
    yield "const SkyObject sky_objects[] = {"
    yield from rows
    yield "};"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=ROOT / "build/sky")
    parser.add_argument("--fetch", action="store_true", help="download missing pinned CSVs")
    parser.add_argument("--check", action="store_true", help="compare with the checked-in catalog")
    args = parser.parse_args()
    try:
        content = "".join(row + "\n" for row in catalog(args)).encode("ascii")
        if args.check:
            if OUTPUT.read_bytes() != content:
                raise ValueError(f"{OUTPUT} differs")
        else:
            OUTPUT.write_bytes(content)
        print(OUTPUT.name, sha256(content).hexdigest())
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
