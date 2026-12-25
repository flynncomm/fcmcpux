"""macOS build regression. Run after `make check desktop-tests`.

Use local Git objects exclusively. Keep the private workspace, including
unpublished fetch attempts, configuration switches and both clean controls.
"""
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

if not __debug__:
    sys.exit("Build tests require Python assertions")
root = Path(__file__).resolve().parents[1]
work = Path(sys.argv[1]).resolve()
work.mkdir(parents=True)
for name in ("Makefile", ".gitignore", "README.md", "NOTICE.md", "LICENSE", "fcm"):
    shutil.copy2(root / name, work / name)
for name in ("include", "src", "examples", "tests", "assets", "tools"):
    # A developer's ESP-IDF build and downloaded managed components can
    # dwarf the repository and are unrelated to the offline host matrix.
    ignore = shutil.ignore_patterns("build*", "managed_components", "sdkconfig", "sdkconfig.old")
    shutil.copytree(root / name, work / name, ignore=ignore if name == "examples" else None)
mirrors = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else root / ".deps"
remotes = ("nicbarker/clay", "raysan5/raylib", "neovim/libvterm")
env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1",
           GIT_ALLOW_PROTOCOL="file", GIT_CONFIG_COUNT=str(len(remotes)),
           GIT_TERMINAL_PROMPT="0", MAKEFLAGS="")
paths = []
for i, repo in enumerate(remotes):
    name = repo.split("/")[1]
    pin = next(line.split()[-1] for line in (root / "Makefile").read_text().splitlines()
               if line.startswith(("VTERM" if name == "libvterm" else name.upper()) + "_REV :="))
    paths.append(Path(".deps") / f"{name}-{pin}")
    env[f"GIT_CONFIG_KEY_{i}"] = f"url.{(mirrors / paths[-1].name).as_uri()}.insteadOf"
    env[f"GIT_CONFIG_VALUE_{i}"] = f"https://github.com/{repo}.git"


def run(*args, fails=False, settings=env):
    print("+", *args, flush=True)
    proc = subprocess.run(args, cwd=work, env=settings, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, timeout=240)
    print(proc.stdout, end="", flush=True)
    assert bool(proc.returncode) == fails, proc.returncode
    return proc.stdout


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


build = work / "build"
artifacts = ("row.o", "display.o", "test-display", "canvas.o", "stage.o", "test-canvas",
             "libfcmcpux.a", "libvterm.a", "libfcmcpux_terminal.a",
             "libraylib.a", "preview", "terminal", "btop-host", "test-consumer", "test-terminal")


def trial(name, flags):
    run("make", "-j4", "CFLAGS=" + flags, "check", "desktop-tests")
    assert len(list(build.glob(".config-*"))) == 1
    # Clay ships an unrelated tracked wasm/clay.o in its Odin binding.
    for path in paths:
        assert not run("git", "-C", path, "ls-files", "--others", "--", "*.o", "*.a")
        run("git", "-C", path, "diff", "--exit-code", "HEAD", "--")
    neon = "umaxv" in run("otool", "-tv", "build/row.o")
    if platform.machine() == "arm64":
        assert neon == ("FCM_NO_NEON" not in flags), (name, flags)
    assert ("libclang_rt.asan" in run("otool", "-L", "build/terminal")) == ("-fsanitize" in flags)
    for src, target in (("LICENSE", "LICENSE"), ("NOTICE.md", "NOTICE.md"),
                        (paths[0] / "LICENSE.md", "clay.LICENSE"),
                        (paths[1] / "LICENSE", "raylib.LICENSE"),
                        (paths[1] / "src/external/glfw/LICENSE.md", "glfw.LICENSE"),
                        (paths[2] / "LICENSE", "libvterm.LICENSE")):
        assert sha(work / src) == sha(build / target)
    for face in (work / "assets/fonts").iterdir():
        assert sha(face) == sha(build / "fonts" / face.name)
    notices = (build / "raylib-third-party.txt").read_text()
    for author in ("Khronos Group", "Sean Barrett", "Dominic Szablewski", "Micha Mettke",
                   "Johannes Kuhlmann", "Serge A. Zaitsev", "Sam Lantinga"):
        assert author in notices
    # Account for the external includes actually compiled into this archive.
    for dep in build.glob("ray-*.d"):
        for path in dep.read_text().replace("\\\n", " ").splitlines()[0].split():
            if "/external/" in path and "/external/glfw/" not in path:
                assert "external/" + Path(path).name in notices, path
    before = {p: p.stat().st_mtime_ns for p in build.rglob("*") if p.is_file()}
    again = run("make", "-j6", "CFLAGS=" + flags, "desktop-tests")
    assert " -c " not in again and before == {
        p: p.stat().st_mtime_ns for p in build.rglob("*") if p.is_file()}
    hashes = {f: sha(build / f) for f in artifacts}
    print("verified", name, hashes, flush=True)
    shutil.copytree(build, work / name, ignore=shutil.ignore_patterns("previous.*"))
    return hashes


clay, ray, vt = paths
assert "doctor-json" in run("make", "CC=false", "help")
preflight = json.loads(run("make", "doctor-json"))
assert preflight["ok"] and not (work / ".deps").exists()
assert sum(c.get("cached") is False for c in preflight["checks"]) == 3
assert not json.loads(run("make", "CC=false", "doctor-json", fails=True).splitlines()[0])["ok"]
run("make", "-j4", "test-display", "test-canvas", "demo-display", "display-kit",
    settings=dict(env, GIT_ALLOW_PROTOCOL="none"))
assert not (work / ".deps").exists()
for name in ("remote", "capture", "overlay"):
    assert (build / f"{name}.ppm").stat().st_size == 800 * 480 * 3 + 15
assert (build / "s3.ppm").stat().st_size == 368 * 448 * 3 + 15
(work / clay).mkdir(parents=True)
run("make", "verify-clay", settings=dict(env, GIT_ALLOW_PROTOCOL="none"), fails=True)
attempt, = (work / ".deps").glob("clay-*.attempt.*")
assert attempt.is_dir() and not (work / clay).exists()
default = trial("normal", "-O2")
run("make", "-j4", "new", "APP=My console")
run("make", "-C", "My console", "check")
run("make", "update", "APP=My console")
run("make", "new", "APP=My console", fails=True)
assert attempt.is_dir()
for path in paths:
    assert run("git", "-C", path, "rev-parse", "HEAD").strip() == path.name.split("-")[-1]

# All changes below are confined to the matrix's private, file-only clones.
header = work / clay / "clay.h"
original = header.read_bytes()
for flag in ("assume-unchanged", "skip-worktree"):
    run("git", "-C", clay, "update-index", "--" + flag, "clay.h")
    header.write_bytes(b" " + original[1:])
    assert "Unverified dependency" in run("make", "verify-clay", fails=True)
    assert not json.loads(run("make", "doctor-json", fails=True).splitlines()[0])["ok"]
    assert header.read_bytes() != original
    header.write_bytes(original)
    run("git", "-C", clay, "update-index", "--no-" + flag, "clay.h")
exclude = work / clay / ".git/info/exclude"
with exclude.open("a") as f:
    f.write("\nprivate-fixture.*\n")
for suffix in ("hpp", "a", "inc"):
    extra = work / clay / ("private-fixture." + suffix)
    extra.write_bytes(b"unexpected")
    assert "Unverified dependency" in run("make", "verify-clay", fails=True)
    extra.unlink()
real = work / "preserved-clay"
(work / clay).rename(real)
(work / clay).symlink_to(real, target_is_directory=True)
assert "Unverified dependency" in run("make", "verify-clay", fails=True)
(work / clay).unlink()
publishers = [subprocess.Popen(["make", "verify-clay"], cwd=work, env=env) for _ in range(2)]
assert [p.wait(timeout=60) for p in publishers] == [0, 0]
assert list((work / ".deps").glob("clay-*.attempt.*")) == [attempt]
run("make", "verify-clay")
print("PASS: hidden index edits, ignored extras and linked checkouts rejected; concurrent fetches")

# Fail before or during publication. Existing files must remain usable.
marker, = build.glob(".config-*")
run("make", "CC=false", "build/row.o", fails=True)
assert marker.exists() and sha(build / "row.o") == default["row.o"]
for src, result in (("src/row.c", ("row.o", "row.d")),
                    ("tools/vterm/pen.c.patch", ("vterm/pen.c",))):
    source = work / src
    old = source.read_bytes()
    before = [sha(build / name) for name in result]
    source.write_bytes(b"#error stopped\n" if src.endswith(".c") else
                       b"--- a/pen.c\n+++ b/pen.c\n@@ -1 +1 @@\n-no such line\n+bad\n")
    run("make", "build/" + result[0], fails=True)
    assert before == [sha(build / name) for name in result]
    source.write_bytes(old)
for name, args in (("preview", ["link", "build/preview.o"]),
                   ("libfcmcpux.a", ["archive", "build/row.o", "build/row.o"])):
    before = sha(build / (name + ".inputs"))
    run("sh", "tools/produce.sh", "build/" + name, *args, "sh", "-c",
        'echo partial > "$1"; exit 1', fails=True)
    assert sha(build / name) == default[name] and sha(build / (name + ".inputs")) == before
assert not list(build.rglob("*.tmp.*"))
shutil.copyfile(build / "row.o", build / "obsolete.o")
run("ar", "rcs", "build/libfcmcpux.a", "build/obsolete.o")
assert "obsolete.o" in run("ar", "t", "build/libfcmcpux.a")
run("make", "-j4", "desktop-tests")
assert "obsolete.o" not in run("ar", "t", "build/libfcmcpux.a")
for sidecar in ("row.d", "libfcmcpux.a.inputs", "preview.inputs"):
    (build / sidecar).unlink()
    run("make", "-j4", "build/preview")
    assert (build / sidecar).stat().st_size
assert {f: sha(build / f) for f in artifacts} == default
print("PASS: tool failures preserve outputs; stale archive members and missing dependencies repaired")

# A touched, byte-identical source must still invalidate the right targets.
for path, target in ((Path("include/fcmcpux_display.h"), "display.o"),
                      (Path("include/fcmcpux_canvas.h"), "canvas.o"),
                      (Path("include/fcmcpux_stage.h"), "stage.o"),
                      (Path("LICENSE"), "LICENSE"),
                     (ray / "src/rcore.c", "ray-rcore.o"),
                     (ray / "src/config.h", "ray-rcore.o"),
                     (ray / "src/rlgl.h", "surface.o"),
                      (ray / "src/external/glfw/include/GLFW/glfw3.h", "input.o"),
                      (ray / "src/rglfw.c", "ray-rglfw.o"),
                      (ray / "src/external/glfw/src/cocoa_window.m", "ray-rglfw.o"),
                      (Path("tools/glfw/cocoa_window.m.patch"), "ray-rglfw.o"),
                      (Path("examples/composition.h"), "type.o"),
                     (vt / "LICENSE", "libvterm.LICENSE"),
                     (ray / "LICENSE", "raylib.LICENSE"),
                     (ray / "src/external/glfw/LICENSE.md", "glfw.LICENSE"),
                     (clay / "LICENSE.md", "clay.LICENSE"),
                     (Path("assets/grid/flynn-logo.png"), "grid/flynn-logo.png"),
                     (Path("assets/fonts/Share-Regular.ttf"), "fonts/Share-Regular.ttf"),
                     (Path("assets/fonts/ShareTech-Regular.ttf"), "fonts/ShareTech-Regular.ttf"),
                     (Path("assets/fonts/ShareTechMono-Regular.ttf"), "fonts/ShareTechMono-Regular.ttf"),
                     (Path("assets/fonts/ShareTech-OFL.txt"), "fonts/ShareTech-OFL.txt"),
                     (Path("tools/vterm/pen.c.patch"), "vt-pen.o"),
                      (Path("tools/vterm/parser.c.patch"), "vt-parser.o"),
                      (Path("tools/vterm/encoding.c.patch"), "vt-encoding.o"),
                      (Path("tools/notices.py"), "raylib-third-party.txt"),
                     (Path("tools/vterm/vterm_internal.h.patch"), "vt-encoding.o"),
                     (vt / "src/keyboard.c", "vt-keyboard.o"),
                     (clay / "clay.h", "layout.o")):
    previous = (build / target).stat().st_mtime_ns
    (work / path).touch()
    run("make", "-j4", "desktop-tests")
    assert (build / target).stat().st_mtime_ns > previous, path
    print("invalidated", path, target)
assert {f: sha(build / f) for f in artifacts} == default

# Simulate stopping after one object. A subsequent make has to propagate
# nanosecond differences through the archive to the executable.
chain = [build / f for f in ("preview", "libfcmcpux.a", "row.o")]
stamp = chain[0].stat().st_mtime_ns
for i, path in enumerate(chain):
    os.utime(path, ns=(stamp, stamp - 2 + i))
before = [p.stat().st_mtime_ns for p in chain]
assert before[0] < before[1] < before[2]
run("make", "-j4", "build/preview")
after = [p.stat().st_mtime_ns for p in chain]
assert after[0] > before[0] and after[1] > before[1] and after[2] == before[2]
assert {f: sha(build / f) for f in artifacts} == default
run("make", "-j4", "build/preview")
assert [p.stat().st_mtime_ns for p in chain] == after
print("partial rebuild", before, after)

with header.open("a") as out:
    out.write("\n/* intentional private fixture drift */\n")
bad = sha(header)
assert "Unverified dependency" in run("make", "-j4", "all", fails=True)
assert sha(header) == bad
header.rename(work / "drift.h")
with header.open("xb") as out:
    subprocess.run(["git", "-C", clay, "show", "HEAD:clay.h"], cwd=work, env=env, stdout=out, check=True)
assert "Unverified dependency" in run("sh", "tools/fetch.sh", remotes[0], "0" * 40, clay, fails=True)

portable = trial("portable", "-O2 -DFCM_NO_NEON")
if platform.machine() == "arm64":
    assert default["row.o"] != portable["row.o"]
san = "-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
sanitized = trial("sanitized", san)
assert sanitized["terminal"] != default["terminal"]
assert trial("normal-again", "-O2") == default
run("make", "CFLAGS=-O2 -DFCM_NO_NEON", "build/row.o")
assert sha(build / "row.o") == portable["row.o"] and not (build / "terminal").exists()
run("make", "-j4", "desktop-tests")
assert sha(build / "row.o") == default["row.o"] and sha(build / "terminal") == default["terminal"]
for name, flags, want in (("fresh-portable", "-O2 -DFCM_NO_NEON", portable),
                          ("fresh-sanitized", san, sanitized)):
    build.rename(work / ("before-" + name))
    assert trial(name, flags) == want
print("PASS: file-only recovery, checkout verification, drift refusal, space in project path, "
      "header/source/license invalidation, no-op, normal, portable and sanitizer equivalence")
