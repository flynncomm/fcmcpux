"""FCMCPUx Studio: edit a C scene, preview it locally and optionally on USB."""
import argparse
import faulthandler
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager, ExitStack
import importlib.util
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shlex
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
import project
import android_build

COMPONENT = "com.flynncomm.fcmcpux.studio/.StudioActivity"
PORT = 47683
WATCH_INTERVAL = .04
IDLE = (0, 0, 0)
CANCEL = (0, 0, 2)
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


def launch(cmd, studio, component=COMPONENT):
    args = [*cmd, "shell", "am", "start"]
    intent = ["-n", component, "--ez", "studio", str(studio).lower()]
    if studio:
        # Return to the preview loop so the activity can connect over USB.
        subprocess.run([*args, *intent], check=True, timeout=15)
        return
    # am start can exit zero before the activity opens or even on a launch
    # error. Wait for Activity Manager's explicit result when deploying.
    result = subprocess.run([*args, "-W", *intent], timeout=30, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode or "Status: ok" not in result.stdout.splitlines():
        raise RuntimeError(f"Android could not start {component}: {result.stdout.strip()}")
    print(result.stdout.strip())


@contextmanager
def reverse(args, listener):
    cmd = adb(args)
    package = args.component.split("/")[0]
    if not subprocess.check_output([*cmd, "shell", "pm", "path", package], timeout=10).strip():
        raise ValueError(f"Install {package} with fcm deploy first")
    target, local = f"tcp:{PORT}", f"tcp:{listener.getsockname()[1]}"
    subprocess.run([*cmd, "reverse", "--no-rebind", target, local], check=True, timeout=10)
    try:
        launch(cmd, True, args.component)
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
        self.pool = stack.enter_context(ThreadPoolExecutor(max_workers=1))
        self.pending = None
        self.changed = 0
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
            try:
                self.peer.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self.peer.close()
            self.peer = None
            self.pending = None
            self.changed = 0
            self.touch = CANCEL if self.touch[2] else IDLE
            print("USB disconnected. Tap USB / Studio to reconnect.", flush=True)

    def accept(self):
        if self.touch == CANCEL:
            self.touch = IDLE
        if self.pending and self.pending.done():
            try:
                self.touch, size = self.pending.result()
            except (OSError, ValueError):
                self.close()
                return
            self.pending = None
            self.count += 1
            self.sent += size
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
        # Never queue frames behind the one awaiting its ACK. Track just the
        # dirty bits; the render thread owns the authoritative tile contents.
        if self.pending:
            self.changed |= int.from_bytes(data[:rt.MAP], "little")
            return
        if self.first:
            data = screen.full()
            self.first = False
        elif self.changed:
            data = screen.changed(self.changed | int.from_bytes(data[:rt.MAP], "little"))
        self.changed = 0
        self.pending = self.pool.submit(self.exchange, self.peer, data)

    @staticmethod
    def exchange(peer, data):
        peer.sendall(struct.pack(">4sI", b"FCS1", len(data)) + data)
        reply = bytearray()
        while len(reply) < 4:
            chunk = peer.recv(4-len(reply))
            if not chunk:
                raise ConnectionError("USB link closed")
            reply.extend(chunk)
        point, y = struct.unpack(">HH", reply)
        if point == 32767 and y == 65535:  # Reserved FCS1 cancellation sample.
            return CANCEL, len(data) + 8
        x = point & 32767
        if x >= rt.WIDTH or y >= rt.HEIGHT:
            raise ValueError("Invalid device coordinates")
        return (x, y, point >> 15), len(data) + 8


class Preview:
    worker = rt.Worker
    component = COMPONENT

    def page(self):
        return (rt.HERE / "index.html").read_bytes()

    def decorate(self, frame):
        """Add project metadata while holding the preview lock."""

    def post(self, handler, data):
        raise ValueError

    def inputs(self, controls, meta, offline):
        return []

    def acknowledge(self, meta, worker):
        """Handle optional project inputs accepted by a successful draw."""

    def __init__(self):
        self.mutex = threading.Lock()
        self.pending = {}
        self.touches = deque(maxlen=64)
        self.touch = IDLE
        self.browser = None
        self.expires = 0
        self.phone_active = self.phone_blocked = False
        self.phone_waiting = None
        self.seq = 0
        self.history = deque(maxlen=60)
        self.info = b""
        self.delta = bytes(rt.MAP)
        self.screen = rt.Screen()

    def update(self, info, delta):
        with self.mutex:
            self.seq += 1
            self.screen.update(delta)
            self.delta = delta
            self.history.append(int.from_bytes(delta[:rt.MAP], "little"))
            # Preserve the true change map even if a slow browser needs a full image.
            frame = dict(info, seq=self.seq, changed=delta[:rt.MAP].hex())
            # Preserve signed 64-bit samples outside JavaScript's exact integer range.
            if info.get("observations"):
                frame["observations"] = {k: str(v) if abs(v) >= 2**53 else v
                                         for k, v in info["observations"].items()}
            self.decorate(frame)
            self.info = json.dumps(frame, separators=(",", ":")).encode() + b"\n"

    def snapshot(self, after):
        with self.mutex:
            if self.seq == after or not self.seq:
                return b""
            missed = self.seq - after
            if after == 0 or not 1 <= missed <= len(self.history):
                data = self.screen.full()
            elif missed == 1:
                data = self.delta
            else:
                mask = 0
                for bits in list(self.history)[-missed:]:
                    mask |= bits
                data = self.screen.changed(mask)
            return self.info + data

    def cancel_browser(self):
        """Caller holds mutex. Keep completed taps, discard the unfinished one."""
        self.browser = None
        while self.touches and self.touches[-1][2] == 1:
            self.touches.pop()
        if not self.touches and self.touch[2]:
            self.touches.append(CANCEL)

    def expire(self, now):
        if self.browser is not None and now >= self.expires:
            self.cancel_browser()

    def control(self, values, client=""):
        if not isinstance(values, dict) or not values:
            raise ValueError
        choices = {"theme": range(5), "paused": (0, 1), "inspect": (0, 1), "speed": (1, 2, 4)}
        with self.mutex:
            now = time.monotonic()
            self.expire(now)
            if values == {"hold": 1} or values == {"cancel": 1}:
                if self.browser == client:
                    if "cancel" in values:
                        self.cancel_browser()
                    else:
                        self.expires = now + 2
                return
            if set(values) in ({"touch"}, {"move"}):
                t = values.get("touch", values.get("move"))
                if not (isinstance(t, list) and len(t) == 3 and all(type(i) is int for i in t)
                        and 0 <= t[0] < rt.WIDTH and 0 <= t[1] < rt.HEIGHT and t[2] in (0, 1)
                        and ("move" not in values or t[2])):
                    raise ValueError
                if self.browser is None:
                    if "move" in values or not t[2]:
                        return
                    # Reserve room for down, coalesced motion and up. A flood
                    # of taps must never evict an earlier gesture's release.
                    if len(self.touches) > self.touches.maxlen - 3:
                        return
                elif self.browser != client:
                    return
                self.browser = client if t[2] else None
                self.expires = now + 2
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
            self.expire(time.monotonic())
            if self.phone_waiting is not None:
                # A phone down arrived on the browser's release tick. Keep
                # that edge even if the next USB reply already reports up.
                edge = self.phone_waiting
                self.phone_waiting = phone if phone[2] != edge[2] else None
                phone = edge
                if edge[2] == 1:
                    self.phone_active = True
            if self.phone_active:
                self.phone_active = phone[2] == 1
                if self.phone_active:
                    # Do not replay competing browser presses after a long drag.
                    self.browser = None
                    self.touches.clear()
                return phone
            if phone[2] != 1:
                self.phone_blocked = False
            if self.touches:
                event = self.touches.popleft()
                self.touch = event if event[2] == 1 else IDLE
                if phone[2] == 1:
                    if self.touch[2]:
                        self.phone_blocked = True
                    elif not self.phone_blocked:
                        self.phone_waiting = phone
                return event
            if self.touch[2]:
                self.phone_blocked = phone[2] == 1
                return self.touch
            if self.phone_blocked or phone == CANCEL:
                return IDLE
            self.phone_active = phone[2] == 1
            return phone


def authority(port):
    # Browsers omit the default HTTP port from Host and Origin.
    return "127.0.0.1" if port == 80 else f"127.0.0.1:{port}"


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 10  # Bound idle keep-alives and stalled reads and writes.

    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, BrokenPipeError):
            # Closing a tab can interrupt either a frame or the next keep-alive read.
            self.close_connection = True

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
        port = self.server.server_port
        hosts = ("127.0.0.1", "127.0.0.1:80") if port == 80 else (authority(port),)
        origin = self.headers.get("Origin")
        return (self.headers.get("Host") in hosts and
                (origin is None or origin in ("http://" + host for host in hosts)) and
                (page or self.headers.get("X-FCM") == "studio"))

    def do_GET(self):
        if self.path == "/" and self.allowed(page=True):
            self.reply(self.server.preview.page(), "text/html; charset=utf-8")
        elif self.path.startswith("/frame/") and self.allowed() and len(self.path) < 24:
            frame = self.path[7:]
            if frame.isascii() and frame.isdigit():
                data = self.server.preview.snapshot(int(frame))
                self.reply(data, status=200 if data else 204)
            else:
                self.reply(status=404)
        else:
            self.reply(status=404)

    def do_POST(self):
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= (512 if self.path == "/control" else 1024):
                self.close_connection = True
                raise ValueError
            data = self.rfile.read(length)
            if len(data) != length:
                self.close_connection = True
                raise ValueError
            if not self.allowed():
                raise ValueError
            if self.path != "/control":
                self.server.preview.post(self, data)
                return
            client = self.headers.get("X-FCM-Client", "")
            if len(client) > 64:
                raise ValueError
            self.server.preview.control(json.loads(data), client)
        except ValueError:
            self.reply(status=400)
            return
        self.reply(status=204)


class Builds:
    def __init__(self, app, program, stack, worker=rt.Worker):
        self.app, self.program = app, program
        self.pool = stack.enter_context(ThreadPoolExecutor(max_workers=1))
        self.objects = {}
        self.dependencies = set()
        self.build_start = time.time_ns()
        self.worker_type = worker
        self.ms = rt.compile_app(app, program, self.objects, self.dependencies, worker.adapter)
        if os.environ.get("FCM_STUDIO_TRACE"):
            print(f"Studio: compiled and linked in {self.ms} ms; starting worker", file=sys.stderr, flush=True)
        self.worker = self.worker_type(program)
        stack.callback(self.close)
        self.number = 1
        self.check = self.due = 0
        self.track(self.dependencies)
        self.future = None
        self.error = ""
        self.stalled = False
        self.lines = self.source_lines()

    def source_lines(self):
        return {p.resolve(): p.read_text(errors="replace").splitlines()
                for p in (self.app, *project.load(self.app).sources)}

    def close(self):
        self.worker.close()

    def track(self, dependencies, compiled=True):
        self.dependencies = dependencies
        self.stamp = rt.signature(self.app, dependencies)
        # A newly discovered header can change before the watch loop has
        # its first signature. Recheck it even when the build just failed.
        if any((stamp[-1] > self.build_start if stamp[-1] is not None else compiled)
               for stamp in self.stamp):
            self.due = time.monotonic() + WATCH_INTERVAL

    def observe(self, now):
        self.check = now + WATCH_INTERVAL
        stamp = rt.signature(self.app, self.dependencies)
        if stamp != self.stamp:
            self.stamp, self.due = stamp, now + WATCH_INTERVAL

    def watch(self, now):
        if now >= self.check:
            self.observe(now)
        if self.due and self.future and self.future.done():
            # A newer save superseded this compile. Do not run the stale program.
            self.future = None
        if self.future is None and self.due and now >= self.due:
            self.due = 0
            # Only publish new dependencies on the render thread.
            self.pending = self.dependencies.copy()
            self.build_start = time.time_ns()
            self.future = self.pool.submit(rt.compile_app, self.app, self.program, self.objects, self.pending,
                                           self.worker_type.adapter)

    def ready(self):
        if not self.future or not self.future.done():
            return False
        self.observe(time.monotonic())
        self.track(self.pending, self.future.exception() is None)
        if self.due:
            self.future = None  # a save during dependency discovery superseded this build
            return False
        return True

    def draw(self, values):
        if self.ready():
            candidate = None
            try:
                ms = self.future.result()
                candidate = self.worker_type(self.program, self.worker)
                result = candidate.frame(values)
                rt.check_frame(result[0], "First frame")
                lines = self.source_lines()
                self.observe(time.monotonic())
            except FAILURES as error:
                if candidate:
                    candidate.close()
                self.error = str(error)[:6000]
                print("Reload failed; keeping the previous build.\n" + self.error, flush=True)
            else:
                if self.due:
                    candidate.close()  # edited while the new scene drew its first frame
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
        if self.stalled:
            self.worker.receive(values)
        else:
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
        lines = self.lines.get((rt.ROOT / region["file"]).resolve()) if region else None
        if lines:
            n = region["line"]
            snippet = "\n".join(f"{i+1:4}  {lines[i]}" for i in range(max(0, n-2), min(n+2, len(lines))))
        meta.update(build=self.number, ms=self.ms, building=self.future is not None,
                    error=self.error, name=self.worker.app["name"], source=snippet)


def dev(args, program, preview_type=Preview):
    stop = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM):
        signal.signal(sig, lambda *_: stop.set())
    with ExitStack() as stack:
        if os.environ.get("FCM_STUDIO_TRACE"):
            faulthandler.dump_traceback_later(rt.COMPILER_TIMEOUT)
            print("Studio: starting initial build", file=sys.stderr, flush=True)
        builds = Builds(args.app, program, stack, preview_type.worker)
        if os.environ.get("FCM_STUDIO_TRACE"):
            print("Studio: worker ready; binding preview server", file=sys.stderr, flush=True)
        trace = stack.enter_context(args.record.open("x")) if args.record else None
        server = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", args.port), Handler))
        server.preview = preview = preview_type()
        server.offline = args.offline
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.shutdown)
        args.component = preview.component
        device = Device(stack, args)
        url = f"http://{authority(server.server_port)}/"
        if os.environ.get("FCM_STUDIO_TRACE"):
            faulthandler.cancel_dump_traceback_later()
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
            values = rt.frame_input(min(86400, now-last), touch, bool(device.peer), True, controls)
            values.extend(preview.inputs(controls, meta, args.offline))
            last = now
            result = builds.draw(values)
            if result:
                meta, delta = result
                preview.acknowledge(meta, builds.worker)
                controls.update({k: meta[k] for k in rt.KEYS})
                if trace:
                    if builds.number > 1:
                        print("Recording ended at the first reload.", flush=True)
                        trace = None
                    else:
                        rt.check_frame(meta, f"Recording frame {frames+1}")
                        rt.record(trace, values, meta, delta)
            else:
                delta = bytes(rt.MAP)
                meta.update(ns=0, bytes=rt.MAP)
            builds.describe(meta)
            chosen = meta["regions"][meta["selected"]-1] if meta["selected"] else None
            key = (chosen["id"], chosen["file"], chosen["line"]) if chosen else None
            if key and key != selection:
                location = (rt.ROOT / key[1]).resolve()
                print(f"{key[0]} · {location}:{key[2]} · {chosen['calls']} calls · "
                      f"{chosen['ns']/1e6:.2f} ms", flush=True)
            selection = key
            frames += 1
            if now - period >= 1:
                fps = round((frames-previous)/(now-period), 1)
                mb = round((device.sent-latest)/(now-period)/1e6, 2)
                previous, latest, period = frames, device.sent, now
            meta.update(fps=fps, mb=mb, usb=bool(device.peer), ack=device.count,
                        recording=bool(trace), offline=args.offline)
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


def viewport(value):
    try:
        width, height = map(int, value.lower().split("x"))
        if 0 < min(width, height) and max(width, height) <= 65535:
            return width, height
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("use WIDTHxHEIGHT with sides 1–65535, e.g. 390x844")


def preview_for(app):
    """Only rendering commands load a trusted project's Python/C adapter."""
    if not project.load(app).studio_adapter:
        return Preview
    source = app.with_name("studio_adapter.py")
    spec = importlib.util.spec_from_file_location("studio_adapter", source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    if not isinstance(getattr(module, "Preview", None), type) or not issubclass(module.Preview, Preview):
        raise ValueError(f"{source}: expected a studio.Preview subclass")
    return module.Preview


def deploy(args, apk, component=COMPONENT):
    cmd = adb(args)
    if not apk.is_file():
        raise ValueError("Run fcm build first")
    subprocess.run([*cmd, "install", "-r", apk], check=True, timeout=90)
    launch(cmd, False, component)


def add_device(parser, required=False):
    target = parser.add_mutually_exclusive_group(required=required)
    target.add_argument("-s", "--serial", help="ADB serial")
    target.add_argument("-t", "--transport", type=positive, help="ADB transport ID")


def add_app(parser, app=None):
    if app is None:
        parser.add_argument("--app", type=Path, default=rt.DEFAULT_APP, help="C source or project directory (default: Meter)")
    else:
        parser.set_defaults(app=app)


def add_preview_commands(commands, app=None):
    """Application launchers may bind the same preview commands to one scene."""
    devices = commands.add_parser("devices", help="list ADB devices and transport IDs")
    devices.set_defaults(handler=devices_list)
    for name, help_text in (("dev", "watch C sources and start Studio"), ("inspect", "start in inspection mode"),
                            ("test", "render offline or verify a recording")):
        p = commands.add_parser(name, help=help_text)
        p.set_defaults(handler=render)
        add_app(p, app)
        p.add_argument("--record", type=Path, help="save inputs, controls, observations and checksums to new JSONL")
        if name in ("dev", "inspect"):
            add_device(p)
            p.add_argument("--fps", type=positive, default=30, help="frame cap (1–120)")
            p.add_argument("--port", type=int, default=0, help="Studio HTTP port (default: automatic)")
            p.add_argument("--no-open", action="store_true", help="print URL without opening a browser")
            p.add_argument("--offline", action="store_true", help="disable network requests in project adapters")
        else:
            mode = p.add_mutually_exclusive_group()
            mode.add_argument("--frames", type=positive, default=1)
            mode.add_argument("--replay", type=Path)
            mode.add_argument("--scenario", type=Path, help="run JSON gestures and assertions headlessly")
            p.add_argument("--viewport", type=viewport, metavar="WIDTHxHEIGHT",
                           help="test a standalone layout at this window or screen size")
            p.add_argument("--out", type=Path, help="save last frame to PNG")


def devices_list(args):
    subprocess.run([*adb(args), "devices", "-l"], check=True)


def source(path):
    return (path / "app.c" if path.is_dir() else path).resolve(strict=True)


def editor(app, force):
    config = project.load(app)
    config.check_sources(app)
    _, _, command = rt.compile_command(app, config)
    entries = [dict(directory=str(rt.ROOT), file=str(path),
                    arguments=[*map(str, command), "-c", str(path)]) for path in (app, *config.sources)]
    dest = app.parent / "compile_commands.json"
    data = json.dumps(entries, indent=2) + "\n"
    if dest.is_symlink():
        raise ValueError(f"Refusing linked compilation database: {dest}")
    if dest.exists() and dest.read_text() != data and not force:
        raise ValueError(f"{dest} differs. Back it up and use --force to regenerate it")
    with tempfile.TemporaryDirectory(dir=app.parent) as tmp:
        staged = Path(tmp) / dest.name
        staged.write_text(data)
        staged.replace(dest)
    print("Open the project directory in a clangd editor:", dest)


def doctor(app, target):
    config = project.load(app) if target == "studio" else project.standalone(app)
    if target == "studio":
        config.check_sources(app)
        _, _, command = rt.compile_command(app, config)
    else:
        import targets
        targets.icon(app, config.application)
        if target == "android":
            sdk = android_build.Toolchain()
            print("Android ARM64 compiler:", sdk.cc)
            for name in ("java", "javac", "keytool"):
                if not shutil.which(name):
                    raise ValueError(f"Missing {name}; set JAVA_HOME to JDK 17")
            version = subprocess.check_output(["javac", "-version"], stderr=subprocess.STDOUT, text=True).strip()
            if not (version == "javac 17" or version.startswith("javac 17.")):
                raise ValueError(f"Expected JDK 17, found {version}. Set JAVA_HOME to JDK 17")
            print(version)
            compiler = sdk.cc
        elif sys.platform != "darwin" or not shutil.which("codesign"):
            raise ValueError("Use a Mac with Xcode Command Line Tools for --target macos")
        else:
            compiler = "clang"
        command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Iinclude", "-Itools/studio",
                   *config.flags(), *config.application.defines()]
    if not shutil.which(command[0]):
        raise ValueError(f"Missing compiler {command[0]!r}; install Clang or set CC")
    rt.compiler([*command, "-fsyntax-only", app, *config.sources])
    print(f"PASS: {target} prerequisites and C syntax · {len(config.sources)+1} project source(s) · {app}")


def render(args):
    args.app = source(args.app)
    preview = preview_for(args.app)
    with tempfile.TemporaryDirectory(prefix="fcm-studio-") as directory:
        program = Path(directory) / "scene"
        if args.command == "test":
            rt.test(args, program, preview.worker)
        else:
            if args.fps > 120 or not 0 <= args.port <= 65535:
                raise ValueError("Use --fps 1–120 and --port 0–65535")
            dev(args, program, preview)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    add_preview_commands(commands)
    new = commands.add_parser("new", help="create an editable C scene in a new folder")
    new.add_argument("directory", type=Path)
    new.add_argument("--id", help="standalone application ID, e.g. org.example.meter")
    new.add_argument("--name", help="display name for --id (default: Meter)")
    build = commands.add_parser("build", help="build Studio or a standalone Android or macOS app")
    check = commands.add_parser("doctor", help="check project sources and build prerequisites offline")
    for command in (build, check):
        add_app(command)
        command.add_argument("--target", choices=("studio", "android", "macos"), default="studio")
    build.add_argument("--release", action="store_true", help="sign an independent Android APK with your own key")
    build.add_argument("--keystore", type=Path, help="existing Android signing keystore")
    build.add_argument("--alias", help="signing key alias")
    database = commands.add_parser("editor", help="generate compile_commands.json for clangd")
    database.add_argument("--app", required=True, type=Path)
    database.add_argument("--force", action="store_true", help="replace a different compilation database")
    install = commands.add_parser("deploy", help="install and open the last built APK on the selected device")
    add_device(install, required=True)
    install.add_argument("--target", choices=("studio", "android"), default="studio")
    install.add_argument("--app", type=Path, help="project directory for --target android (development APK only)")
    args = parser.parse_args()
    try:
        if args.command == "new":
            project.create(args.directory, args.id, args.name)
            folder = shlex.quote(str(args.directory))
            print(f"Created {args.directory / 'app.c'}. Run ./fcm dev --app {folder}")
            if args.id:
                print(f"Test: ./fcm test --app {folder} --scenario {folder}/smoke.json")
                print(f"Build: ./fcm build --app {folder} --target android  (or --target macos)")
        elif args.command == "doctor":
            doctor(source(args.app), args.target)
        elif args.command == "editor":
            editor(source(args.app), args.force)
        elif args.command == "build":
            if args.target == "studio" and not (args.release or args.keystore or args.alias):
                android_build.build(source(args.app))
            else:
                import targets
                targets.build(source(args.app), args)
        elif args.command == "deploy":
            if args.target == "android":
                import targets
                if not args.app:
                    raise ValueError("Supply --app for --target android")
                entry = source(args.app)
                app = project.standalone(entry).application
                deploy(args, targets.android_path(entry, app), targets.android_id(app) + "/" + targets.ACTIVITY)
            elif args.app:
                raise ValueError("Use --target android with --app, or omit --app for the shared Studio APK")
            else:
                deploy(args, android_build.APK)
        else:
            args.handler(args)
    except FAILURES as error:
        sys.exit(f"fcm: {error}")
    except KeyboardInterrupt:
        sys.exit(130)
