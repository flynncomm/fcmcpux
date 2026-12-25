"""End-to-end Studio regression. Localhost only; no browser, adb or Android tools."""
from http.client import HTTPConnection
from contextlib import ExitStack
from concurrent.futures import ThreadPoolExecutor
import base64
import json
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
from unittest.mock import patch
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/studio"))
import studio
import runtime as rt
import weather

FCM = [sys.executable, "-B", ROOT / "fcm"]
ENV = dict(os.environ, ADB="/no/implicit/device")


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
        pool = stack.enter_context(ThreadPoolExecutor(max_workers=1))
        link.first = True
        image = rt.Screen()
        delta = bytes([1]) + bytes(rt.MAP-1) + b"\xab"*rt.BLOCK
        image.update(delta)
        for expected, x in ((image.full(), 1199), (delta, 1200)):
            sent = pool.submit(link.send, delta, image)
            assert wire.read(8) == struct.pack(">4sI", b"FCS1", len(expected))
            assert wire.read(len(expected)) == expected
            panel.sendall(struct.pack(">H", 32768 | x))
            panel.sendall(struct.pack(">H", 539))
            sent.result(timeout=4)
            if x == 1199:
                assert link.touch == (1199, 539, 1)
        assert link.count == 1 and link.peer is None and link.touch == studio.IDLE


def run(*args, fails=False):
    result = subprocess.run([*FCM, *args], env=ENV, capture_output=True, text=True, timeout=20)
    assert bool(result.returncode) == fails, result
    return result.stderr if fails else result.stdout


def weather_packets():
    """Build the six NOAA shapes locally, with deliberate gaps and bad records."""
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
            {"time_tag": stamp, "energy": "0.1-0.8nm", "flux": .012, "electron_contaminaton": True}]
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
    assert [weather.condition(s) for s in ("-RA BR","FZRA","VCTS","FG","")] == [1,2,3,4,0]
    oval["coordinates"][0] = oval["coordinates"][1]
    for kind, bad in ((0, json.dumps(oval)), (1, radio.replace("-178", "-180")),
                      (2, metar.splitlines()[0]), (3, "[]"), (4, feeds[4].replace('"3"', 'null')),
                      (5, "[]")):
        try:
            weather.decode(kind, bad.encode())
        except ValueError:
            continue
        raise AssertionError(f"Accepted invalid weather product {kind}")
    return utc, packets


def weather_session(root):
    utc, packets = weather_packets()
    with patch.object(weather, "fetch", side_effect=AssertionError("unexpected network call")) as fetch:
        offline = weather.Client(offline=True)
        assert not offline.inputs(0)
        assert offline.inputs(25)[1:] == [25]
        client = weather.Client()
        client.due = [float("inf")]*len(packets)
        for k, packet in enumerate(packets):
            client.finished.put((k, utc, packet))
        with patch.object(weather.time, "time", return_value=utc*60):
            update = client.inputs(25)
            assert update[:2] == [utc, 0] and list(map(base64.b64decode, update[2:])) == packets
            assert client.inputs(25) == [utc, 0]
            client.finished.put((0, 0, None))
            assert client.inputs(25) == [utc, 1] and client.last[0] == utc
            client.finished.put((0, utc-1, packets[0]))
            assert client.inputs(25) == [utc, 1]
            client.finished.put((0, utc, packets[0]))
            assert client.inputs(25) == [utc, 0, update[2]]
        fetch.assert_not_called()

    program, trace = root / "wx", root / "wx.jsonl"
    rt.compile_app(rt.DEFAULT_APP, program)
    with ExitStack() as stack:
        worker = rt.Worker(program)
        stack.callback(worker.close)
        stream = stack.enter_context(trace.open("w"))
        controls = rt.DEFAULTS.copy()

        def frame(x, y, down, extra):
            values = rt.frame_input(.05, (x,y,down), False, False, controls) + extra
            meta, data = worker.frame(values)
            controls.update({k: meta[k] for k in rt.KEYS})
            assert not meta["overflow"]
            rt.record(stream, values, meta, data)
            return meta, data

        assert frame(850,30,1,[])[0]["weather"] == 25
        assert frame(850,30,0,update)[0]["updated"] == [utc]*6
        for x,y,mask in [(510,500,25), (620,500,25), (210,130,50), (690,280,50),
                         (320,130,28), (644,270,28), (1080,28,25)]:
            assert frame(x,y,1,[utc,0])[0]["weather"] == mask
            frame(x,y,0,[utc,0])
        assert frame(0,0,0,[utc,1])[0]["failed"] == 1
        assert len(frame(0,0,0,[utc+16,0])[1]) > rt.MAP
        new = rt.Worker(program, worker)
        stack.callback(new.close)
        assert new.restored
        meta, _ = new.frame(rt.frame_input(.05, (0,0,0), False, False, controls)+[utc+16,0])
        assert meta["updated"] == [utc]*6 and meta["weather"] == 25
    assert "PASS: Observatory" in run("test", "--replay", trace)
    print("PASS: offline weather products, refresh failures, six feeds, reload and replay")


def session(app, trace):
    source = app.read_text()
    proc = subprocess.Popen([*FCM, "dev", "--no-open", "--app", app, "--record", trace],
                            env=ENV, stdout=subprocess.PIPE, text=True)
    try:
        assert "Studio" in proc.stdout.readline()
        url = urlsplit(proc.stdout.readline().strip())
        assert url.hostname == "127.0.0.1" and url.port
        http = HTTPConnection(url.hostname, url.port, timeout=5)
        headers = {"X-FCM": "studio"}

        def send(data, status=204, request_headers=headers):
            http.request("POST", "/control", json.dumps(data), request_headers)
            response = http.getresponse()
            assert response.status == status
            response.read()

        seq = 0

        def until(matches):
            nonlocal seq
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
                if seq == 0:
                    assert len(tile_data) == 1296203
                seq = frame["seq"]
                if matches(frame):
                    return frame
            raise AssertionError(frame)

        http.request("GET", "/")
        assert b"FCMCPUx Studio" in http.getresponse().read()
        send({"theme": 2}, 400, {})
        send({"scale": 999}, 400)
        send({"touch": [1200, 0, 1]}, 400)
        until(lambda f: f["recording"] and f["name"] == "Meter")
        send({"speed": 4, "scale": .9, "inspect": 1})
        until(lambda f: f["inspect"] and f["speed"] == 4)
        send({"touch": [133, 460, 1]})
        send({"touch": [133, 460, 0]})
        selected = until(lambda f: f["selected"])
        assert selected["theme"] == 0 and "fcm_button" in selected["source"]
        assert selected["regions"][selected["selected"]-1]["id"] == "Theme"
        send({"inspect": 0})
        send({"touch": [133, 460, 1]})
        send({"touch": [133, 460, 0]})
        until(lambda f: f["theme"] == 1)
        send({"paused": 1})
        until(lambda f: f["bytes"] == 203)
        app.write_text(source + "\n#error Intentional compile error\n")
        failure = until(lambda f: "Intentional compile error" in f["error"])
        assert failure["build"] == 1
        app.write_text(source.replace("MY FIRST INSTRUMENT", "UPDATED"))
        repaired = until(lambda f: f["build"] == 2)
        assert not repaired["error"] and not repaired["recording"] and repaired["paused"]
        assert repaired["theme"] == 1 and repaired["bytes"] == 1296203
        app.write_text(source.replace('"Meter", 1', '"Meter", 2'))
        until(lambda f: f["build"] == 3)
        http.close()
    finally:
        proc.send_signal(signal.SIGINT)
        output, _ = proc.communicate(timeout=10)
        app.write_text(source)
    assert proc.returncode == 0 and "state preserved" in output and "state reset" in output, output


if not __debug__:
    sys.exit("Studio tests require Python assertions")
device_link()
with tempfile.TemporaryDirectory(prefix="Studio test ") as tmp:
    weather_session(Path(tmp))
    folder = Path(tmp) / "My meter"
    run("new", folder)
    run("new", folder, fails=True)
    assert "required" in run("deploy", fails=True)
    path, recording = folder / "app.c", folder / "touch.jsonl"
    session(path, recording)
    assert "PASS: Meter" in run("test", "--app", path, "--replay", recording)
    first = json.loads(recording.read_text().splitlines()[0])
    first[1] ^= 1
    recording.write_text(json.dumps(first) + "\n")
    assert "Frame 1 differs" in run("test", "--app", path, "--replay", recording, fails=True)
    print("PASS: Studio starter, live controls, inspection, rebuild recovery, state migration and replay")
