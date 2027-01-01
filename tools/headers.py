"""Keep the SDK archive and its compiler inputs together across partial builds."""
from hashlib import sha256
import json
from pathlib import Path
import shlex
import sys
import tempfile


HEADERS = ("fcmcpux.h", "fcmcpux_terminal.h", "fcmcpux_raylib.h", "fcmcpux_display.h",
           "fcmcpux_canvas.h", "fcmcpux_stage.h", "fcmcpux_app.h")
# -MMD can silently omit a header supplied as a system include. Require
# positive evidence for the public interfaces compiled into the SDK.
REQUIRED = {
    "layout.o": {"fcmcpux.h"},
    "row.o": {"fcmcpux.h"},
    "surface.o": {"fcmcpux_raylib.h", "fcmcpux.h"},
    "terminal.o": {"fcmcpux_terminal.h"},
    "display.o": {"fcmcpux_display.h"},
    "canvas.o": {"fcmcpux_canvas.h", "fcmcpux_display.h"},
    "stage.o": {"fcmcpux_stage.h", "fcmcpux_canvas.h", "fcmcpux_display.h"},
}
MARK = "# fcm-inputs "
ENGINE_API = {"vterm.h", "vterm_keycodes.h"}
ENGINE_HEADERS = ENGINE_API | {"vterm_internal.h"}


def prepare(directory):
    directory.mkdir(exist_ok=True)
    for name in HEADERS:
        data = (Path("include") / name).read_bytes()
        dest = directory / name
        if not dest.is_symlink() and dest.is_file() and dest.read_bytes() == data:
            continue
        with tempfile.TemporaryDirectory(dir=directory) as work:
            copy = Path(work) / name
            copy.write_bytes(data)
            copy.replace(dest)


def snapshot(directory=Path("include")):
    return {name: sha256((directory / name).read_bytes()).hexdigest() for name in HEADERS}


def dependencies(line, target):
    left, _, right = line.partition(":")
    files = [Path(p) for p in shlex.split(right)]
    if Path(left) != target or not files:
        raise ValueError(f"incomplete compiler dependencies for {target}")
    public = set()
    for path in files:
        if path.name in HEADERS:
            if path.resolve() != (target.parent / "public" / path.name).resolve():
                raise ValueError(f"{target}: unexpected public header {path}")
            public.add(path.name)
    missing = REQUIRED.get(target.name, set()) - public
    if missing:
        raise ValueError(f"{target}: missing compiler dependencies: {sorted(missing)}")
    return files, public


def engine_headers(target, files):
    """Check each translation unit. A union of patch names hides mixed ABIs."""
    name = target.name
    if name.startswith(("vt-", "terminal.", "test-allocation.", "parity.")):
        engine = "vterm"
    elif name.startswith(("fcmvt-", "compat-", "test-allocation-fcmcpvterm", "parity-compat.")):
        engine = "fcmcpvterm"
    else:
        return {}
    directory = target.parent / engine
    used = {}
    for path in files:
        if path.name in ENGINE_HEADERS:
            if path != directory / path.name:
                raise ValueError(f"{target}: unexpected engine header {path}")
            used[path.name] = sha256(path.read_bytes()).hexdigest()
    required = ENGINE_API if name.endswith("terminal.o") or name.startswith("test-allocation") else ENGINE_HEADERS
    if not required <= used.keys():
        raise ValueError(f"{target}: missing engine headers: {sorted(required - used.keys())}")
    return used


def applied(build, files):
    """Record only shipping patches included by this compiler invocation."""
    result = {}
    for path in files:
        if path.parent == build / "vterm":
            patch = path.with_name(path.name + ".applied")
            if patch.is_file():
                result[path.name + ".patch"] = sha256(patch.read_bytes()).hexdigest()
    return result


def record(target, depfile, output):
    lines = depfile.read_text().replace("\\\n", " ").splitlines()
    headers = snapshot(target.parent / "public")
    if target.suffix == ".o":
        files, used = dependencies(lines[0], target)
        engine = engine_headers(target, files)
        patches = applied(target.parent, files)
    else:
        # Record the headers at archive creation. A subsequent object-only
        # build can replace both an object and its .d file independently.
        used = set()
        engine = {}
        patches = {}
        objects = [Path(line) for line in lines if line.endswith(".o")]
        if not REQUIRED.keys() <= {obj.name for obj in objects}:
            raise ValueError(f"incomplete SDK inputs for {target}")
        for obj in objects:
            _, inputs = verify(obj, obj.with_suffix(".d"), obj.read_bytes(), headers)
            used.update(inputs["headers"])
            for name, digest in inputs["engine"].items():
                if engine.setdefault(name, digest) != digest:
                    raise ValueError(f"{name} changed during the build; rerun make")
            patches.update(inputs["patches"])
        if engine.keys() != ENGINE_HEADERS:
            raise ValueError(f"incomplete engine inputs for {target}")
    info = {"sha256": sha256(output.read_bytes()).hexdigest(),
            "patches": patches, "engine": engine,
            "headers": {name: headers[name] for name in sorted(used)}}
    with depfile.open("a") as f:
        f.write("\n" + MARK + json.dumps(info) + "\n")


def verify(target, depfile, data, headers):
    lines = depfile.read_text().replace("\\\n", " ").splitlines()
    if not lines or not lines[-1].startswith(MARK):
        raise ValueError(f"missing build record for {target}; rerun make")
    info = json.loads(lines[-1][len(MARK):])
    if not isinstance(info, dict) or not all(isinstance(info.get(key), dict) for key in ("headers", "patches")):
        raise ValueError(f"invalid build record for {target}; rerun make")
    if info["sha256"] != sha256(data).hexdigest():
        raise ValueError(f"{target} changed during the build; rerun make")
    if target.suffix == ".o":
        files, used = dependencies(lines[0], target)
        engine = engine_headers(target, files)
        if applied(target.parent, files) != info["patches"]:
            raise ValueError(f"patches for {target} changed during the build; rerun make")
        # Also track touches of the original headers, at nanosecond resolution.
        files.extend(Path("include") / name for name in used)
    else:
        files = [Path(line) for line in lines[:-1] if line]
        used = set().union(*REQUIRED.values())
        engine = {name: sha256((target.parent / "vterm" / name).read_bytes()).hexdigest()
                  for name in ENGINE_HEADERS}
    if info.get("engine") != engine:
        raise ValueError(f"engine headers for {target} changed during the build; rerun make")
    if not used <= info["headers"].keys():
        raise ValueError(f"incomplete build record for {target}; rerun make")
    for name, digest in info["headers"].items():
        if headers.get(name) != digest:
            raise ValueError(f"include/{name} changed during the build; rerun make")
    return files, info


if __name__ == "__main__":
    try:
        if sys.argv[1] == "prepare":
            prepare(Path(sys.argv[2]))
        else:
            record(*map(Path, sys.argv[2:]))
    except (OSError, ValueError, KeyError) as exc:
        sys.exit(f"FCMCPUx: {exc}")
