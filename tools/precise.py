"""Track applied patches and public headers and supplement Make 3.81 timestamps.

Only existing build products matter. Normal Make rules handle missing
files, new checkouts and edits crossing a second boundary. All project
paths in the compiler depfiles are relative to the working directory.
"""
from pathlib import Path
import sys
from headers import ENGINE_API, snapshot, verify

config, clay, raylib, engine, fcmcpvterm, *products = map(Path, sys.argv[1:])
build = config.parent
stale = set()
headers = snapshot()


def check(target, inputs):
    if not target.is_file():
        return
    stamp = target.stat().st_mtime_ns
    for path in inputs:
        if path in stale or not path.is_file() or path.stat().st_mtime_ns > stamp:
            stale.add(target)
            break


def patched(target, source, patch):
    check(target, [config, source, patch])
    if target.is_file() and target not in stale:
        applied = target.with_name(target.name + ".applied")
        if not applied.is_file() or applied.read_bytes() != patch.read_bytes():
            stale.add(target)


glfw = build / "glfw"
cocoa = Path("external/glfw/src/cocoa_window.m")
check(glfw / "rglfw.c", [config, raylib / "rglfw.c"])
patched(glfw / cocoa, raylib / cocoa, Path("tools/glfw/cocoa_window.m.patch"))
for name, checkout in (("vterm", engine), ("fcmcpvterm", fcmcpvterm)):
    for path in (build / name).glob("*"):
        if path.suffix not in (".c", ".h"):
            continue
        parent = "include" if path.name in ENGINE_API else "src"
        patch = Path("tools") / name / (path.name + ".patch")
        source = checkout / parent / path.name
        if patch.exists():
            patched(path, source, patch)
        else:
            check(path, [config, source])
check(build / "vterm-tests/harness.c", [config, engine / "t/harness.c",
                                      build / "vterm/vterm.h", build / "vterm/vterm_internal.h"])
check(build / "raylib-third-party.txt", [config, Path("tools/notices.py"), raylib / "raylib.h"])
for path in Path("assets").glob("*/*"):
    check(build / path.relative_to("assets"), [path])
for name, source in (("libvterm.LICENSE", engine / "LICENSE"),
                     ("fcmcpvterm.LICENSE", fcmcpvterm / "LICENSE"),
                     ("unicode.LICENSE", fcmcpvterm / "data/unicode/LICENSE"),
                     ("clay.LICENSE", clay / "LICENSE.md"),
                     ("raylib.LICENSE", raylib.parent / "LICENSE"),
                      ("glfw.LICENSE", raylib / "external/glfw/LICENSE.md"),
                      ("LICENSE", Path("LICENSE")),
                      ("NOTICE.md", Path("NOTICE.md"))):
    check(build / name, [source, config] if name.endswith(".LICENSE") else [source])
for obj in products:  # Objects, then archives, then programs (dependency order).
    link = obj.suffix != ".o"
    dep = Path(str(obj) + ".inputs") if link else obj.with_suffix(".d")
    if not obj.is_file():
        continue
    if not dep.is_file():
        stale.add(obj)
        continue
    if link and obj.name != "libfcmcpux_sdk.a":
        check(obj, map(Path, dep.read_text().splitlines()))
        continue
    try:
        files, _ = verify(obj, dep, obj.read_bytes(), headers)
    except (ValueError, KeyError, TypeError, FileNotFoundError):
        stale.add(obj)
        continue
    if obj.name in ("layout.o", "clay.o"):
        files.append(clay / "clay.h")
    check(obj, files)
print(*sorted(stale))
