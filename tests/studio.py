"""End-to-end Studio regression. Localhost only; no browser, adb or Android tools."""
from http.client import HTTPConnection
from concurrent.futures import Future
from contextlib import ExitStack, suppress
from datetime import datetime, timezone
import base64
import gzip
import io
import json
import os
from pathlib import Path
import shlex
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/studio"))
import studio
import launch_schedule
import callisto
import missions
import runtime as rt
import weather
import places
import project
from download import NoRedirect

FCM = [sys.executable, "-B", ROOT / "fcm"]
ENV = dict(os.environ, ADB="/no/implicit/device")


def preview_input():
    view = studio.Preview()
    controls = {}
    with patch.object(studio.time, "monotonic", return_value=1) as clock:
        view.control({"touch": [120, 50, 1]}, "tab")
        assert view.input(controls, studio.IDLE) == (120, 50, 1)
        clock.return_value += 1
        view.control({"hold": 1}, "tab")
        clock.return_value += 1.5
        assert view.input(controls, (500, 50, 1)) == (120, 50, 1)
        view.control({"hold": 1}, "other")
        clock.return_value += 1
        assert view.input(controls, studio.IDLE) == studio.CANCEL
        assert view.input(controls, (500, 50, 1)) == (500, 50, 1)
        view.control({"touch": [133, 460, 1]}, "other")
        assert view.input(controls, (500, 50, 0)) == (500, 50, 0)
        assert view.input(controls, studio.IDLE) == (133, 460, 1)
        view.control({"cancel": 1}, "tab")
        assert view.input(controls, studio.IDLE) == (133, 460, 1)
        view.control({"cancel": 1}, "other")
        assert view.input(controls, studio.IDLE) == studio.CANCEL
        assert view.input(controls, studio.IDLE) == studio.IDLE
        assert view.input(controls, (700, 90, 1)) == (700, 90, 1)
        assert view.input(controls, studio.CANCEL) == studio.CANCEL
        view.control({"touch": [110, 22, 1]}, "tab")
        assert view.input(controls, studio.IDLE) == (110, 22, 1)
        view.control({"touch": [110, 22, 0]}, "tab")
        assert view.input(controls, (330, 45, 1)) == (110, 22, 0)
        assert view.input(controls, (331, 46, 0)) == (330, 45, 1)
        assert view.input(controls, studio.IDLE) == (331, 46, 0)
        # A competing drag cannot turn into a click when the owner lifts.
        view.control({"touch": [100, 50, 1]}, "tab")
        assert view.input(controls, (77, 88, 1)) == (100, 50, 1)
        view.control({"touch": [100, 50, 0]}, "tab")
        assert view.input(controls, (77, 88, 1)) == (100, 50, 0)
        assert view.input(controls, (77, 88, 1)) == studio.IDLE
        assert view.input(controls, (77, 88, 0))[2] == 0
        assert view.input(controls, (77, 88, 1)) == (77, 88, 1)

    view.update({}, view.screen.full())
    view.update({}, bytes(rt.MAP))
    view.update({}, bytes(rt.MAP))
    assert view.snapshot(1).split(b"\n",1)[1] == bytes(rt.MAP)
    for tile, color in ((2, 75), (0, 30), (2, 80)):
        view.update({}, (1<<tile).to_bytes(rt.MAP,"little") + bytes([color])*rt.BLOCK)
    payload = view.snapshot(3).split(b"\n",1)[1]
    assert payload == (5).to_bytes(rt.MAP,"little") + b"\x1e"*rt.BLOCK + b"P"*rt.BLOCK
    assert view.snapshot(0).split(b"\n",1)[1] == view.screen.full()
    for _ in range(view.history.maxlen):
        view.update({}, bytes(rt.MAP))
    assert view.snapshot(3).split(b"\n",1)[1] == view.screen.full()


def device_link():
    """Late join, partial ACKs and invalid coordinates, without starting adb."""
    with ExitStack() as stack:
        link = studio.Device(stack, SimpleNamespace(serial=None, transport=None))
        link.peer, panel = socket.socketpair()
        stack.callback(link.close)
        stack.enter_context(panel)
        link.peer.settimeout(3)
        panel.settimeout(3)
        wire = stack.enter_context(panel.makefile("rb"))
        link.first = True
        image = rt.Screen()
        delta = bytes([1]) + bytes(rt.MAP-1) + b"\xab"*rt.BLOCK
        image.update(delta)
        def receive(expected):
            assert wire.read(8) == struct.pack(">4sI", b"FCS1", len(expected))
            assert wire.read(len(expected)) == expected

        link.send(delta, image)
        receive(image.full())
        # Withhold the ACK while the host publishes three more frames.
        for tile, color in ((1, 4), (0, 5), (1, 6)):
            update = (1<<tile).to_bytes(rt.MAP, "little") + bytes([color])*rt.BLOCK
            image.update(update)
            link.send(update, image)
        assert link.count == 0
        panel.sendall(struct.pack(">H", 32768 | 1199))
        panel.sendall(struct.pack(">H", 539))
        link.pending.result(timeout=4)
        link.accept()
        assert link.touch == (1199,539,1) and link.count == 1
        link.send(bytes(rt.MAP), image)
        receive((3).to_bytes(rt.MAP, "little") + b"\5"*rt.BLOCK + b"\6"*rt.BLOCK)
        panel.sendall(struct.pack(">I", 0x7fffffff))
        link.pending.result(timeout=4)
        link.accept()
        assert link.touch == studio.CANCEL and link.count == 2
        link.send(bytes(rt.MAP), image)
        receive(bytes(rt.MAP))
        panel.sendall(struct.pack(">HH", 32768, 10))
        link.pending.result(timeout=4)
        link.accept()
        assert link.touch == (0,10,1)
        link.send(bytes(rt.MAP), image)
        receive(bytes(rt.MAP))
        panel.sendall(struct.pack(">HH", 1200, 539))
        assert link.pending.exception(timeout=4)
        link.accept()
        assert link.count == 3 and link.peer is None and link.touch == studio.CANCEL
        link.accept()
        assert link.touch == studio.IDLE
        # Actual listener rejoin after failure: full sync, then a stalled ACK.
        link.listener = stack.enter_context(socket.socket())
        link.listener.bind(("127.0.0.1", 0))
        link.listener.listen(1)
        link.listener.setblocking(False)
        panel = stack.enter_context(socket.create_connection(link.listener.getsockname(), timeout=3))
        wire = stack.enter_context(panel.makefile("rb"))
        link.accept()
        link.peer.settimeout(.5)
        link.send(bytes(rt.MAP), image)
        receive(image.full())
        assert isinstance(link.pending.exception(timeout=4), socket.timeout)
        link.accept()
        assert link.count == 3 and link.peer is None and link.touch == studio.IDLE
    print("PASS: gesture ownership, cancellation, tile history, USB delay, reconnect and timeout")


def run(*args, fails=False, timeout=20):
    result = subprocess.run([*FCM, *args], env=ENV, capture_output=True, text=True, timeout=timeout)
    assert bool(result.returncode) == fails, result
    return result.stderr if fails else result.stdout


def browser_http():
    assert studio.authority(80) == "127.0.0.1"
    assert studio.authority(8123) == "127.0.0.1:8123"
    assert 0 < studio.Handler.timeout <= 30
    # Exercise a default-port browser's headers on an unprivileged test socket.
    with ExitStack() as stack:
        stack.enter_context(patch.object(studio.Handler, "timeout", .2))
        server = stack.enter_context(studio.ThreadingHTTPServer(("127.0.0.1", 0), studio.Handler))
        server.server_port = 80
        server.preview = studio.Preview()
        server.offline = True
        thread = threading.Thread(target=server.serve_forever, args=(.02,), daemon=True)
        thread.start()
        stack.callback(thread.join)
        stack.callback(server.shutdown)
        local = "127.0.0.1"
        for host, origin, status in ((local, local, 204), (local + ":80", local, 204),
                                     (local, local + ":81", 400), (local + ":81", local, 400)):
            http = HTTPConnection(*server.server_address, timeout=3)
            stack.callback(http.close)
            http.request("POST", "/control", '{"theme":1}', {
                "Host": host, "Origin": "http://" + origin, "X-FCM": "studio"})
            response = http.getresponse()
            assert response.status == status
            response.read()
        assert http.sock.recv(1) == b""  # Idle HTTP/1.1 connection was released.
        with socket.create_connection(server.server_address, timeout=3) as raw:
            raw.sendall(b"GET /frame/\xb2 HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                        b"X-FCM: studio\r\nConnection: close\r\n\r\n")
            response = b""
            while chunk := raw.recv(4096):
                response += chunk
        assert response.startswith(b"HTTP/1.1 404 "), response
    print("PASS: Studio default port, explicit port, idle timeout and malformed frame path")


def place_fixture():
    def point(xy, **props):
        return {"geometry": {"type": "Point", "coordinates": xy}, "properties": props}

    features = [None, {}, point([0, 0]), point([0, False], name="Bool"),
                point([0, "12"], name="Text"), point([90, 105], name="Swapped"),
                point([181, 0], name="Out of range"), point([1], name="Incomplete"),
                point([-118.3002933, 34.1182187], name="Griffith   Observatory", housenumber="2800",
                      street="East Observatory Road", city="Los Angeles", state="California"),
                point([180, -90], name="Pole", city="Pole", country="Antarctica")]
    return json.dumps({"features": features})


def place_controls():
    matches = places.results(place_fixture())
    assert matches == [["Griffith Observatory, 2800 East Observatory Road, Los Angeles, California",
                        34.1182187, -118.3002933], ["Pole, Antarctica", -90, 180]]
    assert places.results('{"features":[]}') == []
    assert len(places.results(json.dumps({"features": json.loads(place_fixture())["features"]*3}))) == 4
    view = studio.Preview()
    videos = [["Launch", "https://www.youtube.com/watch?v=aBCD_67-901"]]
    view.update({"videos": videos}, bytes(rt.MAP))
    view.update({}, bytes(rt.MAP))
    assert json.loads(view.info)["videos"] == videos and json.loads(view.info)["video_seq"] == 1
    view.update({"videos": videos, "offline": True}, bytes(rt.MAP))
    assert not json.loads(view.info)["videos"]
    view.update({"videos": videos}, bytes(rt.MAP))
    assert json.loads(view.info)["video_seq"] == 4  # Selecting the same video again is a new offer.
    view.update({"place_prompt": 1}, bytes(rt.MAP))
    assert not json.loads(view.info)["videos"]
    view.update({"videos": videos}, bytes(rt.MAP))
    for _ in range(view.history.maxlen):
        view.update({}, bytes(rt.MAP))
    assert not json.loads(view.info)["videos"]
    query = {"ticket": 4, "query": "Griffith Observatory"}

    def reject(action, data):
        try:
            action(data)
        except ValueError:
            return
        raise AssertionError(f"Accepted invalid location input: {data}")

    with patch.object(places, "search", return_value=matches) as lookup, \
         patch.object(studio.time, "monotonic", return_value=1):
        reject(view.search, query)
        view.update({"place_prompt": 4}, bytes(rt.MAP))
        for bad in (None, {}, dict(query, ticket=3), dict(query, query=" "), dict(query, query="a"*161)):
            reject(view.search, bad)
        for bad in ([4, 0], [4, 91, 0], [4, 0, -181], [4, True, 0], [4, 0, float("nan")],
                    [3, 1, 2], [4, 0, "text"], [True], [4, 0, 0, "text"]):
            reject(view.control, {"place": bad})
        lookup.assert_not_called()
        assert view.search(query) == matches
        reject(view.search, query)  # too soon
        lookup.assert_called_once_with(query["query"])
        reply = [4, *matches[0][1:]]
        view.control({"place": reply})
        reject(view.control, {"place": [4]})  # Two tabs share the same dialog.
        view.update({"place_prompt": 4}, bytes(rt.MAP))  # Previous draw still in flight.
        reject(view.control, {"place": [4, 0, 0]})
        controls = {}
        view.input(controls, studio.IDLE)
        assert controls == {"place": reply}
        controls.clear()
        view.input(controls, studio.IDLE)
        assert not controls
        view.update({"place_prompt": 0}, bytes(rt.MAP))
        reject(view.control, {"place": reply})
        view.update({"place_prompt": 5}, bytes(rt.MAP))
        view.control({"place": [5, 0, 0]})
        view.update({"place_prompt": 6}, bytes(rt.MAP))
        view.input(controls, studio.IDLE)
        assert not controls  # A newer editor prompt superseded that selection.
    # Exercise the browser endpoint with a real loopback request and stub only
    # the provider. Never contact Photon from the test suite.
    with ExitStack() as stack:
        server = stack.enter_context(studio.ThreadingHTTPServer(("127.0.0.1", 0), studio.Handler))
        server.preview = studio.Preview()
        server.preview.update({"place_prompt": 4}, bytes(rt.MAP))
        server.offline = True
        thread = threading.Thread(target=server.serve_forever, args=(.02,), daemon=True)
        thread.start()
        stack.callback(thread.join)
        stack.callback(server.shutdown)
        http = HTTPConnection(*server.server_address, timeout=5)
        stack.callback(http.close)
        opener = stack.enter_context(patch.object(places.urllib.request, "build_opener"))
        download = opener.return_value.open

        def request(status, headers=None):
            http.request("POST", "/places", json.dumps(query), {"X-FCM": "studio"} if headers is None else headers)
            reply = http.getresponse()
            assert reply.status == status and reply.getheader("Cache-Control") == "no-store"
            return reply.read()

        request(400)
        server.offline = False
        request(400, {})
        download.assert_not_called()
        download.return_value = io.BytesIO(place_fixture().encode())
        download.return_value.status = 200
        query["query"] = "Café & Park"
        assert json.loads(request(200)) == matches
        opener.assert_called_once_with(NoRedirect)
        url = urlsplit(download.call_args.args[0].full_url)
        assert (url.scheme, url.netloc, url.path) == ("https", "photon.komoot.io", "/api/")
        assert parse_qs(url.query) == {"q": [query["query"]], "limit": ["4"], "lang": ["en"]}
        server.preview.next_search = 0
        download.side_effect = OSError(query["query"])
        assert not request(503)
    print("PASS: GeoJSON, explicit search, offline refusal, lookup failure and one-frame site selection")


def fits(name, n):
    """Smallest supported FITS headers, with a partial last bin and irregular MHz."""
    site, day, hms, _ = name.split("_")

    def block(data):
        return data + bytes(-len(data) % 2880)

    def header(**fields):
        cards = [f"{k:<8}= {v}".ljust(80) for k, v in fields.items()] + ["END".ljust(80)]
        return "".join(cards).ljust(2880).encode()

    image = header(SIMPLE="T", BITPIX=8, NAXIS=2, NAXIS1=n, NAXIS2=200, OBJECT="'Sun'",
                   INSTRUME=f"'{site}'", BUNIT="'digits'", CDELT1=".25", BSCALE=1, BZERO=0,
                   CTYPE1="'Time [UT]'", CTYPE2="'Frequency [MHz]'",
                   **{"DATE-OBS": f"'{day[:4]}/{day[4:6]}/{day[6:]}'",
                      "TIME-OBS": f"'{hms[:2]}:{hms[2:4]}:{hms[4:]}.387'"})
    table = header(XTENSION="'BINTABLE'", BITPIX=8, NAXIS=2, NAXIS1=(n+200)*8, NAXIS2=1,
                   PCOUNT=0, GCOUNT=1, TFIELDS=2, TTYPE1="'TIME'", TTYPE2="'FREQUENCY'",
                   TFORM1=f"'{n}D8.3'", TFORM2="'200D8.3'")
    rows = bytearray()
    for j in range(200):
        row = bytearray([50+j])*n
        row[3:5] = b"\x00\x80"
        row[12] = 255
        row[120*12+9:120*12+11] = b"\xfa\xfa"
        row[n//12*12-1] = 249
        rows.extend(row)
    # One dead channel. The last eight rows have distinct nominal frequencies
    # on some receivers, even though the software writes counters and gain.
    rows[:n] = bytes(n)
    rows[192*n:] = bytes([110])*n + bytes([90])*n + bytes(i % 255 for i in range(n))*6
    mhz = [200-j*.5-(10 if j>97 else 0) for j in range(200)]
    if name == callisto.BURST:
        mhz[-8:] = [50]*8
        mhz[33] = mhz[32]  # Both copies of a repeated channel must be dropped.
    axes = struct.pack(f">{n+200}d", *(i*.25 for i in range(n)), *mhz)
    return image + block(rows) + table + block(axes)


def radio_packets(utc):
    name = "TAIWAN-NCU_20261225_022003_59.fit.gz"
    nz = "NZ-WAIRAKEI-DLR_20261225_022003_02.fit.gz"
    index = "".join(f'href="{s}"' for s in (
        nz, name, name, "../"+name, name.replace("022003", "020000"),
        name.replace("022003", "022100"), name.replace("022003", "025966"),
        name.replace("022003", "010000"), name.replace("1225", "1224"),
        name.replace("59.fit", "58.fit"), "https://example.org/"+name)).encode()
    now = utc*60+30
    assert callisto.candidates(index, now, datetime.fromtimestamp(now, timezone.utc)) == [name, nz]
    recent, burst = fits(name, 3592), fits(callisto.BURST, 3600)
    with patch.object(weather.time, "time", return_value=now), \
         patch.object(weather.download, "read", side_effect=[index, gzip.compress(recent), gzip.compress(burst)]) as read:
        at, packet = weather.fetch(weather.SPECTRUM)
        old, archive = weather.fetch(weather.BURST)
        assert [c.args[0].full_url for c in read.call_args_list] == [
            callisto.ROOT+"2026/12/25/", callisto.ROOT+"2026/12/25/"+name, weather.URLS[weather.BURST]]
    start = (utc-15)*60000+3387
    assert at == utc and old == 28600500
    assert packet[:40] == struct.pack(">BIQHB24s", 18, utc, start, 299, 191, b"TAIWAN-NCU 59")
    assert len(packet) == 40+191*603 <= weather.MAX_PACKET
    assert struct.unpack_from(">IB6B", packet, 40) == (94500, 241, 0, 0, 0, 0, 241, 0)
    assert packet[45+240:45+242] == bytes((250, 9))  # First of two equal maxima.
    assert struct.unpack_from(">IB", packet, 40+190*603) == (199500, 51)
    assert archive[:40] == struct.pack(">BIQHB24s", 19, old, 1716029100387, 300, 189, b"BIR 01")
    assert 184000 not in [struct.unpack_from(">I", archive, 40+j*605)[0] for j in range(189)]
    axes = recent.index(b"XTENSION")+2880
    bad = (recent[:-1], recent.replace(b"digits", b"SFU   "), recent.replace(b"2026/12", b"2025/12"),
           recent.replace(b"3592D8.3", b"3592E8.3"), recent.replace(b"BSCALE  = 1", b"BSCALE  = 2"),
           recent[:axes]+struct.pack(">d", .01)+recent[axes+8:],
           recent[:axes+3592*8]+struct.pack(">d", float("nan"))+recent[axes+3593*8:])
    for data in bad:
        try:
            callisto.decode(name, data)
        except ValueError:
            continue
        raise AssertionError("Accepted malformed or unsupported solar FITS")
    for data in (gzip.compress(recent)[:-3], gzip.compress(bytes(800001))):
        with patch.object(weather.download, "read", return_value=data):
            try:
                weather.fetch(weather.BURST)
            except ValueError:
                continue
            raise AssertionError("Accepted truncated or oversized gzip")
    # A partial upload at the preferred site and a missing index at midnight.
    with patch.object(weather, "read_product", side_effect=[index, bad[0], fits(nz,3600)]) as read:
        assert callisto.fetch(read, now, False)[1][11:29].startswith(b"NZ-WAIRAKEI")
    previous = "NZ-WAIRAKEI-DLR_20261224_234500_02.fit.gz"
    midnight = (utc-155)*60
    with patch.object(weather, "read_product", side_effect=[
            OSError(), f'href="{previous}"'.encode(), fits(previous,3600)]) as read:
        assert callisto.fetch(read, midnight+60, False)[0] == midnight//60
        assert read.call_args.args[0] == callisto.ROOT+"2026/12/24/"+previous
    return [packet, archive], (index, recent, burst, bad)


def booster_report(seconds):
    # Fill exactly seconds buckets at 1 Hz, then leave a gap until the
    # original recording's final sample (which rounds past the last bucket).
    times = [round(i*(seconds-1)/12591, 3) for i in range(12592)] + [426.967]
    return json.dumps(dict(time=times, altitude=[11.3]*12593, velocity=[350.25]*12593))


def mission_packets(utc):
    timestamp = "2026-12-25T02:35:00Z"
    row = dict(id="00000000-0000-0000-0000-000000000001", status=dict(id=3),
               name="Falcon 9 | Example", net=timestamp, net_precision=dict(id=0),
               last_updated=timestamp, launch_designator="2026-293", webcast_live=True,
               pad=dict(latitude="34.632", longitude="-120.611", name="SLC-4E",
                        location=dict(name="Vándenberg"), country=dict(alpha_3_code="USA")),
               mission=dict(orbit=dict(abbrev="LEO"), description="Flight’s “A & B” (demo), #1; "+"Science mission. "*42),
               updates=[dict(created_on=timestamp, comment="OK."),
                        dict(created_on="bad date", comment="Omit this"),
                        dict(created_on="2026-12-24T05:00:00Z", comment="Earlier report.")],
               vid_urls=[dict(url="http://youtu.be/unsafe12345"),
                         dict(url="https://youtube.com.example.com/watch?v=unsafe12345"),
                         dict(url="https://youtu.be/aBCD_67-901?feature=share", title="Live"),
                         dict(url="https://www.youtube.com/watch?v=aBCD_67-901"),
                         dict(url="https://x.com/i/broadcasts/test123"),
                         dict(url="https://weibo.com/l/wblive/p/show/1022:12345")],
               timeline=[dict(type=dict(abbrev=n), relative_time=d) for n, d in
                         (("Liftoff","P0D"), ("Start","-PT3M5S"), ("SECO","PT8M9S"))])
    future = dict(row, id="00000000-0000-0000-0000-000000000002", status=dict(id=1),
                  net="2026-12-26T02:35:00Z", name="Rocket | Upcoming", launch_designator=None,
                  vid_urls=[dict(url="https://www.youtube.com/live/aBCD_67-901?feature=share", title="Briefing")])
    launches = json.dumps(dict(results=[row, future]))
    dsn = ('<dsn><station name="gdscc"/><dish name="DSS26" azimuthAngle="234" elevationAngle="47" '
           'activity="Tracking" windSpeed="2.35">'
           '<downSignal active="false" dataRate="80000000" spacecraft="OLD"/>'
           '<downSignal active="true" dataRate="472.9" spacecraft="NHPC" spacecraftID="-98" power="-150" band="X"/>'
           '<upSignal active="true" dataRate="0" spacecraft="NHPC" spacecraftID="-98" power="18" band="X"/>'
           '</dish><dish name="DSS23" windSpeed="28">'
           '<downSignal active="true" dataRate="NaN" spacecraft="SOHO" spacecraftID="-21" power="-120" band="S"/>'
           '<upSignal active="true" dataRate="0" spacecraft="SOHO" spacecraftID="-21" power="NaN" band="X"/>'
           '</dish><station name="mdscc"/><dish name="DSS63" azimuthAngle="45" elevationAngle="30" '
           'activity="Engineering Upgrades" windSpeed=""/>'
           f'<station name="cdscc"/><dish name="DSS43" windSpeed="0"/><timestamp>{utc*60000}</timestamp></dsn>')
    record = dict(NORAD_CAT_ID=101792, OBJECT_NAME="EXAMPLE", OBJECT_ID="2026-293A",
                  EPOCH="2026-12-25T02:35:00.000000", MEAN_MOTION=15.5, ECCENTRICITY=.00061,
                  INCLINATION=51.6323, RA_OF_ASC_NODE=67.7086, ARG_OF_PERICENTER=170.2665,
                  MEAN_ANOMALY=189.8454, BSTAR=.00010363506)
    fleet = json.dumps([record, dict(record, OBJECT_ID="2026-293B", NORAD_CAT_ID=101793, ECCENTRICITY=.2)])
    flight = booster_report(400)
    good = [launches, dsn, fleet, flight]
    invalid = [json.dumps(dict(results=[row, row])), dsn.replace('azimuthAngle="234"', 'azimuthAngle="361"'),
               json.dumps([dict(record, OBJECT_ID="2026-293")]), booster_report(399)]
    packets = []
    for k, text in enumerate(good, weather.LAUNCHES):
        _, packet = weather.decode(k, text.encode(), utc)
        assert len(packet)<=weather.MAX_PACKET
        packets.append(packet)
        try:
            weather.decode(k, invalid[k-weather.LAUNCHES].encode(), utc)
        except (KeyError, ValueError):
            continue
        raise AssertionError("Invalid mission feed accepted")
    assert packets[0].find(b"Start") < packets[0].find(b"Liftoff") < packets[0].find(b"SECO")
    assert sum(h != 65535 for h, v in struct.iter_unpack(">HH", packets[-1][5:])) == 400
    assert b"Vandenberg" in packets[0]
    assert packets[0][5] == 130 and packets[0].count(b"aBCD_67-901") == 2
    assert b"Earlier report" in packets[0] and b"Omit this" not in packets[0] and b"unsafe" not in packets[0]
    assert b"Flight's \"A & B\" (demo), #1;" in packets[0]
    full = dict(row, mission=dict(description="X"*2000), timeline=row["timeline"]*14,
                updates=[dict(created_on=timestamp, comment="Y"*300)]*30)
    rows = [dict(full, id=f"00000000-0000-0000-0000-{i:012d}") for i in range(32)]
    large = weather.decode(weather.LAUNCHES, json.dumps(dict(results=rows)).encode(), utc)[1]
    assert len(large)<=weather.MAX_PACKET and large.count(b"X"*1277+b"...\0")==32
    assert len(packets[1]) == 10+6*114 and b"OLD" not in packets[1]
    # DSN Now reports NaN for individual readings even on active links.
    assert weather.decode(weather.DSN, dsn.replace('"NaN"', '""').encode(), utc)[1] == packets[1]
    assert [struct.unpack_from(">dd", packets[1], 34+114*i) for i in range(4)] == [
        (472.9, -150), (0, 18), (-1, -120), (0, -1000)]
    assert [struct.unpack_from(">H", packets[1], 58+114*i)[0] for i in range(6)] == [24,24,280,280,65535,0]
    for value in ("Infinity", "-2", "1e13", "bad"):
        try:
            weather.decode(weather.DSN, dsn.replace('dataRate="NaN"', f'dataRate="{value}"').encode(), utc)
        except ValueError:
            continue
        raise AssertionError(f"Invalid DSN rate accepted: {value}")
    assert b"Engineering Upgrades" in packets[1]
    assert len(packets[2]) == 114 and packets[2][73:82] == b"2026-293A"
    assert struct.unpack_from(">HH", packets[3], 5) == (113,3503) and packets[3][-8:-4] == b"\xff"*4
    midnight = utc//1440*86400
    rows = "\n".join(f"{2440587.5+(midnight+i*600)/86400},t,0,{10000000+10*i},0," for i in range(145))
    ranges = json.dumps(dict(signature=dict(version="1.2"), result="Target body name: NH (-98)\n"
                        "Center body name: Earth (399)\nKM-S JDUT\n$$SOE\n"+rows+"\n$$EOE"))
    cache = missions.Ranges()
    with patch.object(weather, "read_product", return_value=ranges.encode()) as request:
        assert cache.resolve(request, midnight+300, [98, 155])[98] == 10000005
        assert cache.resolve(request, midnight+600, [98])[98] == 10000010
        request.assert_called_once()
    with patch.object(weather, "read_product", side_effect=OSError()) as request:
        assert 155 not in cache.resolve(request, midnight+605, [155])
        assert 98 in cache.resolve(request, midnight+610, [170])
        request.assert_called_once()
    # The DSN report stays usable even when Horizons has not responded yet.
    pending = []
    cache = missions.Ranges()
    def submit(job, args):
        pending.append((job, args))
    for delta in (300, 305):
        assert not cache.resolve(lambda *args: ranges.encode(), midnight+delta, [98, 155], submit)
    assert len(pending) == 1
    job, args = pending.pop()
    job(*args)
    assert cache.resolve(None, midnight+600, [98], submit) == {98: 10000010}
    assert not cache.resolve(None, midnight+86400, [], submit)
    return packets, (good, invalid, ranges)


def weather_packets(java_jar=None):
    """Build all observation and orbital products locally, including bad records."""
    stamp = "2026-12-25T02:35:00Z"
    utc = weather.minute(stamp)
    assert utc == 29969435
    oval = {"Observation Time": stamp, "Forecast Time": "2026-12-25T03:15:00Z",
            "coordinates": [[x, y, 28 if y==64 else 0] for y in range(-90,91) for x in range(360)]}
    radio = ("# Product Valid At : 2026-12-25 02:35 UTC\n" +
             " ".join(map(str, range(-178,180,4))) + "\n-----\n" +
             "".join(f"{y} |" + " 3.5"*90 + "\n" for y in range(89,-90,-2)))
    metar = ("raw_text,station_id,observation_time,latitude,longitude,temp_c,wind_speed_kt,wind_gust_kt,wx_string\n"
             f'"A,B",TEST,{stamp},38,-85,-2.4,14,22,-SN BR\n'
             f"METAR,SKIP,{stamp},,,1,1,,\nMETAR,NONE,{stamp},0,0,,,,\n")
    kp = [{"time_tag": stamp, "estimated_kp": 5.67},
          {"time_tag": "2026-12-25T02:33:00", "estimated_kp": 3},
          {"time_tag": "2026-12-25T02:36:00", "estimated_kp": None}]
    scales = {"0": {"DateStamp": stamp[:10], "TimeStamp": stamp[11:19],
                    "G": {"Scale": "1"}, "R": {"Scale": "3"}, "S": {"Scale": "0"}}}
    xray = [{"time_tag": stamp, "energy": "0.1-0.8nm", "flux": 1.3e-5},
            {"time_tag": stamp, "energy": "0.05-0.4nm", "flux": .003},
            {"time_tag": stamp, "energy": "0.1-0.8nm", "flux": .012, "electron_contaminaton": True},
            {"time_tag": stamp, "energy": "0.1-0.8nm", "flux": .012, "electron_contamination": True},
            {"time_tag": stamp, "energy": "0.1-0.8nm", "flux": .012, "electron_contaminaton": None},
            {"time_tag": stamp, "energy": "0.1-0.8nm", "flux": "0.012"}]
    feeds = (json.dumps(oval), radio, metar, json.dumps(kp), json.dumps(scales), json.dumps(xray))
    packets = []
    for k, text in enumerate(feeds):
        at, data = weather.decode(k, text.encode())
        assert at == utc and data.startswith(struct.pack(">BI", k, utc))
        packets.append(data)
    assert packets[0][9+26*360+275] == 28 and packets[1][5:7] == b"\0#"
    assert packets[2][5:] == struct.pack(">4sIHHBBBB", b"TEST", utc, 12800, 9500, 98, 14, 22, 2)
    assert packets[3][-3:] == bytes([9,255,17]) and packets[4][5:] == bytes([1,0,3])
    assert packets[5][-4:] == struct.pack(">I", 13000)
    with patch("urllib.request.build_opener") as opener:
        reply = opener.return_value.open.return_value = io.BytesIO(feeds[4].encode())
        reply.status = 200
        assert weather.fetch(4) == (utc, packets[4])
        opener.assert_called_once_with(NoRedirect)
        assert NoRedirect().redirect_request() is None
        reply = opener.return_value.open.return_value = io.BytesIO(feeds[4].encode())
        reply.status = 302
        try:
            weather.fetch(4)
        except ValueError as error:
            assert "302" in str(error)
        else:
            raise AssertionError("Accepted redirected weather data")
    assert [weather.condition(s) for s in ("-RA BR","FZRA","VCTS","FG","")] == [1,2,3,4,0]
    oval["coordinates"][0] = oval["coordinates"][1]
    invalid = (json.dumps(oval), radio.replace("-178", "-180"), metar.splitlines()[0],
               "[]", feeds[4].replace('"3"', 'null'), "[]")
    for number in weather.NORAD:
        record = dict(NORAD_CAT_ID=number, EPOCH="2026-12-25T02:35:30.137088",
                      MEAN_MOTION=15.50006571, ECCENTRICITY=.00066129, INCLINATION=51.6323,
                      RA_OF_ASC_NODE=67.7086, ARG_OF_PERICENTER=170.2665, MEAN_ANOMALY=189.8454,
                      BSTAR=.00010363506)
        data = json.dumps([record])
        at, packet = weather.decode(len(feeds), data.encode())
        assert at == utc and len(packet) == 73
        assert struct.unpack_from(">Id", packet, 5) == (number, utc*60+30.137088)
        packets.append(packet)
        feeds += (data,)
        invalid += (json.dumps([dict(record, NORAD_CAT_ID=0)]),)
    # Primary selection can change between minutes; alternate spacecraft,
    # flagged samples and missing values must not silently fill the gaps.
    active = dict(active=True, overall_quality=0, time_tag=stamp, source="SOLAR1")
    old = dict(active, time_tag="2026-12-25T02:33:00", source="ACE")
    rows = [dict(active, proton_speed=413.25, bz_gsm=-4.25),
            dict(active, active=False, proton_speed=861, bz_gsm=40),
            dict(active, time_tag="2026-12-25T02:34:00", overall_quality=1, proton_speed=300, bz_gsm=-8),
            dict(active, time_tag="2026-12-25T02:36:00", proton_speed=None, bz_gsm=None),
            dict(old, proton_speed=403, bz_gsm=0, bz_gse=3),
            dict(old, proton_speed="800", bz_gsm=False)]
    flares = [dict(max_time=stamp, max_class="M1.3"), dict(max_time=None, max_class=None),
              dict(max_time=old["time_tag"], max_class="C4.8")]
    feeds += (json.dumps(rows), json.dumps(rows), json.dumps(flares))
    invalid += (json.dumps([dict(active, proton_speed=-1)]), json.dumps([dict(active, bz_gsm=301)]),
                json.dumps([dict(max_time=stamp, max_class="Z1.2")]))
    for kind in (weather.WIND, weather.IMF, weather.FLARES):
        at, packet = weather.decode(kind, feeds[kind].encode(), utc)
        assert at == utc and kind == len(packets)
        packets.append(packet)
    assert len(packets) == weather.SPECTRUM == 18
    radio, samples = radio_packets(utc)
    packets.extend(radio)
    assert len(packets) == weather.LAUNCHES == 20
    flights, raw = mission_packets(utc)
    packets.extend(flights)
    assert len(weather.URLS) == len(packets) == len(weather.PERIOD) == 24
    assert weather.PERIOD[weather.LAUNCHES] == 20*60
    assert struct.unpack(">360H", packets[weather.WIND][5:])[-3:] == (4030, 65535, 4133)
    assert struct.unpack(">360H", packets[weather.IMF][5:])[-3:] == (30000, 65535, 29575)
    assert packets[weather.FLARES][5:] == struct.pack(">IcHIcH", utc-2, b"C", 48, utc, b"M", 13)
    assert weather.decode(weather.FLARES, b"[]", utc)[1] == packets[weather.FLARES][:5]
    with patch("urllib.request.build_opener") as opener:
        reply = opener.return_value.open.return_value = io.BytesIO(gzip.compress(feeds[weather.WIND].encode()))
        reply.status = 200
        assert weather.fetch(weather.WIND) == (utc, packets[weather.WIND])
    with tempfile.TemporaryDirectory() as folder, patch.object(weather, "fetch", return_value=feeds[6].encode()) as fetch:
        path = Path(folder)
        assert weather.orbital_data(6, path, True) == (None, True, weather.REFRESH)
        attempt, snapshot = path / "25544.attempt", path / "25544.json"
        now = utc*60+60
        with patch.object(weather.time, "time", return_value=now) as clock:
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), False, weather.REFRESH)
            # Align filesystem timestamps with the test clock on every host.
            os.utime(attempt, (now, now))
            os.utime(snapshot, (now+1, now+1))
            clock.return_value = now+weather.REFRESH-1
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), False, 1)
            assert weather.orbital_data(6, path, True) == ((utc, packets[6]), False, weather.REFRESH)
        fetch.assert_called_once_with(6)
        # A failed refresh returns the validated snapshot even after a restart.
        fetch.return_value = b"[]"
        now += weather.REFRESH
        with patch.object(weather.time, "time", return_value=now), patch("builtins.print"):
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), True, weather.REFRESH)
            os.utime(attempt, (now, now))
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), True, weather.REFRESH)
            assert weather.orbital_data(6, path, True) == ((utc, packets[6]), False, weather.REFRESH)
        assert fetch.call_count == 2
    for kind, key in ((weather.LAUNCHES, "launches"), (weather.FLEET, "fleet")):
        with tempfile.TemporaryDirectory() as folder, patch.object(weather.time, "time", return_value=utc*60) as clock, \
                patch.object(weather, "fetch", return_value=raw[0][kind-weather.LAUNCHES].encode()) as fetch:
            path = Path(folder)
            saved = (utc, packets[kind])
            assert weather.orbital_data(kind, path, False) == (saved, False, weather.PERIOD[kind])
            for suffix in ("attempt", "json"):
                os.utime(path / f"{key}.{suffix}", (utc*60, utc*60))
            clock.return_value += weather.PERIOD[kind]-1
            assert weather.orbital_data(kind, path, False) == (saved, False, 1)
            assert weather.orbital_data(kind, path, True) == (saved, True, weather.PERIOD[kind])
            fetch.assert_called_once_with(kind)
            clock.return_value += 1
            fetch.return_value = b"{}"
            with patch("builtins.print"):
                assert weather.orbital_data(kind, path, False) == (saved, True, weather.PERIOD[kind])
            assert fetch.call_count == 2
    check_schedule(utc, raw[0][0].encode(), packets[weather.LAUNCHES])
    for kind, bad in enumerate(invalid):
        try:
            weather.decode(kind, bad.encode(), utc)
        except ValueError:
            continue
        raise AssertionError(f"Accepted invalid weather product {kind}")
    if java_jar:
        check_android(java_jar, feeds, invalid, packets, utc, samples, raw)
    return utc, packets[:6], packets[weather.WIND:weather.SPECTRUM], radio


RETRIES = [("Fri, 25 Dec 2026 02:38:21 GMT", 201), ("48", 60), ("3600", 3600),
           ("25 Dec 2026 02:38:21 +0000", 201), ("25 Dec 2026 02:38 -0000", 180),
           ("25 Dec 2026 03:38 +01", 180), ("25 Dec 2026 02:38 -1800", 64980),
           ("25 Dec 2026 02:38 -1801", 1200), ("25 Dec 2026 02:38 +1260", 1200),
           ("25 Dec 26 02:38 GMT", 1200), ("25 Dec 2026 24:00 GMT", 1200),
           ("31 Feb 2027 02:38 GMT", 1200), ("25 Dec 2026 02:38:60 GMT", 1200),
           ("Sat, 25 Dec 2026 02:38:21 GMT", 1200), ("Fri, 25 Dec 2026 02:38:21 EST", 1200),
           ("Fri, 25 Dec 2026 02:38:21 GMT invalid", 1200),
           ("86401", 86400), ("0", 60), ("-1", 1200), ("later", 1200),
           ("9223372036854775807", 1200), ("", 1200)]


def check_schedule(utc, data, packet):
    start, kind = utc*60, weather.LAUNCHES
    for value, expected in RETRIES:
        assert launch_schedule.retry_after(value, start) == expected
    assert launch_schedule.retry_after(None, start) == 1200
    with tempfile.TemporaryDirectory() as tmp, patch.object(Path, "home", return_value=Path(tmp)), \
            patch.object(time, "time", return_value=start) as clock, \
            patch.object(time, "monotonic", return_value=0) as ticks, \
            patch.object(weather, "background", side_effect=lambda job, args: job(*args)), \
            patch.object(weather, "fetch", return_value=data) as fetch:
        cache = Path(tmp)/".cache/fcmcpux/orbits"
        def step(client, elapsed):
            clock.return_value = start + elapsed
            ticks.return_value = elapsed
            client.inputs(1 << kind)
            return client.inputs(1 << kind)
        assert base64.b64decode(step(weather.Client(), 0)[2]) == packet
        resumed = weather.Client()
        assert base64.b64decode(step(resumed, 1199)[2]) == packet
        assert resumed.due[kind] == 1200 and fetch.call_count == 1
        fetch.side_effect = HTTPError(missions.LIBRARY, 429, "limited", {"Retry-After": "3600"}, io.BytesIO())
        assert step(resumed, 1200)[1] == 1 << kind and resumed.due[kind] == 4800
        resumed = weather.Client()
        assert base64.b64decode(step(resumed, 2400)[2]) == packet
        assert resumed.due[kind] == 4800
        step(resumed, 4799)
        assert fetch.call_count == 2
        fetch.side_effect = None
        assert step(resumed, 4800)[1] == 0 and fetch.call_count == 3
        clock.return_value += 1200
        assert weather.orbital_data(kind, cache, False, True)[1:] == (False, 0)
        fetch.side_effect = OSError("offline fixture")
        assert weather.orbital_data(kind, cache, False)[1:] == (True, 300)
        clock.return_value += 299
        assert weather.orbital_data(kind, cache, False)[1:] == (True, 1)
        clock.return_value = start + 4800 + 86401
        assert weather.orbital_data(kind, cache, True) == (None, True, 1200)
        assert fetch.call_count == 4
        marker, snapshot = cache/"launches.attempt", cache/"launches.json"
        interrupted = clock.return_value
        for contents in (b"", b"partial", struct.pack(">q?", 86400001, True)):
            marker.write_bytes(contents)
            os.utime(marker, (interrupted, interrupted))
            clock.return_value = interrupted + 299
            assert weather.orbital_data(kind, cache, False) == (None, True, 1)
        snapshot.write_bytes(b'{"results":[{"id":13}]}')
        os.utime(snapshot, (interrupted, interrupted))
        assert weather.orbital_data(kind, cache, True) == (None, True, 1200)
        assert fetch.call_count == 4
        clock.return_value += 1
        fetch.side_effect = None
        assert weather.orbital_data(kind, cache, False)[1:] == (False, 1200)
        assert snapshot.read_bytes() == data and fetch.call_count == 5
        # A wall clock correction can put both files in the future.
        clock.return_value -= 60
        assert weather.orbital_data(kind, cache, True) == (None, True, 1200)
        assert weather.orbital_data(kind, cache, False)[1:] == (False, 1200)
        assert fetch.call_count == 6
    print("PASS: Studio cache age, 429 across restarts, network retry, expiry and interrupted or damaged downloads")


def check_android(jar, feeds, invalid, packets, utc, samples, raw):
    """Run the native Android adapter's Java parser on the same offline samples."""
    sdk = Path(os.environ["ANDROID_HOME"]) / "platforms/android-35/android.jar"
    java = Path(os.environ["JAVA_HOME"]) / "bin"
    with tempfile.TemporaryDirectory(prefix="Weather test ") as folder:
        work = Path(folder)
        (work / "retries").write_text("".join(f"{n}\t{v}\n" for v, n in RETRIES))
        (work / "places.json").write_text(place_fixture())
        for kind, text in enumerate(feeds):
            (work / f"{kind}.txt").write_text(text)
            (work / f"{kind}.bad").write_text(invalid[kind])
        for kind, packet in enumerate(packets):
            (work / f"{kind}.bin").write_bytes(packet)
        for kind, (good, bad) in enumerate(zip(*raw[:2]), weather.LAUNCHES):
            (work / f"{kind}.txt").write_text(good)
            (work / f"{kind}.bad").write_text(bad)
        (work / "horizons.json").write_text(raw[2])
        index, recent, burst, bad = samples
        (work / "index").write_bytes(index)
        (work / "recent.fit").write_bytes(recent)
        (work / "burst.fit").write_bytes(burst)
        (work / "burst.fit.gz").write_bytes(gzip.compress(burst))
        for i, data in enumerate(bad):
            (work / f"bad{i}.fit").write_bytes(data)
        subprocess.run([java / "javac", "--release", "8", "-cp", os.pathsep.join((jar, str(sdk))),
                        "-d", work, ROOT / "examples/observatory/android/WeatherFeeds.java",
                        ROOT / "examples/observatory/android/Callisto.java",
                        ROOT / "examples/observatory/android/MissionFeeds.java",
                        ROOT / "examples/observatory/android/YouTubeDialog.java",
                        ROOT / "examples/observatory/android/LaunchSchedule.java",
                        ROOT / "examples/observatory/android/Places.java",
                        ROOT / "examples/observatory/android/Contacts.java",
                        ROOT / "examples/observatory/android/FrameClock.java",
                        ROOT / "examples/observatory/android/Viewport.java",
                        ROOT / "tests/WeatherTest.java"], check=True)
        subprocess.run([java / "java", "-cp", os.pathsep.join((jar, folder)),
                         "com.flynncomm.fcmcpux.observatory.WeatherTest", work, str(utc)], check=True)


def gesture_endpoints(program, utc, packets):
    """Compare actual tiles starting from the same paused scene in each run."""
    cases = (
        ((140, 880), "Flight time", (427, 220), (1108, 220)),
        ((140, 642), "Plan time", (445, 420), (752, 420)),
        ((251, 430), "Antenna", (510, 225), (641, 225)),
        ((595,), "Radio time", (423, 435), (1120, 435)),
        ((595,), "Frequency", (64, 420), (348, 420)),
        ((595,), "Gain", (108, 230), (314, 230)),
        ((595,), "Waterfall", (451, 261), (1030, 143)),
        ((595, 710), "Spectrogram", (451, 261), (1030, 143)),
    )
    for pages, label, start, end in cases:
        with ExitStack() as cleanup:
            scene = rt.Worker(program)
            cleanup.callback(scene.close)
            controls = rt.DEFAULTS.copy()

            def draw(worker, touch, dt=0, extra=()):
                values = rt.frame_input(dt, touch, False, False, controls) + [utc, 0, *extra]
                meta, tiles = worker.frame(values)
                controls.update({k: meta[k] for k in rt.KEYS})
                screen.update(tiles)
                return meta

            screen = rt.Screen()
            draw(scene, studio.IDLE, .1, [base64.b64encode(p).decode() for p in packets])
            for _ in range(23):
                draw(scene, studio.IDLE, .1)
            for i, x in enumerate(pages):
                # Antenna is reached via the station list.
                y = 30 if not i else 442 if label == "Antenna" else 505
                for pressed in (1, 0):
                    draw(scene, (x, y, pressed), .1)
            controls["paused"] = 1
            for _ in range(22):
                meta = draw(scene, studio.IDLE, .1)
            assert label in {r["id"] for r in meta["regions"]}, label
            saved = controls.copy()

            def render(up, move=None, cancel=False):
                controls.update(saved)
                worker = rt.Worker(program, scene)
                try:
                    draw(worker, studio.IDLE)
                    draw(worker, (*start, 1))
                    if move:
                        draw(worker, (*move, 1))
                    draw(worker, (*up, 2 if cancel else 0))
                    for _ in range(8 if label == "Gain" else 4):
                        draw(worker, studio.IDLE, .1 if label == "Gain" else 0)
                    return screen.full()
                finally:
                    worker.close()

            mid = tuple((a+b)//2 for a, b in zip(start, end))
            tap, full = render(start), render(end, end)
            assert tap != full and render(end) == render(end, mid) == full, label
            assert render((0, 0)) == render(end, cancel=True) == tap, label
    print("PASS: eight Observatory controls, coalesced and partial drags, taps, cancellation and positionless up")


def product_recovery(program, utc, wind):
    kind = weather.BOOSTER
    bit = 1 << kind
    idle = rt.frame_input(.05, studio.IDLE, False, False, rt.DEFAULTS)
    good = booster_report(400).encode()
    at, packet = weather.decode(kind, good)
    # Give native validation a well-framed product with only 399 seconds,
    # bypassing the Python decoder, alongside a healthy unrelated product.
    bad = packet[:5] + b"\xff"*4 + packet[9:]
    with ExitStack() as stack, patch.object(rt, "compile_app", return_value=0), \
            patch.object(weather, "background") as jobs, patch.object(weather.time, "time", return_value=utc*60):
        builds = studio.Builds(rt.DEFAULT_APP, program, stack)
        client = weather.Client()

        def draw(inputs=None):
            pair = builds.draw(idle + (inputs or client.inputs(0)))
            if pair:
                meta = pair[0]
                if meta["rejected"]:
                    client.rejected(meta["rejected"], builds.worker.products)
                return meta

        def reload():
            builds.pending = builds.dependencies.copy()
            builds.build_start = time.time_ns()
            builds.due = 0
            builds.future = Future()
            builds.future.set_result(0)

        def stop():
            builds.worker.process.terminate()
            builds.worker.process.wait(timeout=2)

        assert draw()["updated"][kind] == 0
        client.inputs(bit)
        jobs.assert_called_once()
        with patch.object(weather, "read_product", return_value=booster_report(387).encode()):
            client.download(kind)
        assert client.inputs(bit)[1:] == [bit] and not client.last[kind]
        assert 0 < client.due[kind]-time.monotonic() <= 60
        client.due[kind] = 0
        client.inputs(bit)
        assert jobs.call_count == 2
        client.finished.put((kind, at, bad, time.monotonic()))
        client.finished.put((weather.WIND, utc, wind, time.monotonic()))
        meta = draw()
        assert meta["rejected"] == meta["failed"] == bit and not builds.stalled
        assert builds.worker.products == {weather.WIND: wind}
        assert not client.last[kind] and 0 < client.due[kind]-time.monotonic() <= 60
        reload()
        meta = draw()
        assert not meta["rejected"] and not meta["updated"][kind] and meta["updated"][weather.WIND] == utc
        for during in (True, False):
            # The download can finish during the outage or on the frame
            # that discovers the failed transport.
            stop()
            if during:
                assert draw() is None and builds.stalled
            with patch.object(weather, "read_product", return_value=good):
                client.download(kind)
            assert draw() is None and builds.stalled
            assert client.last[kind] == at and client.due[kind] == float("inf")
            for _ in range(2):
                reload()
                meta = draw(client.inputs(bit))
                assert builds.worker.restored and not builds.stalled and not meta["rejected"]
                assert meta["updated"][kind] == at and builds.worker.products[kind] == packet
            assert jobs.call_count == 2
            client.finished.put((kind, at, bad, time.monotonic()))
            assert draw()["rejected"] == bit and builds.worker.products[kind] == packet
            assert client.last[kind] == at and client.failed & bit
            reload()
            assert draw()["updated"][kind] == at and not builds.stalled
    print("PASS: booster coverage, per-product rejection, retry, transport loss and repeated recovery")


def weather_session(root):
    utc, packets, scope, radio = weather_packets()
    client = weather.Client()
    client.due[0] = client.due[1] = float("inf")
    client.finished.put((0, utc, packets[0], 30))
    client.finished.put((1, 0, None, 50))
    with patch.object(weather.time, "time", return_value=(utc+60)*60), \
         patch.object(weather.time, "monotonic", return_value=3600), \
         patch.object(weather.threading, "Thread") as threads:
        inactive = client.inputs(0)
        assert inactive[:2] == [utc+60, 2] and base64.b64decode(inactive[2]) == packets[0]
        threads.assert_not_called()
        client.inputs(3)
        assert threads.call_count == 2
        client.inputs(3)
        assert threads.call_count == 2
        client.finished.put((weather.WIND, utc, scope[0], 3540))
        client.finished.put((weather.IMF, 0, None, 3540))
        client.finished.put((weather.FLARES, utc, scope[2], 3540))
        result = client.inputs(7 << weather.WIND)
        assert result[1] == 2 | (1 << weather.IMF)
        assert list(map(base64.b64decode, result[2:])) == [scope[0], scope[2]]
        assert threads.call_count == 3 and threads.call_args.kwargs["args"] == (weather.IMF,)
        assert client.due[weather.WIND] == client.due[weather.FLARES] == 3660
        mask = 3 << weather.SPECTRUM
        client.finished.put((weather.SPECTRUM, utc, radio[0], 3540))
        client.finished.put((weather.BURST, 28600500, radio[1], 3540))
        assert list(map(base64.b64decode, client.inputs(mask)[2:])) == radio
        assert client.due[weather.SPECTRUM:weather.LAUNCHES] == [4440, float("inf")]
        older = radio[0][:5]+struct.pack(">Q", client.spectrum_ms-1)+radio[0][13:]
        client.finished.put((weather.SPECTRUM, utc, older, 3590))
        assert client.inputs(mask)[1:] == [2 | (1 << weather.IMF) | (1 << weather.SPECTRUM)]
        assert client.due[weather.SPECTRUM] == 3650
    with patch.object(weather, "fetch", side_effect=AssertionError("unexpected network call")) as fetch:
        offline = weather.Client(offline=True)
        with patch.object(weather.time, "time", return_value=utc*60):
            assert offline.inputs(0) == [utc, 0]  # Sky has a clock before Weather opens.
        assert offline.inputs(25)[1:] == [25]
        assert offline.inputs(7 << weather.WIND)[1:] == [25 | (7 << weather.WIND)]
        assert offline.inputs(mask)[1:] == [25 | (7 << weather.WIND) | mask]
        client = weather.Client()
        client.due = [float("inf")]*len(packets)
        for k, packet in enumerate(packets):
            client.finished.put((k, utc, packet, time.monotonic()))
        with patch.object(weather.time, "time", return_value=utc*60):
            update = client.inputs(25)
            assert update[:2] == [utc, 0] and list(map(base64.b64decode, update[2:])) == packets
            assert client.inputs(25) == [utc, 0]
            client.finished.put((0, 0, None, time.monotonic()))
            assert client.inputs(25) == [utc, 1] and client.last[0] == utc
            client.finished.put((0, utc-1, packets[0], time.monotonic()))
            assert client.inputs(25) == [utc, 1]
            client.finished.put((0, utc, packets[0], time.monotonic()))
            assert client.inputs(25) == [utc, 0, update[2]]
        fetch.assert_not_called()

    program, trace = root / "wx", root / "wx.jsonl"
    # Replay below uses a clean one-shot build. The live build should
    # reuse all translation units, including the large catalog.
    cache = {}
    rt.compile_app(rt.DEFAULT_APP, program, cache)
    objects = {obj: obj.stat().st_mtime_ns for obj in cache}
    assert len(objects) == len(rt.SOURCES) + 1 + len(project.load(rt.DEFAULT_APP).sources)
    rt.compile_app(rt.DEFAULT_APP, program, cache)
    assert all(obj.stat().st_mtime_ns == stamp for obj, stamp in objects.items())
    gesture_endpoints(program, utc, packets + scope + radio + mission_packets(utc)[0])
    product_recovery(program, utc, scope[0])
    if sys.platform == "darwin":
        flags = shlex.split(os.environ.get("CFLAGS", ""))
        enabled = {s for f in flags if f.startswith("-fsanitize=") for s in f.split("=")[1].split(",")}
        for sanitizer, lib in (("address","asan"), ("thread","tsan")):
            if sanitizer in enabled:
                assert f"libclang_rt.{lib}" in subprocess.check_output(["otool", "-L", program], text=True)
        if "undefined" in enabled:
            assert "__ubsan_handle_" in subprocess.check_output(["nm", "-u", program], text=True)
    started = time.monotonic()
    with ExitStack() as stack:
        worker = rt.Worker(program)
        stack.callback(worker.close)
        stream = stack.enter_context(trace.open("w"))
        controls = rt.DEFAULTS.copy()
        screen = rt.Screen()

        def frame(x, y, down, extra):
            values = rt.frame_input(.05, (x,y,down), False, False, controls) + extra
            meta, data = worker.frame(values)
            controls.update({k: meta[k] for k in rt.KEYS})
            assert not meta["overflow"]
            rt.record(stream, values, meta, data)
            screen.update(data)
            return meta, data

        def coordinates():
            # Two value fields, excluding the changing globe and instructions.
            return [screen.tiles[y*60+x] for y in range(7,14) for x in range(3,18)]

        def regions(meta):
            return {r["id"] for r in meta["regions"]}

        def orbit_tap(x, y):
            frame(x,y,1,[utc,0])
            frame(x,y,0,[utc,0])
            return frame(0,0,0,[utc,0])[0]

        # The opening runs on frame time, overlaps the GP request and
        # survives a compatible reload without starting the sequence again.
        initial = frame(0,0,0,[utc,0])[0]
        assert initial["weather"] == 1<<6 and "First light" in regions(initial)
        for i in range(46):
            if i in (12, 34):
                restored = rt.Worker(program, worker)
                stack.callback(restored.close)
                assert restored.restored
                snap, tiles = restored.frame(rt.frame_input(.05, studio.IDLE, False, False, controls)+[utc,0])
            initial, data = frame(0,0,0,[utc,0])
            if i in (12, 34):
                assert tiles==screen.full() and regions(initial)==regions(snap)
            assert initial["weather"] == 1<<6
            if i<40:
                assert not initial["reused"] and len(data)>rt.MAP
        assert "First light" not in regions(initial) and "Downlink" not in regions(initial)
        assert {"Ground track", "Globe", "Passes", "Details", "Location"} <= regions(initial)
        assert frame(0,0,0,[utc,0])[0]["reused"]
        assert not frame(0,0,0,[utc+1/60,0])[0]["reused"]
        # Orbit: throw across the globe, catch it and open the stationary
        # crosshair. The tap that arrests rotation must not pick another site.
        assert "LANDSAT 8" in regions(orbit_tap(200,115))
        held_picker = orbit_tap(1090,30)
        assert held_picker["paused"] and "LANDSAT 8" in regions(held_picker)
        chosen = orbit_tap(730,150)
        assert chosen["paused"] and chosen["weather"] == 1<<7
        # Location disables playback without releasing the held Orbit time.
        editor = orbit_tap(410,500)
        assert editor["controls"] == 7 and not editor["paused"]
        controls.update(paused=1, speed=4)
        disabled = frame(0,0,0,[utc,0])[0]
        assert not disabled["paused"] and disabled["speed"] == 1
        assert orbit_tap(1090,30)["paused"]  # Cancel
        assert not orbit_tap(1090,30)["paused"]  # Now
        assert "WRS crossing" in regions(orbit_tap(700,210))
        assert "Ground track" in regions(orbit_tap(990,83))
        assert "Reference MHz" not in regions(orbit_tap(880,500))
        assert "Elevation mask" in regions(orbit_tap(760,500))
        assert "Use center" in regions(orbit_tap(645,505))
        frame(795,265,1,[utc,0])
        frame(880,300,1,[utc,0])
        frame(880,300,0,[utc,0])
        frame(0,0,0,[utc,0])
        stopped = orbit_tap(750,260)
        assert {"Earth", "Auto spin", "Use center"} <= regions(stopped)
        review = orbit_tap(1070,426)
        assert {"Location globe", "City 1", "Apply"} <= regions(review)
        assert not {"Earth", "Downlink", "Run"} & regions(review)
        assert not review["weather"] and not review["place_prompt"]
        first = coordinates()
        orbit_tap(1090,30)  # Cancel
        assert "Apply" in regions(orbit_tap(795,265)) and coordinates()==first
        orbit_tap(1090,30)
        assert "Apply" in regions(orbit_tap(848,278)) and coordinates()!=first
        selected = coordinates()
        orbit_tap(1090,30)
        frame(848,278,1,[utc,0])
        frame(797,266,0,[utc,0])  # Drop inside the sight.
        assert "Apply" in regions(orbit_tap(1070,426)) and coordinates()==selected
        assert "Earth" in regions(orbit_tap(1070,426))  # Apply the tapped point.
        assert "Clear site" in regions(orbit_tap(1070,426)) and coordinates()==selected
        orbit_tap(1090,30)
        assert "Auto spin" not in regions(orbit_tap(495,425))
        assert "Clear site" in regions(orbit_tap(1070,426))
        assert "Auto spin" not in regions(orbit_tap(125,432))

        assert frame(850,30,1,[])[0]["weather"] == 25
        meta = frame(850,30,0,update)[0]
        assert meta["updated"] == [utc]*6+[0]*(len(weather.URLS)-6)
        calls = {r["id"]: r["calls"] for r in meta["regions"]}
        assert not calls["Surface"] and calls["Layer details"] > 300 and calls["Weather readout"]
        for _ in range(40):
            frame(0,0,0,[utc,0])
        meta, idle = frame(0,0,0,[utc,0])
        assert meta["reused"] and meta["weather"] == 25 and meta["calls"] == 0
        assert idle == bytes(rt.MAP) and all(not r["ns"] and not r["calls"] for r in meta["regions"])
        original = screen.full()
        kp_detail = orbit_tap(999,181)
        assert kp_detail["weather"] == 1<<3 and {"Peak Kp","Latest","Scope cursor","Map"} <= regions(kp_detail)
        assert "1 H" in regions(orbit_tap(973,87))
        frame(575,275,1,[utc,0])
        assert frame(575,275,1,[utc,0])[0]["reused"]
        frame(575,275,0,[utc,0])
        orbit_tap(105,430)
        assert orbit_tap(770,507)["weather"] == 1<<5 | 1<<weather.FLARES
        assert "Peak flux" in regions(orbit_tap(1090,30))
        assert orbit_tap(530,507)["weather"] == 25 and screen.full()==original
        scales = orbit_tap(997,405)
        assert scales["weather"] == 1<<4 and {"Geomagnetic","Solar radiation","Radio blackout"} <= regions(scales)
        for y in (200, 300, 360):
            assert "Scales" in regions(orbit_tap(118,y))
        orbit_tap(528,507)
        assert "GOES X-ray" in regions(orbit_tap(220,131))
        assert "Peak flux" in regions(orbit_tap(925,135))
        assert "GOES X-ray" in regions(orbit_tap(526,505))
        orbit_tap(104,129)
        # Same-minute corrections, presentation controls and leaving Inspect
        # all require repainting, even if the final RGB values happen to match.
        assert not frame(0,0,0,[utc,0,update[2]])[0]["reused"]
        for key, value in (("theme",2), ("scale",.95), ("inspect",1), ("inspect",0)):
            controls[key] = value
            meta, delta = frame(0,0,0,[utc,0])
            assert not meta["reused"] and len(delta)>rt.MAP
        assert frame(0,0,0,[utc,0])[0]["reused"]
        assert not frame(0,0,0,[utc+1,0])[0]["reused"]
        frame(720,260,1,[utc,0])
        meta, delta = frame(720,260,1,[utc,0])
        assert meta["reused"] and delta == bytes(rt.MAP) and meta["weather"] == 25
        assert "Weather map" in regions(meta)
        assert not frame(720,260,1,[utc,0,update[2]])[0]["reused"]
        assert frame(720,260,1,[utc,0])[0]["reused"]
        assert frame(*studio.CANCEL,[utc,0])[1] == bytes(rt.MAP)
        frame(634,266,1,[utc,0])
        frame(591,243,0,[utc,0])
        for _ in range(4):
            meta, delta = frame(0,0,0,[utc,0])
            assert not meta["reused"] and len(delta)>rt.MAP and meta["weather"]==25
        for _ in range(24):
            meta, _ = frame(0,0,0,[utc,0])
        assert meta["reused"]
        for x,y,mask in [(510,500,25), (620,500,25), (210,130,50), (690,280,50),
                         (320,130,28), (644,270,28), (1080,28,25)]:
            assert frame(x,y,1,[utc,0])[0]["weather"] == mask
            frame(x,y,0,[utc,0])
        assert frame(0,0,0,[utc,1])[0]["failed"] == 1
        assert len(frame(0,0,0,[utc+16,0])[1]) > rt.MAP
        # Switch away with all six products cached. The static sky should
        # stop requests, survive minute changes and keep precise Inspect IDs.
        assert not frame(358,30,1,[utc+16,0])[0]["weather"]
        for _ in range(40):
            meta, _ = frame(358,30,0,[utc+16,0])
        assert meta["reused"] and frame(0,0,0,[utc+17,1])[0]["reused"]
        for x,y,region in [(1060,90,"Plane model"), (870,503,"Flip tilt"),
                           (1060,90,"Star chart"), (963,30,"Search results"),
                           (963,30,"Star chart")]:
            meta, _ = frame(x,y,1,[utc+17,0])
            assert not meta["weather"] and not meta["reused"]
            assert any(r["id"] == region and r["file"].endswith("sky.c") for r in meta["regions"])
            frame(x,y,0,[utc+17,0])
        sky = rt.Worker(program, worker)
        stack.callback(sky.close)
        assert sky.restored
        resumed, tiles = sky.frame(rt.frame_input(.05, (0,0,0), False, False, controls)+[utc+17,0])
        assert tiles[:rt.MAP] == rt.FULL and not resumed["weather"]
        assert any(r["id"] == "Star chart" for r in resumed["regions"])
        def tap(x, y):
            frame(x,y,1,[utc+17,0])
            return frame(x,y,0,[utc+17,0])[0]

        editor = tap(410,500)
        assert {"Location globe", "City 1", "City 5", "Weather aim"} <= regions(editor)
        assert not {"Apply", "US ZIP", "7"} & regions(editor)
        frame(481,304,1,[utc+17,0])
        assert "Apply" not in regions(frame(*studio.CANCEL,[utc+17,0])[0])
        assert "Apply" not in regions(tap(375,90))  # Inside the touch region but outside the disc.
        aimed = tap(481,304)
        assert "Apply" in regions(aimed) and not aimed["weather"] and not aimed["place_prompt"]
        frame(550,242,1,[utc+17,0])
        _, dragged = frame(580,255,1,[utc+17,0])
        assert len(dragged)>rt.MAP
        before = coordinates()
        frame(0,0,0,[utc+17,0])
        assert coordinates()==before  # No second pick on release.
        # Reload mid-spin. The new process should draw the same next frame.
        spinning = rt.Worker(program, worker)
        stack.callback(spinning.close)
        assert spinning.restored
        resumed, tiles = spinning.frame(rt.frame_input(.05, studio.IDLE, False, False, controls)+[utc+17,0])
        assert not frame(0,0,0,[utc+17,0])[0]["reused"] and coordinates()!=before
        assert "Location globe" in regions(resumed) and tiles==screen.full()
        stopped = coordinates()
        tap(535,255)
        assert frame(0,0,0,[utc+17,0])[0]["reused"] and coordinates()==stopped
        local = tap(805,154)
        assert {"Nearby map", "US ZIP", "Air", "Heli", "Towns", "Rail", "Bus"} <= regions(local)
        assert not {"City 1", "7"} & regions(local)
        assert "7" in regions(tap(280,175)) and "Done" in regions(tap(280,236))
        assert "Nearby map" in regions(tap(1100,350))
        pad = tap(869,430)
        assert {"7", "Back"} <= regions(pad) and not {"+/-", ".", "Apply"} & regions(pad)
        for _ in range(5):
            assert "Show ZIP" not in regions(tap(898,350))  # 00000
        tap(1100,195)  # Clear
        for x,y in ((898,350),(898,270),(795,270),(898,350),(898,117)):  # 02108
            pad = tap(x,y)
        assert "Show ZIP" in regions(pad) and not pad["place_prompt"]
        saved = rt.Worker(program, worker)
        stack.callback(saved.close)
        assert saved.restored
        resumed, _ = saved.frame(rt.frame_input(.05, studio.IDLE, False, False, controls)+[utc+17,0])
        assert "Show ZIP" in regions(resumed)
        assert "Place 5" in regions(tap(1080,430))
        assert "Local horizon" in regions(tap(1080,430))
        assert "Clear site" in regions(tap(410,500))
        assert "Local horizon" not in regions(tap(125,432))
        assert "Apply" not in regions(tap(410,500))
        ticket = tap(180,376)["place_prompt"]
        assert ticket and frame(0,0,0,[utc+17,0])[0]["place_prompt"] == ticket
        assert not frame(0,0,0,[utc+17,0,[ticket]])[0]["place_prompt"]
        new_ticket = tap(180,376)["place_prompt"]
        assert new_ticket > ticket
        stale = frame(0,0,0,[utc+17,0,[ticket,0,0]])[0]
        assert stale["place_prompt"] == new_ticket and "Apply" not in regions(stale)
        filled = frame(0,0,0,[utc+17,0,[new_ticket,38.1,-85]])[0]
        assert not filled["place_prompt"] and "Apply" in regions(filled)
        controls.update(paused=1, speed=4)
        local = tap(1100,410)
        assert {"Local horizon", "Catalog"} <= regions(local) and not local["weather"]
        assert frame(0,0,0,[utc+17,0])[0]["reused"]
        # Keep the horizon current under a resting finger, including on replay.
        assert not frame(740,279,1,[utc+17,0])[0]["reused"]
        assert frame(740,279,1,[utc+17,0])[0]["reused"]
        meta, delta = frame(740,279,1,[utc+18,0])
        assert not meta["reused"] and len(delta)>rt.MAP and not meta["weather"]
        assert frame(740,279,1,[utc+18,0])[0]["reused"]
        assert not frame(*studio.CANCEL,[utc+18,0])[0]["reused"]
        assert "Local horizon" not in regions(tap(295,82))
        assert "Local horizon" in regions(tap(295,82))
        assert "Plane model" in regions(tap(1060,90))
        assert "Search results" in regions(tap(963,30))
        tap(963,30)
        assert frame(850,30,1,[utc+17,0])[0]["weather"] == 25
        frame(850,30,0,[utc+17,0])
        surface = tap(325,130)
        assert "My site" in regions(surface) and surface["weather"] == 28
        # Pin at 38.1 N, 85 W. Check the readout separately from dots on
        # the globe. Both boundary stations project within the 12 px aim
        # radius; only the first is within 250 km of this site.
        def station(name, lat, at=utc):
            return struct.pack(">4sIHHBBBB", name, at, 9000+round(lat*100), 9500, 105, 3, 255, 1)

        def readout_changed(*reports):
            packet = packets[2][:5] + b"".join(reports)
            _, data = frame(0,0,0,[utc+17,0,base64.b64encode(packet).decode("ascii")])
            mask = int.from_bytes(data[:rt.MAP], "little")
            return any(mask & (1 << (y*60+x)) for y in range(18,23) for x in range(3,19))

        near = packets[2][5:]
        expired = station(b"OLD1",38.1,utc-74)
        inside, outside = station(b"EDGE",40.34), station(b"AWAY",40.35)
        assert not readout_changed(inside, expired, near)
        assert readout_changed(inside, expired)
        assert readout_changed(outside)
        assert not readout_changed(expired, station(b"FAR1",-12))
        assert readout_changed(near)
        tap(510,500)
        tap(830,500)
        tap(1085,30)
        new = rt.Worker(program, worker)
        stack.callback(new.close)
        assert new.restored
        meta, _ = new.frame(rt.frame_input(.05, (0,0,0), False, False, controls)+[utc+16,0])
        assert meta["updated"] == [utc]*6+[0]*(len(weather.URLS)-6)
        assert meta["weather"] == 25 and "My site" in regions(meta)
        # The new NOAA flags and minute histories survive a retained touch,
        # replay and a reload with the cursor on the one-hour window.
        tap(720,30)
        assert "Location globe" in regions(tap(410,500))
        tap(1090,30)
        solar_mask = 1<<5 | 1<<weather.FLARES
        space_mask = 1<<weather.WIND | 1<<weather.IMF
        assert tap(700,505)["weather"] == solar_mask
        encoded = [base64.b64encode(p).decode("ascii") for p in scope]
        meta, _ = frame(0,0,0,[utc,0,*encoded])
        assert meta["updated"][weather.WIND:weather.SPECTRUM] == [utc]*3
        assert {"Reported flare", "Peak flux", "Latest", "Scope cursor"} <= regions(meta)
        for _ in range(36):
            meta, _ = frame(0,0,0,[utc,0])
        assert meta["reused"] and meta["weather"] == solar_mask
        frame(1000,250,1,[utc,0])
        assert frame(1000,250,1,[utc,0])[0]["reused"]
        assert not frame(1000,250,1,[utc,1<<weather.FLARES])[0]["reused"]
        frame(*studio.CANCEL,[utc,0])
        frame(870,505,1,[utc,0])
        meta, _ = frame(870,505,0,[utc,0])
        assert meta["weather"] == space_mask and {"Max speed","Min Bz","6 H"} <= regions(meta)
        frame(985,88,1,[utc,0])
        meta, _ = frame(985,88,0,[utc,0])
        restored = rt.Worker(program, worker)
        stack.callback(restored.close)
        snap, tiles = restored.frame(rt.frame_input(.05,studio.IDLE,False,False,controls)+[utc,0])
        assert restored.restored and snap["updated"]==meta["updated"] and tiles==screen.full()
        # A clock correction during reload must not stop the new worker.
        # Only the later IMF packet has to wait for the clock to catch up.
        later = scope[1][:1]+struct.pack(">I",utc+6)+scope[1][5:]
        idle = rt.frame_input(.05,studio.IDLE,False,False,controls)
        restored.frame(idle+[utc+6,0,base64.b64encode(later).decode("ascii")])
        rewound = rt.Worker(program, restored)
        stack.callback(rewound.close)
        snap, _ = rewound.frame(idle+[utc,0])
        assert snap["updated"][weather.WIND:weather.SPECTRUM] == [utc,0,utc]
        assert "Max speed" in regions(snap) and "Min Bz" not in regions(snap)
        snap, _ = rewound.frame(idle+[utc+6,0])
        assert snap["updated"][weather.IMF] == utc+6 and "Min Bz" in regions(snap)
        stale = frame(0,0,0,[utc+16,0])[0]
        assert "Scope cursor" not in regions(stale) and stale["weather"] == space_mask
        recent = (1<<weather.SPECTRUM) | (1<<5)
        assert frame(601,30,1,[utc+16,0])[0]["weather"] == recent
        frame(601,30,0,[utc+16,0])
        assert "Waterfall" not in regions(frame(0,0,0,[utc,1<<weather.SPECTRUM])[0])
        encoded = [base64.b64encode(p).decode("ascii") for p in radio]
        meta, _ = frame(0,0,0,[utc,0,encoded[0]])
        assert {"Waterfall", "Radio time", "Frequency", "Gain", "Peak"} <= regions(meta)
        assert meta["updated"][weather.SPECTRUM] == utc and "X-rays" not in regions(meta)
        # Only the last bin overlaps the valid GOES minute in our fixture.
        assert "Spectrogram" in regions(orbit_tap(710,500))
        meta = orbit_tap(1126,420)
        assert "X-rays" in regions(meta) and meta["paused"] and meta["weather"] == 1<<5
        assert orbit_tap(890,505)["weather"] == solar_mask
        assert orbit_tap(605,30)["paused"]
        assert orbit_tap(550,505)["weather"] == 1<<weather.BURST
        meta, _ = frame(0,0,0,[utc,0,encoded[1]])
        assert meta["updated"][weather.SPECTRUM:weather.LAUNCHES] == [utc,28600500]
        assert "X-rays" not in regions(meta) and "Spectrogram" in regions(meta)
        orbit_tap(795,510)
        for _ in range(35):
            meta, _ = frame(0,0,0,[utc,0])
        assert meta["reused"] and meta["paused"] and not meta["weather"]
        held = rt.Worker(program, worker)
        stack.callback(held.close)
        snap, tiles = held.frame(rt.frame_input(.05,studio.IDLE,False,False,controls)+[utc,0])
        assert held.restored and snap["updated"]==meta["updated"] and tiles==screen.full()
        assert "Waterfall" in regions(orbit_tap(635,505))
        assert orbit_tap(410,505)["weather"] == recent
        assert "Waterfall" not in regions(frame(0,0,0,[utc+61,0])[0])
        # A GP correction with fractional seconds must survive reload and a
        # cold replay. Previewing a pass leaves the regular chart unchanged.
        gp = struct.pack(">BII8d", 6, 29972280, 25544, 1798336800.25, 15.50006571,
                         .00066129, 51.6323, 67.7086, 170.2665, 189.8454, .00010363506)
        update = [29972280+12/60, 0, base64.b64encode(gp).decode("ascii")]
        meta, _ = frame(470,30,1,update)
        assert meta["updated"][6] == 29972280
        frame(470,30,0,update[:2])
        def orbit_frame(x,y):
            frame(x,y,1,update[:2])
            return frame(x,y,0,update[:2])[0]
        orbit_frame(180,110)
        assert orbit_frame(500,170)["weather"] == 1<<6
        assert "Pass 1" in regions(orbit_frame(765,505))
        preview = orbit_frame(610,187)
        assert {"Pass time", "Back to Orbit"} <= regions(preview) and preview["paused"]
        resumed = rt.Worker(program, worker)
        stack.callback(resumed.close)
        assert resumed.restored
        snap, _ = resumed.frame(rt.frame_input(.05, studio.IDLE, False, False, controls)+update[:2])
        assert "Pass time" in regions(snap) and snap["updated"][6]==29972280
        orbit_frame(588,449)
        # Scope follows the held pass but owns its cursor.
        doppler = orbit_frame(720,30)
        assert doppler["weather"] == 1<<6 and doppler["paused"]
        assert {"Doppler", "Solar activity", "Space weather", "Location", "Scope cursor",
                "Closest", "Reference MHz", "Now"} <= regions(doppler)
        assert not {"Gain", "Frequency", "Time scale"} & regions(doppler)
        assert orbit_frame(449,250)["paused"]
        assert orbit_frame(470,30)["paused"]
        assert "Pass 1" in regions(orbit_frame(760,505))
        assert "Pass time" in regions(orbit_frame(610,187))
        assert "Elevation mask" in regions(orbit_frame(545,506))
        assert "Plane model" in regions(orbit_frame(355,30))
        orbit_frame(850,30)
        assert "Clear site" in regions(tap(410,500))
        assert "My site" not in regions(tap(125,432))
        assert "Catalog" not in regions(tap(358,30))
        assert orbit_tap(145,30)["weather"] == 1<<weather.LAUNCHES
        flights, _ = mission_packets(utc)
        m = frame(0,0,0,[utc,0]+[base64.b64encode(b).decode() for b in flights])[0]
        assert {"Mission globe", "Mission list", "Plan", "Objects", "F9 replay"} <= regions(m)
        assert {"Mission brief", "Report history", "Webcasts"} <= regions(m)
        assert "Next paragraph" in regions(orbit_tap(200,120))
        assert "Previous paragraph" in regions(orbit_tap(662,440))
        assert "Next paragraph" not in regions(orbit_tap(930,190))
        assert "Mission list" in regions(orbit_tap(190,404))
        assert "Next paragraph" in regions(orbit_tap(476,440))
        assert "Mission globe" in regions(orbit_tap(738,440))
        assert frame(309,298,1,[utc,0])[0]["videos"] == [
            ["Live","https://www.youtube.com/watch?v=aBCD_67-901"],
            ["","https://x.com/i/broadcasts/test123"],
            ["","https://weibo.com/l/wblive/p/show/1022:12345"]]
        assert not frame(309,298,0,[utc,0])[0]["videos"]
        orbit_tap(918,194)  # Upcoming flight has no international designator yet.
        assert frame(309,298,1,[utc,0])[0]["videos"] == [
            ["Briefing","https://www.youtube.com/watch?v=aBCD_67-901"]]
        assert not frame(309,298,0,[utc,0])[0]["videos"]
        assert "Latest matched launch" in regions(orbit_tap(762,505))
        assert "Track in Orbit" in regions(orbit_tap(955,320))
        orbit_tap(530,505)
        for theme in range(5):
            assert orbit_tap(150+theme*45,505)["theme"] == theme
        orbit_tap(150,505)
        orbit_tap(663,446)
        for _ in range(28):
            assert not frame(0,0,0,[utc,0])[0]["reused"]
        controls["paused"] = 1
        assert frame(0,0,0,[utc,0])[0]["paused"]
        assert frame(0,0,0,[utc,0])[0]["reused"]
        controls["paused"] = 0
        assert not frame(0,0,0,[utc,0])[0]["reused"]
        orbit_tap(525,443)
        assert "Location globe" in regions(orbit_tap(410,505))
        orbit_tap(145,30)
        assert "Plan time" in regions(orbit_tap(642,505))
        frame(445,420,1,[utc,0])
        frame(752,420,1,[utc,0])
        assert frame(752,420,1,[utc,0])[0]["reused"]
        frame(752,420,0,[utc,0])
        orbit_tap(529,505)
        orbit_tap(918,132)
        obj = orbit_tap(766,505)
        assert "Track in Orbit" in regions(obj) and obj["weather"] == (1<<20 | 1<<22)
        assert orbit_tap(941,432)["weather"] == 1<<weather.FLEET
        assert "Ground track" in regions(orbit_tap(470,30))
        assert "Reference MHz" in regions(orbit_tap(725,30))
        orbit_tap(140,30)
        replay = orbit_tap(880,505)
        assert replay["weather"] == 1<<weather.BOOSTER and replay["controls"] & 8
        assert replay["speed"] == 2 and not replay["paused"]
        controls.update(paused=1,speed=4)
        for _ in range(30):
            frozen = frame(0,0,0,[utc,0])[0]
        assert frozen["reused"] and frozen["paused"] and frozen["speed"] == 4
        assert not orbit_tap(470,30)["paused"]
        assert orbit_tap(140,30)["paused"]
        controls["paused"] = 0
        assert not frame(0,0,0,[utc,0])[0]["reused"]
        orbit_tap(1100,30)
        for _ in range(25):
            m = frame(778,300,1,[utc,0])[0]
        assert m["reused"] and "Flight time" in regions(m)
        frame(778,300,0,[utc,0])
        assert "Previous burn" in regions(orbit_tap(260,435))
        assert "Next burn" in regions(orbit_tap(120,435))
        orbit_tap(970,30)
        booster = rt.Worker(program, worker)
        stack.callback(booster.close)
        snap, tiles = booster.frame(rt.frame_input(.05,studio.IDLE,False,False,controls)+[utc,0])
        assert booster.restored and "Flight time" in regions(snap) and tiles==screen.full()
        assert snap["paused"] == controls["paused"] and snap["speed"] == controls["speed"]
        assert orbit_tap(251,30)["weather"] == 1<<weather.DSN
        assert "Antenna" in regions(orbit_tap(430,442))
        controls["paused"] = 1
        for _ in range(30):
            frozen = frame(0,0,0,[utc,0])[0]
        assert frozen["paused"] and frozen["reused"] and frozen["weather"] == 1<<weather.DSN
        assert not orbit_tap(470,30)["paused"]
        assert orbit_tap(1090,30)["paused"]
        assert orbit_tap(251,30)["paused"]
        controls["paused"] = 0
        assert not frame(0,0,0,[utc,0])[0]["reused"]
        assert orbit_tap(470,30)["paused"]
        assert not orbit_tap(251,30)["paused"]
        frame(510,225,1,[utc,0])
        frame(641,225,1,[utc,0])
        frame(641,225,0,[utc,0])
        for x in (660,783,536):
            assert "Reset angle" in regions(orbit_tap(x,505))
        assert "Recenter" in regions(orbit_tap(532,442))
        assert "Antenna" in regions(orbit_tap(430,442))
        orbit_tap(890,505)
        for _ in range(25):
            m = frame(0,0,0,[utc,0])[0]
        assert m["reused"]
        assert not frame(0,0,0,[utc+1/60,0])[0]["reused"]
        assert "Antenna" in regions(frame(0,0,0,[utc+45/60,0])[0])
        assert "Antenna" not in regions(frame(0,0,0,[utc+46/60,0])[0])
    # A cold replay compiles both catalogs, then draws the entire trace.
    # Budget for the 45 s compiler deadline and the measured cost of drawing
    # this sequence under the same sanitizer. Worker timeouts still apply.
    duration = time.monotonic() - started
    assert "PASS: Observatory" in run("test", "--replay", trace, timeout=45 + max(20, 2*duration))
    assert [values[-1] for values, _ in rt.replay(trace) if isinstance(values[-1], list)] == [
        [ticket], [ticket,0,0], [new_ticket,38.1,-85]]
    malformed = root / "invalid-site.jsonl"
    values = rt.frame_input(.05, studio.IDLE, False, False, rt.DEFAULTS) + [utc, 0, [1, 91, 0]]
    malformed.write_text(json.dumps([values, 0]) + "\n")
    try:
        list(rt.replay(malformed))
        raise AssertionError("Accepted invalid coordinates in recording")
    except ValueError as error:
        assert "frame 1" in str(error)
    print("PASS: NOAA, GP, solar FITS, Signal, Scope, Launch, DSN, pass preview, sky, maps, places, reload and replay")


def reload_saves(root, app):
    """Exercise the interval between dependency discovery and showing a new scene."""
    source = app.read_text()
    header = app.parent / "parts/title.h"
    header.parent.mkdir()
    frame = rt.frame_input(.05, studio.IDLE, False, False, rt.DEFAULTS)
    with ExitStack() as stack:
        stack.callback(app.write_text, source)
        builds = studio.Builds(app, root / "scene", stack)
        assert builds.draw(frame)

        def compile_save():
            if not builds.due:
                builds.watch(builds.check + 1)
            assert builds.due
            builds.watch(builds.due + 1)
            builds.future.result(timeout=rt.COMPILER_TIMEOUT)

        header.write_text('#define TITLE "First"\n')
        app.write_text('#include "parts/title.h"\n' + source.replace('"Meter"', 'TITLE'))
        compile_save()
        # The old watch list has never seen this new include. Its timestamp
        # is deliberately older than the object file.
        header.write_text('#define TITLE "Latest"\n')
        os.utime(header, (1, 1))
        assert builds.draw(frame) and builds.number == 1 and builds.due and header in builds.dependencies
        compile_save()
        assert builds.draw(frame) and builds.number == 2 and builds.worker.app["name"] == "Latest"
        # A save can also arrive after the compiler finishes while the new
        # process is drawing its first frame. Keep serving the old worker.
        previous, draw = builds.worker, rt.Worker.frame
        def save_again(worker, values):
            if worker is not previous:
                header.write_text('#define TITLE "Final"\n')
            return draw(worker, values)
        header.write_text('#define TITLE "Transient"\n')
        compile_save()
        with patch.object(rt.Worker, "frame", save_again):
            assert builds.draw(frame) and builds.worker is previous and builds.due
        compile_save()
        assert builds.draw(frame) and builds.number == 3 and builds.worker.app["name"] == "Final"
        app.write_text(source)
        compile_save()
        assert builds.draw(frame) and header not in builds.dependencies
        header.unlink()
        builds.watch(builds.check + 1)
        assert not builds.due and not builds.future
        for outage in ("healthy", "before press", "during press"):
            preview = studio.Preview()
            controls = rt.DEFAULTS.copy()

            def touch(event):
                preview.control(event, "tab")
                sample = preview.input(controls, studio.IDLE)
                pair = builds.draw(rt.frame_input(.05, sample, False, True, controls))
                if pair:
                    controls.update({k: pair[0][k] for k in rt.KEYS})
                    return controls["theme"]

            def stop():
                builds.worker.process.terminate()
                builds.worker.process.wait(timeout=2)
                assert not builds.draw(frame) and builds.stalled

            if outage == "before press":
                stop()
            touch({"touch": [20, 20, 1]})
            if outage == "during press":
                builds.worker.process.terminate()
                builds.worker.process.wait(timeout=2)
            touch({"move": [133, 460, 1]})
            assert builds.stalled == (outage != "healthy")
            for _ in range(2):
                number = builds.number
                app.touch()
                compile_save()
                assert touch({"hold": 1}) == 0 and builds.number == number+1 and builds.worker.restored
            assert touch({"touch": [133, 460, 0]}) == 0
            assert touch({"touch": [133, 460, 1]}) == 1
            assert touch({"touch": [133, 460, 0]}) == 1
        print("PASS: held contacts across healthy reloads and outages before or during a press")
        moved = app.parent.rename(root / "moved")
        try:
            builds.watch(builds.check + 1)
            assert builds.due and builds.draw(frame)
        finally:
            moved.rename(app.parent)
    print("PASS: superseded builds skipped, removed includes forgotten and directory replacement tolerated")


def stop_session(proc, reader, failed):
    # Only the process group created below belongs to this test. A compiler
    # or worker can keep the output pipe open after the launcher exits.
    try:
        if not failed:
            proc.send_signal(signal.SIGINT)
            proc.wait(timeout=10)
    finally:
        if failed or proc.returncode is None:
            with suppress(ProcessLookupError):
                os.killpg(proc.pid, signal.SIGKILL)
            proc.wait(timeout=5)
        reader.join(timeout=5)
        if reader.is_alive():
            raise AssertionError("Studio output pipe remained open after shutdown")
        proc.stdout.close()


def session(app, trace):
    source = app.read_text()
    start = time.monotonic()
    proc = subprocess.Popen([*FCM, "dev", "--no-open", "--offline", "--app", app, "--record", trace],
                            env=dict(ENV, FCM_STUDIO_TRACE="1"), stdout=subprocess.PIPE, text=True,
                            start_new_session=True)
    lines = []
    started = threading.Event()

    def capture():
        for line in proc.stdout:
            lines.append(line)
            if len(lines) == 2:
                started.set()
        started.set()

    reader = threading.Thread(target=capture, daemon=True)
    reader.start()
    http = None
    try:
        # A live build preprocesses, compiles and links. Allow the compiler
        # its own deadline; retain startup diagnostics on early exit or hangs.
        if not started.wait(rt.COMPILER_TIMEOUT + 5) or len(lines) < 2 or "Studio" not in lines[0]:
            raise AssertionError(f"Studio readiness after {time.monotonic()-start:.3f}s: "
                                 f"pid={proc.pid} status={proc.poll()} stdout={lines!r}")
        print(f"Studio ready in {time.monotonic()-start:.3f}s: {lines[0].strip()}", flush=True)
        url = urlsplit(lines[1].strip())
        assert url.hostname == "127.0.0.1" and url.port
        http = HTTPConnection(url.hostname, url.port, timeout=5)
        headers = {"X-FCM": "studio"}

        def send(data, status=204, request_headers=headers):
            http.request("POST", "/control", json.dumps(data), request_headers)
            response = http.getresponse()
            assert response.status == status
            response.read()

        seq = build = 0

        def until(matches):
            nonlocal seq, build
            deadline = time.monotonic() + 12
            frame = None
            while time.monotonic() < deadline:
                http.request("GET", f"/frame/{seq}", headers=headers)
                response = http.getresponse()
                data = response.read()
                if response.status == 204:
                    time.sleep(.01)
                    continue
                assert response.status == 200
                line, tile_data = data.split(b"\n", 1)
                frame = json.loads(line)
                assert frame["seq"] > seq and not frame["usb"] and not frame["overflow"]
                assert len(tile_data) == 203 + 800*bin(int.from_bytes(tile_data[:203], "little")).count("1")
                if build != frame["build"]:
                    # Polling can skip the first tick of a new build. Inspect
                    # the delivered union, not just the last C draw's stats.
                    assert tile_data[:rt.MAP] == rt.FULL
                seq, build = frame["seq"], frame["build"]
                if holding:
                    send({"hold": 1})
                if matches(frame):
                    return frame
            raise AssertionError(frame)

        holding = False
        http.request("GET", "/")
        assert b"FCMCPUx Studio" in http.getresponse().read()
        send({"theme": 2}, 400, {})
        send({"scale": 999}, 400)
        send({"touch": [1200, 0, 1]}, 400)
        first = until(lambda f: f["recording"] and f["name"] == "Meter")
        assert first["offline"] and first["cpu"] == first["ram"] == -1 and not first["updated"]
        send({"speed": 4, "scale": .9, "inspect": 1})
        until(lambda f: f["inspect"] and f["speed"] == 4)
        send({"touch": [133, 460, 1]})
        send({"touch": [133, 460, 0]})
        selected = until(lambda f: f["selected"])
        assert selected["theme"] == 0 and "fcm_button" in selected["source"]
        assert selected["regions"][selected["selected"]-1]["id"] == "Theme"
        send({"inspect": 0})
        holding = True
        send({"touch": [133, 460, 1]})
        until(lambda f: f["theme"] == 1)
        send({"paused": 1})
        until(lambda f: f["bytes"] == 203)
        app.write_text(source + "\n#error Intentional compile error\n")
        failure = until(lambda f: "Intentional compile error" in f["error"])
        assert failure["build"] == 1
        app.write_text(source.replace("MY FIRST INSTRUMENT", "UPDATED"))
        repaired = until(lambda f: f["build"] == 2)
        assert not repaired["error"] and not repaired["recording"] and repaired["paused"]
        assert repaired["theme"] == 1, repaired
        holding = False
        send({"touch": [133, 460, 0]})
        send({"touch": [133, 460, 1]})
        send({"touch": [133, 460, 0]})
        until(lambda f: f["theme"] == 2)
        app.write_text(source.replace('"Meter", 1', '"Meter", 2'))
        until(lambda f: f["build"] == 3)
        descriptor = app.with_name("fcm.json")
        descriptor.write_text('{"schema":1,"services":["typo"]}')
        assert until(lambda f: "fcm.json" in f["error"])["build"] == 3
        helper = app.with_name("Extra view.c")
        helper.write_text('#include "fcmcpux_app.h"\nvoid extra(FcmStage *s) {\n'
                          '    fcm_region(s,"Example",24,12,50,40);\n}\n')
        app.write_text(source.replace("static void draw", "void extra(FcmStage *);\nstatic void draw")
                       .replace("FcmCanvas *c", "extra(stage);\n    FcmCanvas *c"))
        descriptor.write_text(json.dumps(dict(schema=1, sources=[helper.name], services=[])))
        until(lambda f: f["build"] == 4 and not f["error"])
        send({"inspect": 1})
        until(lambda f: f["inspect"])
        send({"touch": [30, 20, 1]})
        send({"touch": [30, 20, 0]})
        assert "Example" in until(lambda f: f["selected"])["source"]
        helper.write_text(helper.read_text().replace("Example", "Changed"))
        until(lambda f: f["build"] == 5 and any(r["id"] == "Changed" for r in f["regions"]))
        header = app.with_name("label.inc")
        header.write_text('#define LABEL "From header"\n')
        helper.write_text('#include "label.inc"\n' + helper.read_text().replace('"Changed"', "LABEL"))
        until(lambda f: any(r["id"] == "From header" for r in f["regions"]))
        header.write_text('#define LABEL "Changed include"\n')
        until(lambda f: any(r["id"] == "Changed include" for r in f["regions"]))
        nested = app.parent / "User's parts #1 $test" / "title.h"
        nested.parent.mkdir()
        header.write_text(f'#include "{nested.relative_to(app.parent)}"\n')
        until(lambda f: "title.h" in f["error"])
        nested.write_text('#error new nested header\n')
        until(lambda f: "new nested header" in f["error"])
        nested.write_text('#define LABEL "Nested"\n')
        until(lambda f: any(r["id"] == "Nested" for r in f["regions"]))
        nested.write_text('#define LABEL "Replacement"\n')
        until(lambda f: any(r["id"] == "Replacement" for r in f["regions"]))
        nested.unlink()
        until(lambda f: "title.h" in f["error"])
        nested.write_text('#define LABEL "Restored"\n')
        until(lambda f: not f["error"] and any(r["id"] == "Restored" for r in f["regions"]))
        descriptor.write_text(json.dumps(dict(schema=1, services=[])))
    finally:
        if http:
            http.close()
        try:
            stop_session(proc, reader, sys.exc_info()[0] is not None)
        finally:
            app.write_text(source)
    output = "".join(lines)
    assert proc.returncode == 0 and "state preserved" in output and "state reset" in output, output


if not __debug__:
    sys.exit("Studio tests require Python assertions")
if len(sys.argv) == 3 and sys.argv[1] == "--weather-java":
    weather_packets(sys.argv[2])
    sys.exit(0)
if len(sys.argv) != 1:
    sys.exit("Usage: tests/studio.py [--weather-java PATH_TO_ANDROID_JSON_JAR]")
preview_input()
browser_http()
place_controls()
device_link()
with tempfile.TemporaryDirectory(prefix="Studio test ") as tmp:
    weather_session(Path(tmp))
    folder = Path(tmp) / "My meter"
    run("new", folder)
    run("new", folder, fails=True)
    assert "required" in run("deploy", fails=True)
    path, recording = folder / "app.c", folder / "touch.jsonl"
    for flags, mode, scene in [
            ([], "observatory-2x", rt.DEFAULT_APP),
            (["--app", str(rt.SCENE)], "observatory-2x", rt.DEFAULT_APP),
            (["--render-scale", "1"], "observatory", rt.DEFAULT_APP),
            (["--render-scale", "2"], "observatory-2x", rt.DEFAULT_APP),
            (["--cpu-only"], "observatory-2x-cpu", rt.DEFAULT_APP),
            (["--app", str(folder)], "observatory", path.resolve())]:
        with patch.object(sys, "argv", ["fcm", "build", *flags]), patch.object(subprocess, "run") as build:
            studio.main()
            build.assert_called_once_with([sys.executable, "-B", "apk.py", mode, scene],
                                          check=True, cwd=rt.ANDROID)
    assert project.load(path) == project.Project((), (), True)
    assert "PASS: Meter" in run("test", "--app", folder)
    for bad in (["../other.c"], ["app.c"], ["x.c", "x.c"], ["bad.h"], "x.c"):
        (folder / "fcm.json").write_text(json.dumps(dict(schema=1, sources=bad)))
        assert "fcm.json" in run("test", "--app", path, fails=True)
    project.new(folder)
    reload_saves(Path(tmp), path)
    session(path, recording)
    assert "PASS: Meter" in run("test", "--app", path, "--replay", recording)
    first = json.loads(recording.read_text().splitlines()[0])
    first[1] ^= 1
    recording.write_text(json.dumps(first) + "\n")
    assert "Frame 1 differs" in run("test", "--app", path, "--replay", recording, fails=True)
    print("PASS: Studio projects, optional services, multi-file reload and inspection, state migration and replay")
