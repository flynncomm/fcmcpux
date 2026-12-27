"""End-to-end Studio regression. Localhost only; no browser, adb or Android tools."""
from http.client import HTTPConnection
from contextlib import ExitStack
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
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/studio"))
import studio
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
    print("PASS: Studio default port, explicit port and idle connection timeout")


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


def weather_packets(java_jar=None):
    """Build all NOAA and orbital products locally, including gaps and bad records."""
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
    assert len(weather.URLS) == len(packets) == len(weather.PERIOD) == 18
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
        assert weather.orbital_data(6, path, True) == (None, True)
        attempt, snapshot = path / "25544.attempt", path / "25544.json"
        now = utc*60+60
        with patch.object(weather.time, "time", return_value=now) as clock:
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), False)
            # Align filesystem timestamps with the test clock on every host.
            os.utime(attempt, (now, now))
            os.utime(snapshot, (now+1, now+1))
            clock.return_value = now+weather.REFRESH-1
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), False)
            assert weather.orbital_data(6, path, True) == ((utc, packets[6]), False)
        fetch.assert_called_once_with(6)
        # A failed refresh returns the validated snapshot even after a restart.
        fetch.return_value = b"[]"
        now += weather.REFRESH
        with patch.object(weather.time, "time", return_value=now), patch("builtins.print"):
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), True)
            os.utime(attempt, (now, now))
            assert weather.orbital_data(6, path, False) == ((utc, packets[6]), True)
            assert weather.orbital_data(6, path, True) == ((utc, packets[6]), False)
        assert fetch.call_count == 2
    for kind, bad in enumerate(invalid):
        try:
            weather.decode(kind, bad.encode(), utc)
        except ValueError:
            continue
        raise AssertionError(f"Accepted invalid weather product {kind}")
    if java_jar:
        check_android(java_jar, feeds, invalid, packets, utc)
    return utc, packets[:6], packets[weather.WIND:]


def check_android(jar, feeds, invalid, packets, utc):
    """Run the native Android adapter's Java parser on the same offline samples."""
    sdk = Path(os.environ["ANDROID_HOME"]) / "platforms/android-35/android.jar"
    java = Path(os.environ["JAVA_HOME"]) / "bin"
    with tempfile.TemporaryDirectory(prefix="Weather test ") as folder:
        work = Path(folder)
        (work / "places.json").write_text(place_fixture())
        for kind, text in enumerate(feeds):
            (work / f"{kind}.txt").write_text(text)
            (work / f"{kind}.bad").write_text(invalid[kind])
            (work / f"{kind}.bin").write_bytes(packets[kind])
        subprocess.run([java / "javac", "--release", "8", "-cp", os.pathsep.join((jar, str(sdk))),
                        "-d", work, ROOT / "examples/observatory/android/WeatherFeeds.java",
                        ROOT / "examples/observatory/android/Places.java",
                        ROOT / "examples/observatory/android/Contacts.java",
                        ROOT / "examples/observatory/android/FrameClock.java",
                        ROOT / "tests/WeatherTest.java"], check=True)
        subprocess.run([java / "java", "-cp", os.pathsep.join((jar, folder)),
                         "com.flynncomm.fcmcpux.observatory.WeatherTest", work, str(utc)], check=True)


def weather_session(root):
    utc, packets, scope = weather_packets()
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
    with patch.object(weather, "fetch", side_effect=AssertionError("unexpected network call")) as fetch:
        offline = weather.Client(offline=True)
        with patch.object(weather.time, "time", return_value=utc*60):
            assert offline.inputs(0) == [utc, 0]  # Sky has a clock before Weather opens.
        assert offline.inputs(25)[1:] == [25]
        assert offline.inputs(7 << weather.WIND)[1:] == [25 | (7 << weather.WIND)]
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

        # Orbit: throw across the globe, catch it and open the stationary
        # crosshair. The tap that arrests rotation must not pick another site.
        initial = frame(0,0,0,[utc,0])[0]
        assert initial["weather"] == 1<<6 and "Downlink" not in regions(initial)
        assert {"Ground track", "Globe", "Passes", "Details", "Location"} <= regions(initial)
        assert frame(0,0,0,[utc,0])[0]["reused"]
        assert not frame(0,0,0,[utc+1/60,0])[0]["reused"]
        assert "LANDSAT 8" in regions(orbit_tap(200,115))
        assert orbit_tap(730,150)["weather"] == 1<<7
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
        assert meta["updated"][weather.WIND:] == [utc]*3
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
        assert snap["updated"][weather.WIND:] == [utc,0,utc]
        assert "Max speed" in regions(snap) and "Min Bz" not in regions(snap)
        snap, _ = rewound.frame(idle+[utc+6,0])
        assert snap["updated"][weather.IMF] == utc+6 and "Min Bz" in regions(snap)
        stale = frame(0,0,0,[utc+16,0])[0]
        assert "Scope cursor" not in regions(stale) and stale["weather"] == space_mask
        assert not frame(601,30,1,[utc+16,0])[0]["weather"]
        frame(601,30,0,[utc+16,0])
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
    print("PASS: nine NOAA feeds, nine GP products, Scope, pass preview, local sky, maps, city and ZIP lookup, reload and replay")


def session(app, trace):
    source = app.read_text()
    proc = subprocess.Popen([*FCM, "dev", "--no-open", "--offline", "--app", app, "--record", trace],
                            env=ENV, stdout=subprocess.PIPE, text=True)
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
        assert started.wait(20) and len(lines) >= 2 and "Studio" in lines[0], lines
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
        descriptor.write_text(json.dumps(dict(schema=1, services=[])))
    finally:
        if http:
            http.close()
        try:
            proc.send_signal(signal.SIGINT)
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)
            raise
        finally:
            app.write_text(source)
            reader.join(timeout=5)
            proc.stdout.close()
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
    assert project.load(path) == project.Project((), (), True)
    assert "PASS: Meter" in run("test", "--app", folder)
    for bad in (["../other.c"], ["app.c"], ["x.c", "x.c"], ["bad.h"], "x.c"):
        (folder / "fcm.json").write_text(json.dumps(dict(schema=1, sources=bad)))
        assert "fcm.json" in run("test", "--app", path, fails=True)
    project.new(folder)
    session(path, recording)
    assert "PASS: Meter" in run("test", "--app", path, "--replay", recording)
    first = json.loads(recording.read_text().splitlines()[0])
    first[1] ^= 1
    recording.write_text(json.dumps(first) + "\n")
    assert "Frame 1 differs" in run("test", "--app", path, "--replay", recording, fails=True)
    print("PASS: Studio projects, optional services, multi-file reload and inspection, state migration and replay")
