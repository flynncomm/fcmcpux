"""Rasterize the public-domain Natural Earth 1:110m land layer for the globe.

Run with Python 3 and ne_110m_land.geojson from natural-earth-vector v5.1.2:
https://github.com/nvkelso/natural-earth-vector/blob/f1890d9f152c896d250a77557a5751a93d494776/geojson/ne_110m_land.geojson
The application loads the resulting mask locally, without a map service.
"""
from hashlib import sha256
import json
from math import ceil
from pathlib import Path
from struct import pack
import sys
import zlib

source = Path(sys.argv[1]).read_bytes()
if sha256(source).hexdigest() != "9e0729ee253ca7d7a5c4ae9395fb1902264c5377c52e224d13dd85010e2835d9":
    raise ValueError("Expected Natural Earth 5.1.2 ne_110m_land.geojson")
width, height = 1024, 512
rows = [bytearray(width) for _ in range(height)]
for feature in json.loads(source)["features"]:
    polygon = feature["geometry"]
    assert polygon["type"] == "Polygon"
    cuts = [[] for _ in rows]
    for ring in polygon["coordinates"]:
        points = [((lon + 180) * width/360, (90 - lat) * height/180) for lon, lat in ring]
        for (x, y), (u, v) in zip(points, points[1:]):
            for i in range(ceil(min(y, v) - .5), ceil(max(y, v) - .5)):
                cuts[i].append(ceil(x + (i + .5 - y) * (u - x)/(v - y) - .5))
    for row, edges in zip(rows, cuts):
        edges.sort()
        assert len(edges) % 2 == 0
        for a, b in zip(edges[::2], edges[1::2]):
            row[a:b] = b"\xff" * (b-a)


def chunk(tag, data):
    return pack(">I", len(data)) + tag + data + pack(">I", zlib.crc32(tag + data))


pixels = b"".join(b"\0" + row for row in rows)
png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0))
       + chunk(b"IDAT", zlib.compress(pixels, 9)) + chunk(b"IEND", b""))
out = Path(sys.argv[2])
out.write_bytes(png)
print(out, width, height, "land samples", pixels.count(b"\xff"), sha256(png).hexdigest())
