"""End-to-end Studio regression. Localhost only; no browser, adb or Android tools."""
from http.client import HTTPConnection
from contextlib import ExitStack, suppress
import json
import os
from pathlib import Path
import plistlib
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
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/studio"))
import studio
import runtime as rt
import project
import studio_android
import targets

FCM = [sys.executable, "-B", ROOT / "fcm"]
ENV = dict(os.environ, ADB="/no/implicit/device")


def project_adapter(folder):
    """Only an explicit opt-in can load project code into the supervisor."""
    app = folder / "app.c"
    descriptor = folder / "fcm.json"
    module = folder / "studio_adapter.py"
    module.write_text('raise RuntimeError("unexpected adapter import")\n')
    assert "PASS: Meter" in run("test", "--app", folder)
    descriptor.write_text('{"schema":1,"studio_adapter":1}')
    assert "must be boolean" in run("test", "--app", folder, fails=True)
    descriptor.write_text('{"schema":1,"studio_adapter":true}')
    assert "project-specific Android host" in run("build", "--app", app, fails=True)
    assert "unexpected adapter import" in run("test", "--app", app, fails=True)
    module.write_text("import runtime, studio\n"
                      "class Worker(runtime.Worker):\n"
                      "    adapter = True\n"
                      "    def frame(self, values):\n"
                      "        meta, data = self.exchange([*values, 23])\n"
                      "        assert meta['sample'] == 24\n"
                      "        return meta, data\n"
                      "class Preview(studio.Preview):\n"
                      "    worker = Worker\n")
    (folder / "sample.h").write_text("struct FcmServices { int sample; };\n")
    (folder / "studio_adapter.h").write_text('''#include "sample.h"
static FcmServices *read_services(FILE *in, const char *line, uint8_t *scratch)
{
    static FcmServices services;
    (void)in;
    (void)scratch;
    return sscanf(line, "%d", &services.sample) == 1 ? &services : NULL;
}
static void report_services(FILE *out, const FcmServices *services)
{
    fprintf(out, "\\\"sample\\\":%d,", services->sample);
}
''')
    original = app.read_text()
    app.write_text('''#include "fcmcpux_app.h"
#include "sample.h"
static void frame(FcmStage *s, void *state, FcmServices *services)
{
    (void)s;
    (void)state;
    services->sample++;
}
const FcmApplication fcm_app = {APP_ABI, 1, sizeof(FcmStage), 1, "Sensor", frame};
''')
    assert "PASS: Sensor" in run("test", "--app", folder, "--frames", "2")
    app.write_text(original)
    project.new(folder)
    print("PASS: adapter opt-in, opaque service input, callback and metadata, Android host isolation")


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
    with patch.object(studio.subprocess, "run") as start:
        cmd = ["adb", "-s", "fixture"]
        start.return_value = SimpleNamespace(returncode=0, stdout="Error: activity not found\n")
        try:
            studio.launch(cmd, False)
            raise AssertionError("Reported a successful deployment without an activity")
        except RuntimeError as error:
            assert "activity not found" in str(error)
        start.return_value = SimpleNamespace(returncode=0, stdout="Status: ok\nComplete\n")
        studio.launch(cmd, False)
        assert start.call_args.args[0][:7] == [*cmd, "shell", "am", "start", "-W"]
        studio.launch(cmd, True)
        assert "-W" not in start.call_args.args[0]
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


def run(*args, fails=False, timeout=20, env=ENV):
    result = subprocess.run([*FCM, *args], env=env, capture_output=True, text=True, timeout=timeout)
    assert bool(result.returncode) == fails, result
    return result.stderr if fails else result.stdout


def regression_cases(root):
    folder = root / "Validation"
    run("new", folder, "--id", "org.example.check")
    app, desc = folder / "app.c", folder / "fcm.json"
    source = app.read_text()
    test = ("test", "--app", folder)
    script = folder / "step.json"
    scenario = (*test, "--scenario", script)
    script.write_text('[{"expect":{"paused":true,"paused":false}}]')
    assert "duplicate field 'paused'" in run(*scenario, fails=True)
    script.write_text('[{"tap":"Run / Hold"}]')
    app.write_text(source.replace('fcm_profile(stage,"Background");',
                                  'fcm_region(stage,"Cover",0,0,1200,540);'))
    assert "got 'Cover'" in run(*scenario, fails=True)
    app.write_text(source.replace("float dt =", "stage->scale=.9f; stage->speed=.01f; float dt ="))
    script.write_text('[{"frames":2,"expect":{"scale":0.9,"speed":0.01}}]')
    trace = folder / "decimal.jsonl"
    assert "3 frames" in run(*scenario, "--record", trace)
    assert "3 frames" in run(*test, "--replay", trace)
    script.write_text('[{"expect":{"scale":0.90000004}}]')
    assert "expected scale" in run(*scenario, fails=True)
    item = json.loads(trace.read_text().splitlines()[0])
    for key, value in (("theme", False), ("speed", 0), ("state", {"large": 1 << 63})):
        bad = [*item[:2], dict(item[2], **{key: value})]
        trace.write_text(json.dumps(bad) + "\n")
        assert "Invalid recorded controls at frame 1" in run(*test, "--replay", trace, fails=True)

    settings = json.loads(desc.read_bytes())
    settings["application"].update(fps=24, persist=True, icon="mark.png")
    desc.write_text(json.dumps(settings))
    app.write_text(source.replace("float dt =", """
#if FCM_FPS != 24 || FCM_PERSIST != 1 || FCM_ADAPTIVE != 1 || FCM_APP_USB_BUTTON != 0
#error viewport settings differ from native builds
#endif
    fcm_observe("us",lroundf(1000000*stage->elapsed));
    float dt ="""))
    script.write_text('[{"expect":{"state":{"us":0}}},{"frames":1,"expect":{"state":{"us":41667}}}]')
    assert "2 frames" in run(*scenario, "--viewport", "390x844")
    app.write_text(source)
    icon = folder / "mark.png"
    png = studio_android.icon()
    icon.write_bytes(png[:33] + png[-12:])  # Valid header, end and CRCs; no pixel data.
    assert "invalid PNG" in run("doctor", "--target", "macos", "--app", app, fails=True)
    icon.write_bytes(png)
    assert targets.icon(app, project.load(app).application) == png
    link = folder / "linked.png"
    os.link(script, link)
    for path in (app, desc, link, icon, trace):
        previous = path.read_bytes()
        run(*test, "--out", path, fails=True)
        assert path.read_bytes() == previous
    output = folder / "frame.png"
    run(*test, "--out", output)
    run(*test, "--viewport", "500x500", "--out", output)
    assert struct.unpack(">II", output.read_bytes()[16:24]) == (540, 540)

    db = folder / "compile_commands.json"
    run("editor", "--app", app)
    previous = db.read_bytes()
    settings["sources"] = ["absent.c"]
    desc.write_text(json.dumps(settings))
    assert "absent.c" in run("editor", "--app", app, "--force", fails=True)
    assert db.read_bytes() == previous
    desc.write_text('{"schema":1,"application":{"id":"org.first","id":"org.last","name":"Lab"}}')
    assert "duplicate field 'id'" in run("doctor", "--app", app, fails=True)
    assert "reserved Java word" in run("new", root/"bad", "--id", "org.example.class", fails=True)
    assert not (root/"bad").exists()
    print("PASS: named press ownership, float replay, native flags and timing, icon, output and editor checks")


def worker_timeouts(root):
    program = root / "meter"
    rt.compile_app(rt.DEFAULT_APP, program)
    with patch.object(rt.Worker, "message", side_effect=socket.timeout):
        try:
            rt.Worker(program)
            raise AssertionError("Missing startup timeout")
        except RuntimeError as error:
            assert "startup timed out" in str(error)
    with ExitStack() as stack:
        worker = rt.Worker(program)
        stack.callback(worker.close)
        assert worker.socket.gettimeout() == rt.WORKER_TIMEOUT > rt.LIVE_TIMEOUT
        values = rt.frame_input(1/60, studio.IDLE, False, True, rt.DEFAULTS)
        for live, timeout in ((True, rt.WORKER_TIMEOUT), (True, rt.LIVE_TIMEOUT), (False, rt.WORKER_TIMEOUT)):
            worker.live = live
            worker.frame(values)
            assert worker.socket.gettimeout() == timeout
        with patch.object(worker, "message", side_effect=socket.timeout):
            try:
                worker.frame(values)
                raise AssertionError("Missing frame timeout")
            except RuntimeError as error:
                assert "Frame timed out" in str(error)
    print("PASS: bounded startup, headless rendering and live frame timeouts")


def standalone(root):
    folder = root / "A meter"
    run("new", folder, "--id", "org.example.meter", "--name", "Lab & Field")
    app = folder / "app.c"
    source = app.read_text()
    assert "PASS:" in run("doctor", "--app", folder)
    assert "Missing compiler" in run("doctor", "--app", folder, fails=True,
                                     env=dict(ENV, CC="/does/not/exist"))
    run("editor", "--app", folder)
    db = folder / "compile_commands.json"
    entry, = json.loads(db.read_text())
    assert Path(entry["file"]) == app.resolve()
    assert "-DFCM_APP_USB_BUTTON=1" in entry["arguments"]
    subprocess.run([*entry["arguments"], "-o", root/"editor.o"], cwd=entry["directory"], check=True)
    db.write_text("[]")
    assert "--force" in run("editor", "--app", folder, fails=True) and db.read_text() == "[]"
    run("editor", "--app", folder, "--force")
    smoke = ("test", "--app", folder, "--scenario", folder/"smoke.json")
    recording = folder/"smoke.jsonl"
    assert "PASS: Meter / 10 frames" in run(*smoke, "--record", recording)
    recorded = recording.read_bytes()
    assert "File exists" in run(*smoke, "--record", recording, fails=True)
    assert recording.read_bytes() == recorded
    assert "PASS: Meter" in run("test", "--app", folder, "--replay", recording)
    assert "omit --viewport" in run(*smoke, "--viewport", "320x730", "--record", recording, fails=True)
    assert "WIDTHxHEIGHT" in run(*smoke, "--viewport", "0x450", fails=True)
    portrait = folder/"portrait.png"
    assert "540 × 1169" in run(*smoke, "--viewport", "390x844", "--out", portrait)
    assert struct.unpack(">II", portrait.read_bytes()[16:24]) == (540, 1169)
    assert "540 × 540" in run(*smoke, "--viewport", "600x600")
    broken = folder/"step.json"
    for step, message in (({"tap": "Missing"}, "found 0"), ({"drag": [[0, 0]]}, "at least two"),
                          ({"tap": [1200, 540]}, "inside the scene"), ({"frames": False}, "nonnegative"),
                          ({"expect": {"state": {"unknown": 1}}}, "expected state.unknown=1")):
        broken.write_text(json.dumps([step]))
        try:
            rt.scenario(broken, lambda point: {"regions": [], "observations": {}}, (1200, 540))
            raise AssertionError(f"Accepted bad scenario: {step}")
        except ValueError as error:
            assert "step 1" in str(error) and message in str(error)
    assert "not allowed" in run("test", "--scenario", folder/"smoke.json", "--frames", "3", fails=True)
    assert "needs --keystore" in run("build", "--app", folder, "--target", "android", "--release", fails=True)
    assert "requires --target android" in run("build", "--app", folder, "--release", fails=True)
    assert "Supply --app" in run("deploy", "--target", "android", "-s", "unused", fails=True)
    assert "application.id" in run("new", root/"invalid", "--id", "retail/../../app", fails=True)
    assert not (root/"invalid").exists()
    desc = folder / "fcm.json"
    original = desc.read_text()
    for key, value in (("id", "com.flynncomm.fcmcpux.studio"), ("icon", "../icon.png"),
                       ("build", True), ("name", "../A"), ("persist", "yes"), ("version", "2.x"), ("fps", 0)):
        data = json.loads(original)
        data["application"][key] = value
        desc.write_text(json.dumps(data))
        try:
            project.load(app)
            raise AssertionError(f"Accepted bad setting {key}={value}")
        except ValueError as error:
            assert key in str(error)
    desc.write_text(original)
    binary = root / "test-scene"
    for sources in (["tests/scene.c", app], ["tests/scene_clock.c"]):
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Iinclude", "-Itools/studio",
                        "-DFCM_APP_USB_BUTTON=0", *sources, "tools/studio/scene.c",
                        "src/canvas.c", "src/stage.c", "-lm", "-o", binary], cwd=ROOT, check=True)
        subprocess.run([binary], check=True)
    if sys.platform == "darwin":
        assert "PASS: macos" in run("doctor", "--app", folder, "--target", "macos")
        build = ("build", "--app", folder, "--target", "macos")
        assert "PASS: native scene" in run(*build, timeout=45)
        bundle = folder / "build/macos/Lab & Field.app"
        metadata = plistlib.loads((bundle/"Contents/Info.plist").read_bytes())
        assert metadata["CFBundleIdentifier"] == "org.example.meter" and metadata["CFBundleVersion"] == "1"
        assert "PASS: native scene" in run(*build, timeout=45)
        exe = bundle / "Contents/MacOS/scene"
        previous = exe.read_bytes()
        assert os.fsencode(folder.resolve()) not in previous
        app.write_text(source.replace("float dt =", "volatile int wait=1; while(wait) {} float dt ="))
        assert "timed out" in run(*build, fails=True, timeout=45)
        assert exe.read_bytes() == previous
        app.write_text(source + "\n#error keep_previous_bundle\n")
        assert "keep_previous_bundle" in run(*build, fails=True, timeout=45)
        app.write_text(source)
        bundle.rename(root/bundle.name)
        bundle = root/bundle.name
        subprocess.run(["codesign", "--verify", "--strict", bundle], check=True)
        subprocess.run([bundle/"Contents/MacOS/scene", "--check"], check=True)

    # The tap changes paused after drawing. Comparing pixels alone misses
    # the regression when replay feeds the original paused value back in.
    press = json.loads(recorded.splitlines()[1])
    assert press[0][11] == 0 and press[2]["paused"] == 1 and press[2]["state"] == {"gain_percent": 65}
    legacy = folder / "legacy.jsonl"
    legacy.write_text("".join(json.dumps(pair)+"\n" for pair in rt.replay(recording)))
    assert "PASS: Meter" in run("test", "--app", folder, "--replay", legacy)
    legacy.write_text(legacy.read_text() + json.dumps(press) + "\n")
    assert "Invalid recorded controls at frame 11" in run("test", "--app", folder, "--replay", legacy, fails=True)
    app.write_text(source.replace("MY FIRST INSTRUMENT", "NEW INSTRUMENT"))
    assert "PASS: Meter" in run(*smoke)
    app.write_text(source.replace("lroundf(100*meter->target)", "65"))
    assert "step 4: expected state.gain_percent=5, got 65" in run(*smoke, fails=True)
    assert "expected state.gain_percent" in run("test", "--app", folder, "--replay", recording, fails=True)
    app.write_text(source.replace("fcm_observe(", 'fcm_observe("gain_percent", 0); fcm_observe('))
    assert "unique names" in run(*smoke, fails=True)
    app.write_text(source.replace("stage->paused = !stage->paused", "stage->paused = false"))
    failed = folder / "failed.jsonl"
    assert "step 2: expected paused" in run(*smoke, "--record", failed, fails=True)
    assert not failed.exists()
    assert "Frame 2 differs from the recording: expected paused=1, got 0" in run(
        "test", "--app", folder, "--replay", recording, fails=True)
    print("PASS: standalone projects, clangd, checks, scenarios, recorded outputs and legacy traces")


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
        previous = builds.worker
        app.write_text(source.replace("fcm_observe(", 'fcm_observe("gain_percent", 0); fcm_observe('))
        compile_save()
        meta, _ = builds.draw(frame)
        assert not meta["invalid_sample"] and "fcm_observe" in builds.error and builds.worker is previous
        app.write_text(source)
        compile_save()
        assert builds.draw(frame) and builds.worker.restored and not builds.error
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
        assert first["observations"] == {"gain_percent": 65}
        assert first["offline"] and first["cpu"] == first["ram"] == -1 and "updated" not in first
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
        restored = until(lambda f: not f["error"] and any(r["id"] == "Restored" for r in f["regions"]))
        # Removing a source must take effect even if a file restore backdates the descriptor.
        complete = descriptor.read_bytes()
        descriptor.write_text(json.dumps(dict(schema=1, services=[])))
        os.utime(descriptor, (1, 1))
        until(lambda f: f["error"] and f["build"] == restored["build"])
        descriptor.write_bytes(complete)
        os.utime(descriptor, (1, 1))
        until(lambda f: not f["error"] and f["build"] > restored["build"])
        descriptor.write_text('{"schema":1,"studio_adapter":true}')
        until(lambda f: "Restart Studio" in f["error"])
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
preview_input()
browser_http()
device_link()
with tempfile.TemporaryDirectory(prefix="Studio test ") as tmp:
    worker_timeouts(Path(tmp))
    standalone(Path(tmp))
    regression_cases(Path(tmp))
    folder = Path(tmp) / "My meter"
    run("new", folder)
    run("new", folder, fails=True)
    assert "required" in run("deploy", fails=True)
    path, recording = folder / "app.c", folder / "touch.jsonl"
    assert project.load(path) == project.Project((), (), True)
    project_adapter(folder)
    for bad in (["../other.c"], ["app.c"], ["x.c", "x.c"], ["bad.h"], "x.c"):
        (folder / "fcm.json").write_text(json.dumps(dict(schema=1, sources=bad)))
        assert "fcm.json" in run("test", "--app", path, fails=True)
    project.new(folder)
    reload_saves(Path(tmp), path)
    session(path, recording)
    project.new(folder)
    assert "PASS: Meter" in run("test", "--app", path, "--replay", recording)
    first = json.loads(recording.read_text().splitlines()[0])
    first[1] ^= 1
    recording.write_text(json.dumps(first) + "\n")
    assert "Frame 1 differs" in run("test", "--app", path, "--replay", recording, fails=True)
    print("PASS: Studio projects, optional services, multi-file reload and inspection, state migration and replay")
