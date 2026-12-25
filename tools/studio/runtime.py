"""Compile, supervise and replay a native Studio scene without a device."""
import base64
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import time
import zlib
from weather import MAX_PACKET, URLS

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SCENE = ROOT / "examples/observatory"
DEFAULT_APP = SCENE / "app.c"
ANDROID = ROOT / "examples/display/android"
SOURCES = ("src/canvas.c", "src/stage.c", "src/display.c", "tools/studio/worker.c")
WIDTH, HEIGHT, TILE = 1200, 540, 20
COUNT = WIDTH * HEIGHT // (TILE * TILE)
MAP = (COUNT + 7) // 8
BLOCK = TILE * TILE * 2
FULL = ((1 << COUNT) - 1).to_bytes(MAP, "little")
KEYS = ("theme", "speed", "scale", "paused", "inspect")
DEFAULTS = dict(zip(KEYS, (0, 1, 1, 0, 0)))


def sources(app):
    paths = [app, SCENE / "app.h", SCENE / "tiles.h", SCENE / "weather.h", *(ROOT / s for s in SOURCES)]
    for directory in (app.parent, ROOT / "include"):
        paths.extend(p for p in directory.iterdir() if p.suffix in (".h", ".inc"))
    return sorted(set(paths))


def signature(app):
    try:
        return [(p, p.stat().st_mtime_ns, p.stat().st_size) for p in sources(app)]
    except FileNotFoundError:
        return None  # an editor may be replacing a file


def compile_app(app, output):
    start = time.monotonic()
    pending = output.with_suffix(".next")
    command = [os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
               "-Iinclude", "-Iexamples/observatory", *SOURCES, "./" + os.path.relpath(app, ROOT),
               "-lm", "-o", pending]
    result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=45, text=True, errors="replace")
    if result.returncode:
        raise RuntimeError(result.stdout.strip() or "Compiler failed")
    pending.replace(output)
    return round((time.monotonic() - start) * 1000)


class Worker:
    """Each successful build owns a new process. State contains no native pointers."""
    def __init__(self, program, old=None):
        self.socket, child = socket.socketpair()
        self.socket.settimeout(1.5)
        self.reader = self.socket.makefile("rb")
        self.process = None
        self.state = b""
        self.restored = False
        try:
            with child:
                fd = child.fileno()
                self.process = subprocess.Popen([program, str(fd)], cwd=ROOT, pass_fds=(fd,))
            self.app = self.message()
            size = self.app["size"]
            if not 0 < size <= 262144:
                raise RuntimeError("App state must occupy 1–262144 bytes")
            self.restored = bool(old and old.app == self.app and len(old.state) == size)
            self.products = dict(old.products) if old else {}
            self.sync = bool(self.products)
            self.socket.sendall(old.state if self.restored else bytes(size))
        except BaseException:
            self.close()
            raise

    def message(self):
        line = self.reader.readline(262144)
        if not line.endswith(b"\n"):
            raise RuntimeError("Scene stopped. Check the C output and application state size.")
        return json.loads(line)

    def frame(self, values):
        utc, failed = values[13:15] if len(values)>13 else (0, 0)
        updates = {}
        for encoded in values[15:]:
            packet = base64.b64decode(encoded, validate=True)
            if not packet or packet[0] >= len(URLS) or len(packet) > MAX_PACKET:
                raise ValueError("Invalid weather packet")
            updates[packet[0]] = packet
        self.products.update(updates)
        if self.sync and utc:
            updates = self.products  # the new renderer has no local cache yet
            self.sync = False
        header = [*values[:13], utc, failed, len(updates)]
        self.socket.sendall((" ".join(map(str, header)) + "\n").encode("ascii"))
        for packet in updates.values():
            self.socket.sendall(struct.pack(">I", len(packet)) + packet)
        meta = self.message()
        size = meta["bytes"]
        if not MAP <= size <= MAP + COUNT * BLOCK:
            raise RuntimeError("Invalid frame length")
        state = self.reader.read(self.app["size"])
        data = self.reader.read(size)
        if len(data) != size:
            raise RuntimeError("Incomplete frame from renderer")
        self.state = state
        return meta, data

    def close(self):
        self.reader.close()
        self.socket.close()
        if self.process:
            try:
                self.process.wait(timeout=.15)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


class Screen:
    """Retain the latest complete image in wire order for late subscribers."""
    def __init__(self):
        self.tiles = [bytes(BLOCK)] * COUNT

    def update(self, data):
        mask = int.from_bytes(data[:MAP], "little")
        cursor = MAP
        while mask:
            bit = mask & -mask
            self.tiles[bit.bit_length()-1] = data[cursor:cursor+BLOCK]
            cursor += BLOCK
            mask ^= bit
        if cursor != len(data):
            raise RuntimeError("Inconsistent tile map")

    def full(self):
        return FULL + b"".join(self.tiles)

    def png(self):
        def chunk(kind, payload):
            return (struct.pack(">I", len(payload)) + kind + payload +
                    struct.pack(">I", zlib.crc32(kind + payload)))
        palette = [bytes([(p >> 11)*255//31, ((p >> 5) & 63)*255//63, (p & 31)*255//31])
                   for p in range(65536)]
        raw = bytearray()
        for y in range(HEIGHT):
            first = y // TILE * (WIDTH // TILE)
            offset = y % TILE * TILE * 2
            row = b"".join(tile[offset:offset+TILE*2] for tile in self.tiles[first:first+WIDTH//TILE])
            raw.append(0)
            raw.extend(b"".join(palette[n] for n in struct.unpack("<1200H", row)))
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def frame_input(dt, touch, remote, live, controls):
    return [dt, *touch, int(remote), int(live), -2 if live else -1, -1, *(controls[k] for k in KEYS)]


def record(file, values, meta, data):
    # Capture exact single-precision host samples; playback never samples the OS.
    values[6:8] = [meta["cpu"], meta["ram"]]
    print(json.dumps([values, zlib.crc32(data)], separators=(",", ":")), file=file, flush=True)


def replay(file):
    limits = [(0, .1), (0, WIDTH-1), (0, HEIGHT-1), (0, 1), (0, 1), (0, 1),
              (-1, 1), (-1, 1), (0, 4), (.01, 100), (.01, 100), (0, 1), (0, 1)]
    with file.open() as stream:
        for n, line in enumerate(stream, 1):
            item = json.loads(line)
            if not (isinstance(item, list) and len(item) == 2 and isinstance(item[0], list)
                    and (len(item[0]) == len(limits) or
                         (15 <= len(item[0]) <= 15+len(URLS) and type(item[0][13]) is int and
                          0 < item[0][13] < 2**31 and type(item[0][14]) is int and
                          0 <= item[0][14] < 1 << len(URLS) and
                          all(isinstance(p, str) and len(p) <= 4*((MAX_PACKET+2)//3)
                              for p in item[0][15:])))
                    and type(item[1]) is int
                    and all(type(v) in (int, float) and lo <= v <= hi
                            for v, (lo, hi) in zip(item[0], limits))
                    and all(type(item[0][k]) is int for k in (1, 2, 3, 4, 5, 8, 11, 12))):
                raise ValueError(f"Invalid recording at frame {n}")
            yield item


def test(args, program):
    compile_app(args.app, program)
    screen = Screen()
    controls = DEFAULTS.copy()
    worker = Worker(program)
    count = total = 0
    try:
        frames = replay(args.replay) if args.replay else (
            (frame_input(1/60, (0, 0, 0), False, False, controls), None) for _ in range(args.frames))
        for count, (values, expected) in enumerate(frames, 1):
            meta, data = worker.frame(values)
            if expected is not None and zlib.crc32(data) != expected:
                raise RuntimeError(f"Frame {count} differs from the recording")
            if meta["overflow"]:
                raise RuntimeError(f"Frame {count} exceeded FCM_STAGE_REGIONS")
            controls.update({k: meta[k] for k in KEYS})
            screen.update(data)
            total += meta["ns"]
        if not count:
            raise ValueError("No frames to render")
        if args.out:
            args.out.write_bytes(screen.png())
        print(f"PASS: {worker.app['name']} / {count} frames / {total/count/1e6:.2f} ms mean C draw")
    finally:
        worker.close()
