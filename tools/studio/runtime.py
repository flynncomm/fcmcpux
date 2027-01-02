"""Compile, supervise and replay a native Studio scene without a device."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shlex
import socket
import struct
import subprocess
import sys
import tempfile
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
# The worker emits nine significant digits from C floats. In particular
# .01f reads back slightly below the Python literal .01.
MIN_FACTOR = struct.unpack("f", struct.pack("f", .01))[0]
CONTROL_LIMITS = ((0, 4), (MIN_FACTOR, 100), (MIN_FACTOR, 100), (0, 1), (0, 1))
COMPILER_TIMEOUT = 45
# Process startup and instrumented headless renders can be slow under load.
# Keep the shorter recovery interval once a live scene is drawing frames.
WORKER_TIMEOUT = 5
LIVE_TIMEOUT = 1.5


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


def compile_command(app, config):
    cc = shlex.split(os.environ.get("CC", "cc"))
    if not cc:
        raise ValueError("CC must name a compiler")
    flags = shlex.split(os.environ.get("CFLAGS", "-O2"))
    command = [*cc, *shlex.split(os.environ.get("CPPFLAGS", "")), *flags, "-std=c11", "-Wall",
               "-Wextra", "-Werror", "-Iinclude", "-Itools/studio", "-DFCM_STUDIO_OBSERVE=1", *config.flags()]
    if config.studio_adapter:
        command.extend(["-DFCM_STUDIO_ADAPTER", "-iquote", app.parent])
    return cc, flags, command


def compile_app(app, output, cache=None, dependencies=None, adapter=None, *, viewport=None):
    start = time.monotonic()
    config = project.standalone(app) if viewport else project.load(app)
    if adapter is not None and adapter != config.studio_adapter:
        raise ValueError("Restart Studio after changing studio_adapter in fcm.json")
    pending = output.with_suffix(".next")
    cc, flags, command = compile_command(app, config)
    inputs = [*SOURCES, *("./" + os.path.relpath(p, ROOT) for p in (app, *config.sources))]
    if viewport:
        command.extend([f"-DFCM_TEST_WIDTH={viewport[0]}", f"-DFCM_TEST_HEIGHT={viewport[1]}",
                        *config.application.defines()])
        inputs.append("tools/studio/scene.c")
    link = [*shlex.split(os.environ.get("LDFLAGS", "")), "-lm", "-o", pending]
    if cache is None:
        # A one-shot test needs no preprocessor cache or dependency files.
        # Preserve link order even if a later translation unit finishes first.
        with tempfile.TemporaryDirectory(dir=output.parent) as directory:
            def compile_one(item):
                i, src = item
                obj = Path(directory) / f"{i}.o"
                compiler([*command, "-c", src, "-o", obj])
                return obj

            with ThreadPoolExecutor(max_workers=4) as pool:
                objects = list(pool.map(compile_one, enumerate(inputs)))
            compiler([*cc, *flags, *objects, *link])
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
        self.socket.settimeout(WORKER_TIMEOUT)
        self.reader = self.socket.makefile("rb")
        self.process = None
        self.state = b""
        self.restored = False
        self.live = True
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
        except socket.timeout as error:
            self.close()
            raise RuntimeError(f"Scene startup timed out after {WORKER_TIMEOUT}s") from error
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
        first = not self.state
        timeout = LIVE_TIMEOUT if self.live and not first else WORKER_TIMEOUT
        self.socket.settimeout(timeout)
        try:
            return self._render(header, payload)
        except socket.timeout as error:
            phase = "First frame" if first else "Frame"
            raise RuntimeError(f"{phase} timed out after {timeout}s; check the frame callback") from error

    def _render(self, header, payload):
        if self.wait_for_lift:
            self.wait_for_lift = self.held
            header[3] = 0
        self.socket.sendall((" ".join(map(str, header)) + "\n").encode("ascii"))
        if payload:
            self.socket.sendall(payload)
        meta = self.message()
        size = meta["bytes"]
        if "raster" in self.app:
            w, h = self.app["raster"]
            if not (min(w, h) == 540 and max(w, h) <= 2160 and size == 2*w*h):
                raise RuntimeError("Invalid standalone raster")
        elif not MAP <= size <= MAP + COUNT * BLOCK:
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
        def rows():
            for y in range(HEIGHT):
                first = y // TILE * (WIDTH // TILE)
                offset = y % TILE * TILE * 2
                yield b"".join(tile[offset:offset+TILE*2] for tile in self.tiles[first:first+WIDTH//TILE])
        return png(WIDTH, HEIGHT, rows())


def png(width, height, rows):
    def chunk(kind, payload):
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload)))
    palette = [bytes([(p >> 11)*255//31, ((p >> 5) & 63)*255//63, (p & 31)*255//31])
               for p in range(65536)]
    raw = bytearray()
    for row in rows:
        raw.append(0)
        raw.extend(b"".join(palette[n] for n in struct.unpack(f"<{width}H", row)))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def frame_input(dt, touch, remote, live, controls):
    return [dt, *touch, int(remote), int(live), -2 if live else -1, -1, *(controls[k] for k in KEYS)]


def check_frame(meta, where):
    if meta["invalid_sample"]:
        raise ValueError(f"{where}: fcm_observe needs up to 48 unique names of 1–255 bytes")
    if meta["overflow"]:
        raise RuntimeError(f"{where} exceeded FCM_STAGE_REGIONS or FCM_STAGE_ID_MAX")


def valid_outputs(outputs):
    if not isinstance(outputs, dict) or set(outputs) != set(KEYS) | {"state"}:
        return False
    for key, (low, high) in zip(KEYS, CONTROL_LIMITS):
        value = outputs[key]
        if not (type(value) is int or (key in ("speed", "scale") and type(value) is float)):
            return False
        if not low <= value <= high:
            return False
    samples = outputs["state"]
    return (isinstance(samples, dict) and len(samples) <= 48 and
            all(0 < len(name.encode()) <= 255 and "\0" not in name and
                type(v) is int and -(2**63) <= v < 2**63 for name, v in samples.items()))


def record(file, values, meta, data):
    # Capture exact single-precision host samples; playback never samples the OS.
    values[6:8] = [meta["cpu"], meta["ram"]]
    # A button may only change the *next* frame. Check its output before the
    # next recorded input can mask a missed event. Keep existing input offsets.
    outputs = {k: meta[k] for k in KEYS}
    outputs["state"] = meta.get("observations", {})
    if not valid_outputs(outputs):
        raise ValueError("Cannot record scene controls: use theme 0–4 and speed and scale from 0.01 to 100")
    print(json.dumps([values, zlib.crc32(data), outputs], separators=(",", ":")), file=file, flush=True)


def replay(file, worker=Worker, *, with_outputs=False):
    # Contact 2 cancels capture without dispatching a release (e.g. a lost tab).
    limits = [(0, 86400), (0, WIDTH-1), (0, HEIGHT-1), (0, 2), (0, 1), (0, 1),
              (-1, 1), (-1, 1), *CONTROL_LIMITS]
    fields = None
    with file.open() as stream:
        for n, line in enumerate(stream, 1):
            try:
                item = project.parse_json(line)
            except ValueError as error:
                raise ValueError(f"{file}: invalid JSON at frame {n}: {error}") from error
            if not (isinstance(item, list) and len(item) in (2, 3) and isinstance(item[0], list)):
                raise ValueError(f"Invalid recording at frame {n}")
            if fields is None:
                fields = len(item)
                if fields == 2 and with_outputs:
                    print("Legacy recording: checking pixels only. Record again to check control outputs.",
                          file=sys.stderr)
            outputs = item[2] if len(item) == 3 else None
            if len(item) != fields or (fields == 3 and not valid_outputs(outputs)):
                raise ValueError(f"Invalid recorded controls at frame {n}")
            values = item[0]
            if not (len(values) >= len(limits) and worker.valid_extra(values[len(limits):])
                    and type(item[1]) is int and 0 <= item[1] < 2**32
                    and all(type(v) in (int, float) and lo <= v <= hi
                            for v, (lo, hi) in zip(values, limits))
                    and all(type(values[k]) is int for k in (1, 2, 3, 4, 5, 8, 11, 12))):
                raise ValueError(f"Invalid recording at frame {n}")
            yield (values, item[1], outputs) if with_outputs else item[:2]


def check_outputs(meta, expected, where):
    for key, value in expected.items():
        if key == "state":
            if not isinstance(value, dict) or not all(type(v) in (int, bool) for v in value.values()):
                raise ValueError(f"{where}: state must map observed names to integers")
            for name, wanted in value.items():
                actual = meta["observations"].get(name)
                if actual != wanted:
                    raise ValueError(f"{where}: expected state.{name}={wanted}, got {actual}")
            continue
        if key in ("scale", "speed"):
            if type(value) not in (int, float) or not MIN_FACTOR <= value <= 100:
                raise ValueError(f"{where}: {key} must be a number from 0.01 to 100")
            # Compare at the precision used by FcmStage, without an epsilon
            # that would hide a change by one representable float.
            matches = struct.pack("f", meta[key]) == struct.pack("f", value)
        else:
            if key == "theme" and (type(value) is not int or not 0 <= value <= 4):
                raise ValueError(f"{where}: theme must be an integer from 0 to 4")
            if key in ("paused", "inspect") and (type(value) not in (int, bool) or value not in (0, 1)):
                raise ValueError(f"{where}: {key} must be true or false")
            matches = meta.get(key) == value
        if not matches:
            raise ValueError(f"{where}: expected {key}={value}, got {meta.get(key)}")


def scenario(path, frame, bounds):
    """Each step sees the previous frame's actual output."""
    try:
        steps = project.parse_json(path.read_text())
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    if not isinstance(steps, list) or not steps:
        raise ValueError(f"{path}: expected a nonempty JSON array of steps")
    meta = frame((0, 0, 0))
    for i, step in enumerate(steps, 1):
        where = f"{path}: step {i}"
        if not isinstance(step, dict) or not step or set(step) - {"tap", "drag", "frames", "expect"}:
            raise ValueError(f"{where}: use tap, drag, frames or expect")
        if "tap" in step and "drag" in step:
            raise ValueError(f"{where}: use either tap or drag")
        if "tap" in step or "drag" in step:
            points = step.get("drag", [step.get("tap")])
            if not isinstance(points, list) or len(points) < (2 if "drag" in step else 1):
                raise ValueError(f"{where}: drag needs at least two points")
            for index, point in enumerate(points):
                target = point if index == 0 and isinstance(point, str) else None
                if isinstance(point, str):
                    regions = [r["rect"] for r in meta["regions"] if r["id"] == point and r["rect"][2]]
                    if len(regions) != 1:
                        raise ValueError(f"{where}: expected one interactive region {point!r}, found {len(regions)}")
                    x, y, w, h = regions[0]
                    point = [x + w//2, y + h//2]
                if not (isinstance(point, list) and len(point) == 2 and
                        all(type(p) is int and 0 <= p < limit for p, limit in zip(point, bounds))):
                    raise ValueError(f"{where}: expected a region name or [x, y] inside the scene")
                meta = frame((*point, 1))
                if target is not None and meta["capture"] != target:
                    raise ValueError(f"{where}: expected {target!r} to capture the press, "
                                     f"got {meta['capture']!r}; check region order and layout")
            meta = frame((*point, 0))
        frames = step.get("frames", 0)
        if type(frames) is not int or frames < 0:
            raise ValueError(f"{where}: frames must be a nonnegative integer")
        for _ in range(frames):
            meta = frame((0, 0, 0))
        expected = step.get("expect", {})
        if not isinstance(expected, dict) or set(expected) - set(KEYS) - {"regions", "state"}:
            raise ValueError(f"{where}: expect accepts {', '.join(KEYS)}, state and regions")
        regions = expected.pop("regions", [])
        if not isinstance(regions, list) or not all(isinstance(r, str) for r in regions):
            raise ValueError(f"{where}: expected a list of region names")
        for name in regions:
            if not any(r["id"] == name for r in meta["regions"]):
                raise ValueError(f"{where}: missing region {name!r}")
        check_outputs(meta, expected, where)


def check_png_path(args):
    """A repeated export may replace its own PNG, never a project input."""
    out = args.out
    config = project.load(args.app)
    inputs = [args.app, *config.sources, args.record, args.replay, args.scenario]
    if config.application and config.application.icon:
        inputs.append(args.app.parent / config.application.icon)
    if out.is_symlink() or any(out.resolve() == p.resolve() or
                               (out.exists() and p.exists() and out.samefile(p)) for p in inputs if p):
        raise ValueError(f"Choose a separate PNG path for --out: {out}")
    if out.exists():
        if not out.is_file() or out.stat().st_nlink != 1:
            raise ValueError(f"Refusing to replace a linked or non-regular file: {out}")
        with out.open("rb") as stream:
            if stream.read(8) != b"\x89PNG\r\n\x1a\n":
                raise ValueError(f"Refusing to replace a non-PNG file: {out}")


def test(args, program, worker_type=Worker):
    if args.viewport and (args.replay or args.record):
        raise ValueError("Recordings use the 1200 × 540 Studio grid; omit --viewport for record or replay")
    if args.record and args.replay:
        raise ValueError("Use --record with --frames or --scenario")
    if args.out:
        check_png_path(args)
    compile_app(args.app, program, adapter=worker_type.adapter, viewport=args.viewport)
    screen = Screen()
    raster = None
    count = total = 0
    controls = DEFAULTS.copy()

    def draw(values, expected=None, outputs=None):
        nonlocal count, total, raster
        count += 1
        meta, data = worker.frame(values)
        check_frame(meta, f"Frame {count}")
        if outputs is not None:
            check_outputs(meta, outputs, f"Frame {count} differs from the recording")
        if expected is not None and zlib.crc32(data) != expected:
            raise RuntimeError(f"Frame {count} differs from the recording")
        controls.update({k: meta[k] for k in KEYS})
        if trace:
            record(trace, values, meta, data)
        if args.viewport:
            raster = data
        else:
            screen.update(data)
        total += meta["ns"]
        return meta

    def frame(touch):
        dt = 1/60
        if args.viewport:
            dt = worker.app["period_ns"] * 1e-9 if count else 0
        return draw(frame_input(dt, touch, False, False, controls))

    with ExitStack() as stack:
        worker = worker_type(program)
        stack.callback(worker.close)
        # A replay may carry the original live input bit. It still runs offline.
        worker.live = False
        trace = None
        if args.record:
            if os.path.lexists(args.record):
                raise ValueError(f"File exists: {args.record}. Choose a new recording path")
            # A failed assertion must never leave a partial, passing baseline.
            temp = stack.enter_context(tempfile.TemporaryDirectory(dir=args.record.parent))
            path = Path(temp) / "trace.jsonl"
            trace = stack.enter_context(path.open("x"))
        bounds = worker.app.get("raster", (WIDTH, HEIGHT))
        if args.replay:
            for item in replay(args.replay, worker_type, with_outputs=True):
                draw(*item)
        elif args.scenario:
            scenario(args.scenario, frame, bounds)
        else:
            for _ in range(args.frames):
                frame((0, 0, 0))
        if not count:
            raise ValueError("No frames to render")
        if args.out:
            if raster is not None:
                stride = bounds[0]*2
                rows = (raster[i:i+stride] for i in range(0, len(raster), stride))
                image = png(*bounds, rows)
            else:
                image = screen.png()
            with tempfile.TemporaryDirectory(dir=args.out.parent) as directory:
                staged = Path(directory) / "frame.png"
                staged.write_bytes(image)
                check_png_path(args)
                staged.replace(args.out)
        if trace:
            trace.close()
            os.link(path, args.record)
        size = f" / {bounds[0]} × {bounds[1]}" if args.viewport else ""
        print(f"PASS: {worker.app['name']} / {count} frames{size} / {total/count/1e6:.2f} ms mean C draw")
