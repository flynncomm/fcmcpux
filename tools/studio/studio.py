"""FCMCPUx Studio: edit a C scene, preview it locally and optionally on USB."""
import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager, ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser

import runtime as rt
import weather

PACKAGE = "com.flynncomm.fcmcpux.observatory"
PORT = 47683
IDLE = (0, 0, 0)
FAILURES = (OSError, ValueError, RuntimeError, subprocess.SubprocessError)


def adb(args):
    tool = os.environ.get("ADB") or shutil.which("adb")
    if not tool and os.environ.get("ANDROID_HOME"):
        tool = Path(os.environ["ANDROID_HOME"]) / "platform-tools/adb"
    if not tool:
        raise ValueError("Set ADB to the platform-tools/adb executable or add it to PATH")
    cmd = [tool]
    if getattr(args, "serial", None):
        if not args.serial.strip():
            raise ValueError("Empty device serial")
        cmd.extend(["-s", args.serial])
    elif getattr(args, "transport", None):
        cmd.extend(["-t", str(args.transport)])
    elif args.command != "devices":
        raise ValueError("Select a device with -s SERIAL or -t TRANSPORT")
    return cmd


def launch(cmd, studio):
    subprocess.run([*cmd, "shell", "am", "start", "-n", PACKAGE + "/.ObservatoryActivity",
                    "--ez", "studio", str(studio).lower()], check=True, timeout=15)


@contextmanager
def reverse(args, listener):
    cmd = adb(args)
    if not subprocess.check_output([*cmd, "shell", "pm", "path", PACKAGE], timeout=10).strip():
        raise ValueError("Install Observatory with fcm deploy first")
    target, local = f"tcp:{PORT}", f"tcp:{listener.getsockname()[1]}"
    subprocess.run([*cmd, "reverse", "--no-rebind", target, local], check=True, timeout=10)
    try:
        launch(cmd, True)
        yield
    finally:
        # Another session could have acquired the port after a physical reconnect.
        try:
            table = subprocess.check_output([*cmd, "reverse", "--list"], text=True, timeout=5)
            if any(line.split()[-2:] == [target, local] for line in table.splitlines()):
                subprocess.run([*cmd, "reverse", "--remove", target], check=True, timeout=5)
        except (OSError, subprocess.SubprocessError) as error:
            print("Check the device's reverse mapping:", error, file=sys.stderr)


class Device:
    def __init__(self, stack, args):
        self.peer = self.listener = None
        self.touch = IDLE
        self.first = False
        self.count = self.sent = 0
        if args.serial or args.transport:
            self.listener = stack.enter_context(socket.socket())
            self.listener.bind(("127.0.0.1", 0))
            self.listener.listen(1)
            self.listener.setblocking(False)
            stack.enter_context(reverse(args, self.listener))
            stack.callback(self.close)

    def close(self):
        if self.peer:
            self.peer.close()
            self.peer = None
            self.touch = IDLE
            print("USB disconnected. Tap USB / Studio to reconnect.", flush=True)

    def accept(self):
        if self.listener and not self.peer:
            try:
                self.peer, _ = self.listener.accept()
            except BlockingIOError:
                return
            self.peer.settimeout(2)
            self.peer.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.first = True
            print("USB connected", flush=True)

    def send(self, data, screen):
        if not self.peer:
            return
        if self.first:
            data = screen.full()
            self.first = False
        try:
            self.peer.sendall(struct.pack(">4sI", b"FCS1", len(data)) + data)
            reply = bytearray()
            while len(reply) < 4:
                chunk = self.peer.recv(4-len(reply))
                if not chunk:
                    raise ConnectionError("USB link closed")
                reply.extend(chunk)
            point, y = struct.unpack(">HH", reply)
            x = point & 32767
            if x >= rt.WIDTH or y >= rt.HEIGHT:
                raise ValueError("Invalid device coordinates")
            self.touch = (x, y, point >> 15)
            self.count += 1
            self.sent += len(data) + 8
        except (OSError, ValueError):
            self.close()


class Preview:
    def __init__(self):
        self.mutex = threading.Lock()
        self.pending = {}
        self.touches = deque(maxlen=64)
        self.touch = IDLE
        self.seq = 0
        self.info = b""
        self.delta = bytes(rt.MAP)
        self.screen = rt.Screen()

    def update(self, info, delta):
        with self.mutex:
            self.seq += 1
            self.screen.update(delta)
            self.delta = delta
            # Preserve the true change map even if a slow browser needs a full image.
            frame = dict(info, seq=self.seq, changed=delta[:rt.MAP].hex())
            self.info = json.dumps(frame, separators=(",", ":")).encode() + b"\n"

    def snapshot(self, after):
        with self.mutex:
            if self.seq == after or not self.seq:
                return b""
            return self.info + (self.delta if after == self.seq-1 else self.screen.full())

    def control(self, values):
        if not isinstance(values, dict) or not values:
            raise ValueError
        choices = {"theme": range(5), "paused": (0, 1), "inspect": (0, 1), "speed": (1, 2, 4)}
        with self.mutex:
            if set(values) == {"touch"}:
                t = values["touch"]
                if not (isinstance(t, list) and len(t) == 3 and all(type(i) is int for i in t)
                        and 0 <= t[0] < rt.WIDTH and 0 <= t[1] < rt.HEIGHT and t[2] in (0, 1)):
                    raise ValueError
                if len(self.touches) > 1 and self.touches[-1][2] == self.touches[-2][2] == t[2]:
                    self.touches.pop()  # coalesce motion without dropping the press
                self.touches.append(tuple(t))
                return
            for k, v in values.items():
                if k == "scale" and type(v) in (float, int) and .78 <= v <= 1.12:
                    continue
                if k not in choices or type(v) is not int or v not in choices[k]:
                    raise ValueError
            self.pending.update(values)

    def input(self, controls, phone):
        with self.mutex:
            controls.update(self.pending)
            self.pending.clear()
            if self.touches:
                self.touch = self.touches.popleft()
                return self.touch
            return self.touch if self.touch[2] else phone


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def reply(self, data=b"", kind="application/octet-stream", status=200):
        self.send_response(status)
        if self.close_connection:
            self.send_header("Connection", "close")
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(data)

    def allowed(self, page=False):
        # Loopback only. Reject foreign Host names and cross-origin browser requests.
        host = f"127.0.0.1:{self.server.server_port}"
        return (self.headers.get("Host") == host and
                self.headers.get("Origin", "http://" + host) == "http://" + host and
                (page or self.headers.get("X-FCM") == "studio"))

    def do_GET(self):
        if self.path == "/" and self.allowed(page=True):
            self.reply((rt.HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
        elif self.path.startswith("/frame/") and self.allowed() and self.path[7:].isdigit() and len(self.path) < 24:
            data = self.server.preview.snapshot(int(self.path[7:]))
            self.reply(data, status=200 if data else 204)
        else:
            self.reply(status=404)

    def do_POST(self):
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 512:
                self.close_connection = True
                raise ValueError
            data = self.rfile.read(length)
            if self.path != "/control" or not self.allowed():
                raise ValueError
            self.server.preview.control(json.loads(data))
        except ValueError:
            self.reply(status=400)
            return
        self.reply(status=204)


class Builds:
    def __init__(self, app, program, stack):
        self.app, self.program = app, program
        self.pool = stack.enter_context(ThreadPoolExecutor(max_workers=1))
        self.stamp = rt.signature(app)
        self.ms = rt.compile_app(app, program)
        self.worker = rt.Worker(program)
        stack.callback(self.close)
        self.number = 1
        self.check = self.due = 0
        self.future = None
        self.error = ""
        self.stalled = False
        self.lines = app.read_text(errors="replace").splitlines()

    def close(self):
        self.worker.close()

    def watch(self, now):
        if now >= self.check or (self.future and self.future.done()):
            self.check = now + .075
            stamp = rt.signature(self.app)
            if stamp != self.stamp:
                self.stamp, self.due = stamp, now + .08
        if self.due and self.future and self.future.done():
            # A newer save superseded this compile. Do not run the stale program.
            self.future = None
        if self.future is None and self.due and now >= self.due:
            self.due = 0
            self.future = self.pool.submit(rt.compile_app, self.app, self.program)

    def draw(self, values):
        if self.future and self.future.done():
            candidate = None
            try:
                ms = self.future.result()
                candidate = rt.Worker(self.program, self.worker)
                result = candidate.frame(values)
                lines = self.app.read_text(errors="replace").splitlines()
            except FAILURES as error:
                if candidate:
                    candidate.close()
                self.error = str(error)[:6000]
                print("Reload failed; keeping the previous build.\n" + self.error, flush=True)
            else:
                self.worker.close()
                self.worker, self.ms, self.lines = candidate, ms, lines
                self.number += 1
                self.error, self.stalled = "", False
                print(f"Build {self.number} · {ms} ms · state "
                      f"{'preserved' if candidate.restored else 'reset'}", flush=True)
                return result
            finally:
                self.future = None
        if not self.stalled:
            try:
                return self.worker.frame(values)
            except FAILURES as error:
                self.error = f"Scene stopped: {error}. Edit and save to recover."
                print(self.error, file=sys.stderr, flush=True)
                self.stalled = True
                self.worker.close()
        return None

    def describe(self, meta):
        region = meta["regions"][meta["selected"]-1] if meta["selected"] else None
        snippet = ""
        if region and (rt.ROOT / region["file"]).resolve() == self.app:
            n = region["line"]
            snippet = "\n".join(f"{i+1:4}  {self.lines[i]}" for i in
                                range(max(0, n-2), min(n+2, len(self.lines))))
        meta.update(build=self.number, ms=self.ms, building=self.future is not None,
                    error=self.error, name=self.worker.app["name"], source=snippet)


def dev(args, program):
    stop = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM):
        signal.signal(sig, lambda *_: stop.set())
    with ExitStack() as stack:
        builds = Builds(args.app, program, stack)
        trace = stack.enter_context(args.record.open("x")) if args.record else None
        server = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", args.port), Handler))
        server.preview = preview = Preview()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.shutdown)
        device = Device(stack, args)
        feeds = weather.Client(args.offline)
        url = f"http://127.0.0.1:{server.server_port}/"
        print(f"FCMCPUx Studio · {builds.worker.app['name']} · {builds.ms} ms\n{url}", flush=True)
        if not args.no_open:
            webbrowser.open(url)
        controls = dict(rt.DEFAULTS, inspect=int(args.command == "inspect"))
        last = started = period = deadline = time.monotonic()
        frames = previous = latest = 0
        fps = mb = 0
        selection = None
        meta = dict(controls, regions=[], selected=0, calls=0, ns=0, bytes=rt.MAP, overflow=0)
        while not stop.is_set():
            now = time.monotonic()
            builds.watch(now)
            device.accept()
            touch = preview.input(controls, device.touch)
            values = rt.frame_input(min(.1, now-last), touch, bool(device.peer), True, controls)
            values.extend(feeds.inputs(meta.get("weather", 0)))
            last = now
            result = builds.draw(values)
            if result:
                meta, delta = result
                controls.update({k: meta[k] for k in rt.KEYS})
                if trace:
                    if builds.number > 1:
                        print("Recording ended at the first reload.", flush=True)
                        trace = None
                    else:
                        rt.record(trace, values, meta, delta)
            else:
                delta = bytes(rt.MAP)
                meta.update(ns=0, bytes=rt.MAP)
            builds.describe(meta)
            chosen = meta["regions"][meta["selected"]-1] if meta["selected"] else None
            key = (chosen["id"], chosen["file"], chosen["line"]) if chosen else None
            if key and key != selection:
                print(f"{key[0]} · {key[1]}:{key[2]} · {chosen['calls']} calls · "
                      f"{chosen['ns']/1e6:.2f} ms", flush=True)
            selection = key
            frames += 1
            if now - period >= 1:
                fps = round((frames-previous)/(now-period), 1)
                mb = round((device.sent-latest)/(now-period)/1e6, 2)
                previous, latest, period = frames, device.sent, now
            meta.update(fps=fps, mb=mb, usb=bool(device.peer), ack=device.count, recording=bool(trace))
            preview.update(meta, delta)
            device.send(delta, preview.screen)
            deadline = max(now, deadline + 1/args.fps)
            stop.wait(max(0, deadline - time.monotonic()))
        print(f"{frames} frames in {time.monotonic()-started:.1f} s · "
              f"{device.count} USB acknowledgements · {device.sent/1e6:.2f} MB", flush=True)


def positive(string):
    n = int(string)
    if n <= 0:
        raise argparse.ArgumentTypeError("expected a positive integer")
    return n


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("devices", help="list ADB devices and transport IDs")
    new = commands.add_parser("new", help="create an editable C scene in a new folder")
    new.add_argument("directory", type=Path)
    for name, help_text in (("dev", "watch C sources and start Studio"), ("inspect", "start in inspection mode"),
                            ("test", "render offline or verify a recording"), ("build", "build an ARM64 APK"),
                            ("deploy", "install and open the last built APK on the selected device")):
        p = commands.add_parser(name, help=help_text)
        if name != "deploy":
            p.add_argument("--app", type=Path, default=rt.DEFAULT_APP, help="C source (default: Observatory)")
        if name in ("dev", "inspect", "deploy"):
            target = p.add_mutually_exclusive_group(required=name == "deploy")
            target.add_argument("-s", "--serial", help="ADB serial")
            target.add_argument("-t", "--transport", type=positive, help="ADB transport ID")
        if name in ("dev", "inspect"):
            p.add_argument("--fps", type=positive, default=30, help="frame cap (1–120)")
            p.add_argument("--port", type=int, default=0, help="Studio HTTP port (default: automatic)")
            p.add_argument("--no-open", action="store_true", help="print URL without opening a browser")
            p.add_argument("--offline", action="store_true", help="disable Observatory weather requests")
            p.add_argument("--record", type=Path, help="save inputs and frame checksums to a new JSONL file")
        if name == "test":
            mode = p.add_mutually_exclusive_group()
            mode.add_argument("--frames", type=positive, default=1)
            mode.add_argument("--replay", type=Path)
            p.add_argument("--out", type=Path, help="save last frame to PNG")
    args = parser.parse_args()
    try:
        if hasattr(args, "app"):
            args.app = args.app.resolve(strict=True)
        if args.command == "new":
            args.directory.mkdir(parents=True)
            path = args.directory / "app.c"
            shutil.copyfile(rt.HERE / "starter.c", path)
            print(f"Created {path}. Run ./fcm dev --app \"{path}\"")
        elif args.command == "devices":
            subprocess.run([*adb(args), "devices", "-l"], check=True)
        elif args.command == "build":
            subprocess.run([sys.executable, "-B", "apk.py", "observatory", args.app],
                           check=True, cwd=rt.ANDROID)
        elif args.command == "deploy":
            cmd = adb(args)
            apk = rt.ANDROID / "build/Observatory.apk"
            if not apk.is_file():
                raise ValueError("Run fcm build first")
            subprocess.run([*cmd, "install", "-r", apk], check=True, timeout=90)
            launch(cmd, False)
        else:
            with tempfile.TemporaryDirectory(prefix="fcm-studio-") as directory:
                program = Path(directory) / "scene"
                if args.command == "test":
                    rt.test(args, program)
                else:
                    if args.fps > 120 or not 0 <= args.port <= 65535:
                        parser.error("Use --fps 1–120 and --port 0–65535")
                    dev(args, program)
    except FAILURES as error:
        sys.exit(f"fcm: {error}")
    except KeyboardInterrupt:
        sys.exit(130)
