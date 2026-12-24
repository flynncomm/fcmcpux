"""macOS build regression. Run after `make check desktop-tests`.

Use local Git objects exclusively. Keep the private workspace, including
unpublished fetch attempts, configuration switches and both clean controls.
"""
import hashlib
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

assert __debug__
root = Path(__file__).resolve().parents[1]
work = Path(sys.argv[1]).resolve()
work.mkdir(parents=True)
for name in ("Makefile", ".gitignore", "README.md", "NOTICE.md"):
    shutil.copy2(root / name, work / name)
for name in ("include", "src", "examples", "tests", "assets", "tools"):
    shutil.copytree(root / name, work / name)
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
artifacts = ("row.o", "libfcmcpux.a", "libvterm.a", "libfcmcpux_terminal.a",
             "libraylib.a", "preview", "terminal", "test-consumer", "test-terminal")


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
    for src, target in ((paths[0] / "LICENSE.md", "clay.LICENSE"),
                        (paths[1] / "LICENSE", "raylib.LICENSE"),
                        (paths[1] / "src/external/glfw/LICENSE.md", "glfw.LICENSE"),
                        (paths[2] / "LICENSE", "libvterm.LICENSE")):
        assert sha(work / src) == sha(build / target)
    for face in (work / "assets/fonts").iterdir():
        assert sha(face) == sha(build / "fonts" / face.name)
    before = {p: p.stat().st_mtime_ns for p in build.rglob("*") if p.is_file()}
    again = run("make", "-j6", "CFLAGS=" + flags, "desktop-tests")
    assert " -c " not in again and before == {
        p: p.stat().st_mtime_ns for p in build.rglob("*") if p.is_file()}
    hashes = {f: sha(build / f) for f in artifacts}
    print("verified", name, hashes, flush=True)
    shutil.copytree(build, work / name, ignore=shutil.ignore_patterns("previous.*"))
    return hashes


clay, ray, vt = paths
(work / clay).mkdir(parents=True)
run("make", "verify-clay", settings=dict(env, GIT_ALLOW_PROTOCOL="none"), fails=True)
attempt, = (work / ".deps").glob("clay-*.attempt.*")
assert attempt.is_dir() and not (work / clay).exists()
default = trial("normal", "-O2")
assert attempt.is_dir()
for path in paths:
    assert run("git", "-C", path, "rev-parse", "HEAD").strip() == path.name.split("-")[-1]

# A touched, byte-identical source must still invalidate the right targets.
for path, target in ((ray / "src/rcore.c", "ray-rcore.o"),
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

header = work / clay / "clay.h"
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
