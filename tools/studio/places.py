"""Explicit, occasional address searches. Keep query text out of the renderer and traces."""
import json
import urllib.parse
import urllib.request

import download


def results(data):
    features = json.loads(data)["features"]
    if not isinstance(features, list):
        raise ValueError("Invalid place list")
    matches = []
    for feature in features:
        if not isinstance(feature, dict):
            continue
        geometry, p = feature.get("geometry"), feature.get("properties")
        if not isinstance(geometry, dict) or not isinstance(p, dict) or geometry.get("type") != "Point":
            continue
        point = geometry.get("coordinates")
        if not (isinstance(point, list) and len(point) == 2 and
                all(type(v) in (int, float) and -limit <= v <= limit
                    for v, limit in zip(point, (180, 90)))):
            continue

        def field(key):
            value = p.get(key)
            return " ".join(value.split())[:96] if isinstance(value, str) else ""

        address = (field("housenumber") + " " + field("street")).strip()
        parts = [field("name"), address, field("city") or field("county"),
                 field("state"), field("postcode"), field("country")]
        label = ", ".join(dict.fromkeys(filter(None, parts)))
        if label:
            matches.append([label, point[1], point[0]])  # GeoJSON uses longitude first.
        if len(matches) == 4:
            break
    return matches


def search(query):
    url = "https://photon.komoot.io/api/?" + urllib.parse.urlencode(
        {"q": query, "limit": 4, "lang": "en"})
    request = urllib.request.Request(url, headers={
        "User-Agent": "FCMCPUx-Observatory/0.3 (https://github.com/flynncomm-llc/fcmcpux)"})
    return results(download.read(request, 65536, timeout=8))
