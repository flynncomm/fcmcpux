"""Compile, supervise and replay a native Studio scene without a device."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shlex
import socket
import struct
import subprocess
import time
import zlib
import project

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DEFAULT_APP = HERE / "starter.c"
SOURCES = ("src/canvas.c", "src/stage.c", "src/display.c", "tools/studio/worker.c")
WIDTH, HEIGHT, TILE = 1200, 540, 20
COUNT = WIDTH * HEIGHT // (TILE * TILE)
MAP = (COUNT + 7) // 8
BLOCK = TILE * TILE * 2
FULL = ((1 << COUNT) - 1).to_bytes(MAP, "little")
KEYS = ("theme", "speed", "scale", "paused", "inspect")
DEFAULTS = dict(zip(KEYS, (0, 1, 1, 0, 0)))
COMPILER_TIMEOUT = 45


def sources(app):
    paths = [app, HERE / "view.h", HERE / "tiles.h", *(ROOT / s for s in SOURCES)]
    descriptor = app.with_name("fcm.json")
    if descriptor.exists():
        paths.append(descriptor)
        try:
            paths.extend(project.load(app).sources)
        except (OSError, ValueError):
            pass  # Report an invalid save through the normal compiler error path.
    for directory in (app.parent, ROOT / "include"):
        try:
            paths.extend(p for p in directory.iterdir() if p.suffix in (".h", ".inc"))
        except (FileNotFoundError, NotADirectoryError):
            pass  # A directory replacement can briefly remove the entire project.
    return sorted(set(paths))


def signature(app, dependencies=()):
    stamps = []
    for p in sorted(set(sources(app)).union(dependencies)):
        try:
            stat = p.stat()
            stamps.append((p, stat.st_mtime_ns, stat.st_size, stat.st_ino, stat.st_ctime_ns))
        except (FileNotFoundError, NotADirectoryError):
            stamps.append((p, None, None, None, None))  # keep watching for recreation
    return stamps


def includes(depfile, source):
    # -MT supplies a constant target. Make escapes spaces, # and $; quotes
    # are literal filename characters here, not shell delimiters.
    line = depfile.read_text().replace("\\\n", " ").splitlines()[0]
    if not line.startswith("source:"):
        raise RuntimeError("Compiler did not report Studio source dependencies")
    parents = {source.parent}
    for part in re.findall(r"(?:\\.|[^\s\\])+", line[7:]):
        name = re.sub(r"\\([ \t#\\])", r"\1", part).replace("$$", "$")
        path = Path(os.path.normpath(ROOT / name))
        if path.is_file():
            parents.add(path.parent)
        elif not Path(name).is_absolute():
            # -MG records a missing quoted include as spelled by the author.
            for parent in parents:
                yield Path(os.path.normpath(parent / name))
        yield path


def compiler(args):
    result = subprocess.run(args, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=COMPILER_TIMEOUT)
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace").strip() or "Compiler failed")
    return result.stdout


def compile_app(app, output, cache=None, dependencies=None, adapter=None):
    start = time.monotonic()
    config = project.load(app)
    if adapter is not None and adapter != config.studio_adapter:
        raise ValueError("Restart Studio after changing studio_adapter in fcm.json")
    pending = output.with_suffix(".next")
    cc = shlex.split(os.environ.get("CC", "cc"))
    if not cc:
        raise ValueError("CC must name a compiler")
    flags = shlex.split(os.environ.get("CFLAGS", "-O2"))
    command = [*cc, *shlex.split(os.environ.get("CPPFLAGS", "")), *flags, "-std=c11", "-Wall",
               "-Wextra", "-Werror", "-Iinclude", "-Itools/studio", *config.flags()]
    if config.studio_adapter:
        command.extend(["-DFCM_STUDIO_ADAPTER", "-iquote", app.parent])
    inputs = [*SOURCES, *("./" + os.path.relpath(p, ROOT) for p in (app, *config.sources))]
    link = [*shlex.split(os.environ.get("LDFLAGS", "")), "-lm", "-o", pending]
    if cache is None:
        compiler([*command, *inputs, *link])
    else:
        # Live sessions keep one object per source in their private temp
        # directory. Compare preprocessed C so nested includes, macros and
        # source locations all participate. Collect includes during the same
        # preprocessing pass, even when the object can be reused.
        before = signature(app, dependencies or ())
        started_ns = time.time_ns()
        found = [()] * len(inputs)

        def build(item):
            i, src = item
            obj = output.with_suffix(f".{i}.o")
            dep = obj.with_suffix(".d")
            dep.unlink(missing_ok=True)
            report = ["-MF", dep, "-MT", "source", src]
            try:
                text = compiler([*command, "-E", "-MMD", *report])
            except RuntimeError:
                if not dep.exists() or not dep.stat().st_size:
                    # Missing headers can prevent -MMD from emitting a file.
                    # Use a dependency-only pass without hiding the first error.
                    try:
                        compiler([*command, "-MM", "-MG", *report])
                    except RuntimeError:
                        pass
                raise
            finally:
                if dep.is_file() and dep.stat().st_size:
                    found[i] = tuple(includes(dep, ROOT / src))
            if not found[i]:
                raise RuntimeError(f"Missing compiler dependency report for {src}")
            key = (command, src, sha256(text).digest())
            if cache.get(obj) != key or not obj.is_file():
                cache.pop(obj, None)
                compiler([*command, "-c", src, "-o", obj])
            return obj, key

        try:
            with ThreadPoolExecutor(max_workers=4) as pool:
                objects = dict(pool.map(build, enumerate(inputs)))
        except Exception:
            if dependencies is not None:
                dependencies.update(p for paths in found for p in paths)
            raise
        current = {p for paths in found for p in paths}
        # A save during compilation can change the input between -E and -c.
        if (before == signature(app, dependencies or ()) and
                all(stamp[-1] is not None and stamp[-1] <= started_ns for stamp in signature(app, current))):
            cache.update(objects)
        if dependencies is not None:
            dependencies.clear()
            dependencies.update(current)
        compiler([*cc, *flags, *objects, *link])
    pending.replace(output)
    return round((time.monotonic() - start) * 1000)


class Worker:
    """Each successful build owns a new process. State contains no native pointers."""
    adapter = False

    def __init__(self, program, old=None):
        self.socket, child = socket.socketpair()
        self.socket.settimeout(1.5)
        self.reader = self.socket.makefile("rb")
        self.process = None
        self.state = b""
        self.restored = False
        # The replacement stage has no capture. A held physical contact cannot
        # start a second gesture, even across multiple consecutive reloads.
        self.held = bool(old and old.held)
        self.wait_for_lift = self.held
        try:
            with child:
                fd = child.fileno()
                self.process = subprocess.Popen([program, str(fd)], cwd=ROOT, pass_fds=(fd,))
            self.app = self.message()
            size = self.app["size"]
            if not 0 < size <= 262144:
                raise RuntimeError("App state must occupy 1–262144 bytes")
            self.restored = bool(old and len(old.state) == size and
                                 all(old.app[k] == self.app[k] for k in ("name", "schema", "size")))
            self.socket.sendall(old.state if self.restored else bytes(size))
        except BaseException:
            self.close()
            raise

    def message(self):
        line = self.reader.readline(262144)
        if not line.endswith(b"\n"):
            raise RuntimeError("Scene stopped. Check the C output and application state size.")
        return json.loads(line)

    def receive(self, values):
        """Remember physical contact even while the renderer is unavailable."""
        self.held = values[3] == 1

    @staticmethod
    def valid_extra(values):
        return not values

    def frame(self, values):
        self.receive(values)
        return self.exchange(values.copy())

    def exchange(self, header, payload=b""):
        if self.wait_for_lift:
            self.wait_for_lift = self.held
            header[3] = 0
        self.socket.sendall((" ".join(map(str, header)) + "\n").encode("ascii"))
        if payload:
            self.socket.sendall(payload)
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

    def changed(self, mask):
        """Latest contents of every tile touched since a subscriber's last frame."""
        if mask == (1 << COUNT) - 1:
            return self.full()
        blocks = [mask.to_bytes(MAP, "little")]
        while mask:
            bit = mask & -mask
            blocks.append(self.tiles[bit.bit_length()-1])
            mask ^= bit
        return b"".join(blocks)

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


def replay(file, worker=Worker):
    # Contact 2 cancels capture without dispatching a release (e.g. a lost tab).
    limits = [(0, 86400), (0, WIDTH-1), (0, HEIGHT-1), (0, 2), (0, 1), (0, 1),
              (-1, 1), (-1, 1), (0, 4), (.01, 100), (.01, 100), (0, 1), (0, 1)]
    with file.open() as stream:
        for n, line in enumerate(stream, 1):
            item = json.loads(line)
            if not (isinstance(item, list) and len(item)==2 and isinstance(item[0], list)):
                raise ValueError(f"Invalid recording at frame {n}")
            values = item[0]
            if not (len(values) >= len(limits) and worker.valid_extra(values[len(limits):])
                    and type(item[1]) is int
                    and all(type(v) in (int, float) and lo <= v <= hi
                            for v, (lo, hi) in zip(values, limits))
                    and all(type(values[k]) is int for k in (1, 2, 3, 4, 5, 8, 11, 12))):
                raise ValueError(f"Invalid recording at frame {n}")
            yield item


def test(args, program, worker_type=Worker):
    compile_app(args.app, program, adapter=worker_type.adapter)
    screen = Screen()
    controls = DEFAULTS.copy()
    worker = worker_type(program)
    count = total = 0
    try:
        frames = replay(args.replay, worker_type) if args.replay else (
            (frame_input(1/60, (0, 0, 0), False, False, controls), None) for _ in range(args.frames))
        for count, (values, expected) in enumerate(frames, 1):
            meta, data = worker.frame(values)
            if expected is not None and zlib.crc32(data) != expected:
                raise RuntimeError(f"Frame {count} differs from the recording")
            if meta["overflow"]:
                raise RuntimeError(f"Frame {count} exceeded FCM_STAGE_REGIONS or FCM_STAGE_ID_MAX")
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
