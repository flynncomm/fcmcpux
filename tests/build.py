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
import tarfile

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


def restore(path, data):
    # Simulate restoring a file from an older checkout, even on a fast build.
    path.write_bytes(data)
    os.utime(path, (1, 1))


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
assert json.loads(run("make", "CC=xcrun clang", "doctor-json"))["ok"]
run("./fcm", "new", "Wrapped CC")
assert "PASS: Meter" in run("./fcm", "test", "--app", "Wrapped CC", settings=dict(env, CC="xcrun clang"))
run("make", "-j4", "test-display", "test-canvas", "demo-display", "display-kit",
    settings=dict(env, GIT_ALLOW_PROTOCOL="none"))
assert not (work / ".deps").exists()
for name in ("remote", "capture", "overlay"):
    assert (build / f"{name}.ppm").stat().st_size == 800 * 480 * 3 + 15
assert (build / "s3.ppm").stat().st_size == 368 * 448 * 3 + 15
# Make must track the list itself, including backdated removals and restores.
descriptor = work / "examples/observatory/fcm.json"
original = descriptor.read_bytes()
project = json.loads(original)
inputs = build / "test-canvas.inputs"
linked = inputs.read_bytes()
assert b"build/obs-preferences.o\n" in linked
project["sources"].remove("preferences.c")
restore(descriptor, json.dumps(project).encode())
run("make", "build/test-canvas")
assert inputs.read_bytes() == linked.replace(b"build/obs-preferences.o\n", b"")
restore(descriptor, b"{")
run("make", "test-display")
for goal in ("build/test-canvas", "strict"):
    assert "Cannot load the bundled Observatory" in run("make", "-j4", goal, fails=True)
restore(descriptor, original)
run("make", "test-canvas")
assert inputs.read_bytes() == linked and not (work / ".deps").exists()
print("PASS: backdated Observatory source removal, invalid descriptor isolation and restoration")
(work / clay).mkdir(parents=True)
run("make", "verify-clay", settings=dict(env, GIT_ALLOW_PROTOCOL="none"), fails=True)
attempt, = (work / ".deps").glob("clay-*.attempt.*")
assert attempt.is_dir() and not (work / clay).exists()
default = trial("normal", "-O2")
assert not list((work / ".deps").glob("fcmcpvterm-*"))
for flag in ("CPPFLAGS=-DFCM_CANVAS_2X", "CFLAGS=-O2 -DFCM_CANVAS_LOGICAL_HEIGHT=540 -DFCM_CANVAS_LOGICAL_WIDTH=1200"):
    assert "standard 1:1 canvas" in run("make", "BUILD=variant", flag, "sdk-profile", fails=True)
    assert not (work / "variant/sdk").exists()
assert "standard 1:1 canvas" in run("make", "-j4", "BUILD=variant", "CPPFLAGS=-DFCM_CANVAS_2X",
                                    "package", fails=True)
assert not (work / "variant/fcmcpux-sdk.tar.gz").exists()
print("PASS: variant builds cannot publish a desktop SDK")
# Exercise the private engine's local-only import without requiring its source.
# A dirty worktree must stay untouched and ignored; a dirty cache must fail.
source = work / "Local engine"
run("git", "init", "-q", "--object-format=sha256", source)
(source / "LICENSE").write_text("pinned\n")
(source / "include").mkdir()
(source / "include/vterm.h").write_text('#define BASE 0\n#include "vterm_keycodes.h"\n')
(source / "include/vterm_keycodes.h").write_text("/* local fixture */\n")
(source / "src").mkdir()
fixture = ('#include "vterm_internal.h"\nint fixture = BASE + EXTRA + 0;\n'
           '#ifdef FCM_VTERM_COMPAT\nint fixed_rows = 1;\n#endif\n')
(source / "src/state.c").write_text(fixture)
internal = '#include "vterm.h"\n#define EXTRA 0\n'
(source / "src/vterm_internal.h").write_text(internal)
run("git", "-C", source, "add", "LICENSE", "include", "src")
run("git", "-C", source, "-c", "user.name=Test", "-c", "user.email=test@example.org",
    "commit", "-qm", "fixture")
pin = run("git", "-C", source, "rev-parse", "HEAD").strip()
(source / "LICENSE").write_text("uncommitted\n")
verify_local = ("make", "verify-fcmcpvterm", "FCMCPVTERM_REV=" + pin)
missing = "FCMCPVTERM=./missing"
assert "Set FCMCPVTERM" in run(*verify_local, missing, fails=True)
run(*verify_local, "FCMCPVTERM=" + str(source))
cached = work / ".deps" / ("fcmcpvterm-" + pin)
assert (cached / "LICENSE").read_text() == "pinned\n"
assert (source / "LICENSE").read_text() == "uncommitted\n"
run(*verify_local, missing)
patch = work / "tools/fcmcpvterm/state.c.patch"
header = patch.with_name("vterm_internal.h.patch")
public = patch.with_name("vterm.h.patch")
originals = {p: p.read_bytes() for p in (patch, header, public)}
objects = []
for value, extra, base in ((1, 10, 100), (2, 10, 100), (2, 20, 100), (2, 20, 200), (1, 10, 100)):
    restore(patch, (f"--- a/src/state.c\n+++ b/src/state.c\n@@ -2 +2 @@\n"
                    f"-int fixture = BASE + EXTRA + 0;\n+int fixture = BASE + EXTRA + {value};\n").encode())
    restore(header, (f"--- a/src/vterm_internal.h\n+++ b/src/vterm_internal.h\n@@ -2 +2 @@\n"
                     f"-#define EXTRA 0\n+#define EXTRA {extra}\n").encode())
    restore(public, (f"--- a/include/vterm.h\n+++ b/include/vterm.h\n@@ -1 +1 @@\n"
                     f"-#define BASE 0\n+#define BASE {base}\n").encode())
    run("make", "-j4", "BUILD=dev", "FCMCPVTERM_REV=" + pin, missing, "dev/fcmvt-state.o", "dev/compat-state.o")
    assert (work / "dev/fcmcpvterm/state.c").read_text() == fixture.replace("+ 0", f"+ {value}")
    assert (work / "dev/fcmcpvterm/vterm_internal.h").read_text() == internal.replace("EXTRA 0", f"EXTRA {extra}")
    assert (work / "dev/fcmcpvterm/vterm.h").read_text() == f'#define BASE {base}\n#include "vterm_keycodes.h"\n'
    assert (cached / "src/state.c").read_text() == fixture
    assert (cached / "src/vterm_internal.h").read_text() == internal
    assert (cached / "include/vterm.h").read_text() == '#define BASE 0\n#include "vterm_keycodes.h"\n'
    objects.append((sha(work / "dev/fcmvt-state.o"), sha(work / "dev/compat-state.o")))
assert objects[0] == objects[-1] and len({digest for pair in objects for digest in pair}) == 8
for path, data in originals.items():
    restore(path, data)
run("make", "-j4", "package")
protected = [build / name for name in (*artifacts, "libfcmcpux_sdk.a")]
protected.extend(build.glob("*.o"))
before = {p: p.stat().st_mtime_ns for p in protected}
retired = set(build.glob("previous.*"))
for suffix in (b"\n", b""):
    restore(patch, originals[patch] + suffix)
    assert " -c " not in run("make", "-j4", "package")
    assert before == {p: p.stat().st_mtime_ns for p in protected}
    assert set(build.glob("previous.*")) == retired
print("PASS: development patch edit and restore left shipping objects and binaries in place")
# Edit after compilation, before SDK assembly. No new digest can describe
# the existing library until Make has rebuilt its consumers.
shipping = work / "tools/vterm/pen.c.patch"
old = shipping.read_bytes()
restore(shipping, old + b"\n")
assert "changed during the build" in run("python3", "-B", "tools/sdk.py", "build", "build",
                                        "fixture", "", "pen.c", *paths, fails=True)
restore(shipping, old)
# Restored timestamps must not pair the current header with stale objects.
# Also try SDK assembly directly, as if the edit happened after compilation.
header = work / "include/fcmcpux_terminal.h"
original = header.read_bytes()
modified = original.replace(b"FCM_DEFAULT_BG = 32", b"FCM_DEFAULT_BG = 64")
assert original != modified
stamp = header.stat().st_mtime_ns
package = build / "fcmcpux-sdk.tar.gz"
baseline = sha(package)
unrelated = (build / "stage.o").stat().st_mtime_ns
for data in (modified, original):
    header.write_bytes(data)
    os.utime(header, ns=(stamp, stamp))
    assert "fcmcpux_terminal.h changed during the build" in run(
        "python3", "-B", "tools/sdk.py", "build", "build", "fixture", "", "pen.c", *paths, fails=True)
    # The loose dependency record now describes the new header, while
    # the library still contains the old member. Direct assembly must fail.
    run("make", "-j4", "build/terminal.o")
    assert "fcmcpux_terminal.h changed during the build" in run(
        "python3", "-B", "tools/sdk.py", "build", "build", "fixture", "", "pen.c", *paths, fails=True)
    run("make", "-j4", "package")
    assert (sha(package) == baseline) == (data == original)
    assert (build / "stage.o").stat().st_mtime_ns == unrelated
    run("tar", "-xzf", package)
    sdk = work / "fcmcpux-starter/fcmcpux"
    assert (sdk / "include" / header.name).read_bytes() == data
    run("cc", "-std=c11", "-I", sdk / "include", "tests/terminal.c", sdk / "lib/libfcmcpux.a",
        "-o", "header-test")
    assert "terminal checks, no PTY" in run("./header-test")
print("PASS: preserved header timestamps, packaged model and byte-identical restoration")


def packaged_model(name, expected):
    kit = work / name
    run("tar", "-xzf", kit / package.name, "-C", kit)
    extracted = kit / "fcmcpux-starter/fcmcpux"
    assert (extracted / "include" / header.name).read_bytes() == expected
    run("cc", "-std=c11", "-I", extracted / "include", "tests/terminal.c",
        extracted / "lib/libfcmcpux.a", "-o", "header-test")
    assert "terminal checks, no PTY" in run("./header-test")


for name, flags in (("absolute", '-I"' + str(header.parent) + '"'), ("system", "-isystem include"),
                    ("shadow", '-I"' + str(sdk / "include") + '"')):
    command = ("make", "-j4", "BUILD=" + name, "CPPFLAGS=" + flags, "package")
    if name != "shadow":
        run(*command)
        packaged_model(name, original)
    restore(header, modified)
    run(*command)
    packaged_model(name, modified)
    restore(header, original)
    run(*command)
    assert sha(work / name / package.name) == baseline
print("PASS: absolute, system and earlier SDK include paths; extracted terminal model")

# A quoted include can take precedence over -I. Reject a build using it.
assert "unexpected public header" in run("make", "BUILD=quoted",
    'CPPFLAGS=-iquote "' + str(sdk / "include") + '"', "quoted/terminal.o", fails=True)
assert "missing compiler dependencies" in run("make", "BUILD=omitted",
    "CPPFLAGS=-isystem omitted/public", "omitted/terminal.o", fails=True)
print("PASS: shadowed and omitted dependencies fail closed")

# A private header can change a wrapper's ABI without changing a public
# header or the union of patches reported by the engine objects.
other = work / "other"
other.mkdir()
for name in ("vterm.h", "vterm_internal.h", "vterm_keycodes.h"):
    (other / name).write_text('#error "competing engine header"\n')
run("make", "-j4", "BUILD=mixed", "CPPFLAGS=-Iother -iquote other", "package")
assert sha(work / "mixed" / package.name) == baseline
packaged_model("mixed", original)
run("make", "-C", "mixed/fcmcpux-starter", "check")
for obj in ("terminal", "vt-screen", "vt-state"):
    deps = (work / "mixed" / (obj + ".d")).read_text().replace("\\\n", " ").splitlines()[0].split()
    assert [d for d in deps if d.endswith("/vterm.h")] == ["mixed/vterm/vterm.h"]
    assert [d for d in deps if d.endswith("/vterm_keycodes.h")] == ["mixed/vterm/vterm_keycodes.h"]
# An explicitly included copy can override normal include search. Even an
# identical copy must fail: it is outside the patch/dependency records.
for name in ("vterm.h", "vterm_keycodes.h"):
    shutil.copyfile(build / "vterm" / name, other / name)
assert "unexpected engine header" in run("make", "BUILD=forced",
    "CPPFLAGS=-include other/vterm.h", "forced/terminal.o", fails=True)
assert "missing engine headers" in run("make", "BUILD=hidden",
    f"CPPFLAGS=-isystem hidden/vterm -isystem {vt}/include", "hidden/terminal.o", fails=True)
# Even if the regular header appears in the depfile, a forced system
# header can define its guard and supply the declarations instead.
shutil.copytree(other, work / "private/engine")
for name in ("vterm.h", "vterm_keycodes.h"):
    output = "guarded/terminal.o"
    assert "unexpected engine header" in run("make", "BUILD=guarded",
        "CPPFLAGS=-isystem private -include engine/" + name, output, fails=True)
    assert not (work / output).exists()
assert not (work / "forced/terminal.o").exists() and not (work / "hidden/terminal.o").exists()
# A stale archive record must be rejected independently of the loose objects.
record = build / "libfcmcpux_sdk.a.inputs"
saved = record.read_bytes()
digest = sha(build / "vterm/vterm.h").encode()
assert saved.count(digest) == 1
restore(record, saved.replace(digest, b"0"*64))
assert "engine headers for" in run("python3", "-B", "tools/sdk.py", "build", "build",
                                   "fixture", "", "pen.c", *paths, fails=True)
run("make", "-j4", "package")
assert sha(package) == baseline and digest in record.read_bytes()
print("PASS: competing engine paths, forced includes, omitted dependencies and stale archive records")

# Save a different original only during compilation; restore even the
# timestamp before the compiler wrapper returns. The compiler must use
# the same header copy as the build record and the extracted model.
(work / "edit.py").write_text("""
from pathlib import Path
import os, subprocess, sys
if "src/terminal.c" not in sys.argv:
    os.execvp("cc", ["cc", *sys.argv[1:]])
p = Path("include/fcmcpux_terminal.h")
original, stamp = p.read_bytes(), p.stat().st_mtime_ns
try:
    p.write_bytes(original.replace(b"FCM_DEFAULT_BG = 32", b"FCM_DEFAULT_BG = 64"))
    assert p.read_bytes() != original
    subprocess.run(["cc", *sys.argv[1:]], check=True)
    print("compiled during header edit")
finally:
    p.write_bytes(original)
    os.utime(p, ns=(stamp, stamp))
""")
command = ("make", "-j4", "BUILD=window", "CC=python3 edit.py", "package")
assert "compiled during header edit" in run(*command)
packaged_model("window", original)
assert " -c " not in run(*command)
packaged_model("window", original)
assert sha(work / "window" / package.name) == baseline
print("PASS: edit during compilation, no-op package and extracted model")

archive = build / "libfcmcpux_sdk.a"
saved = sha(archive)
restore(archive, (build / "libfcmcpux.a").read_bytes())
assert "libfcmcpux_sdk.a changed during the build" in run(
    "python3", "-B", "tools/sdk.py", "build", "build", "fixture", "", "pen.c", *paths, fails=True)
run("make", "-j4", "package")
assert sha(archive) == saved and sha(package) == baseline
print("PASS: partial builds and replaced archives cannot use a newer object's record")
run("git", "-C", cached, "update-index", "--skip-worktree", "LICENSE")
(cached / "LICENSE").write_text("edited\n")
assert "Unverified dependency" in run(*verify_local, missing, fails=True)
assert (cached / "LICENSE").read_text() == "edited\n"
print("PASS: optional local SHA-256 checkout, pinned worktree isolation and cache validation")

# Change one patch at a time with an old, fixed timestamp. The wrapper and
# the current patch hash alone cannot tell us which engine the archive links.
patch = work / "tools/glfw/cocoa_window.m.patch"
original = patch.read_bytes()
for label in (b"fixture", b"FCMCPUx"):
    restore(patch, original.replace(b"FCMCPUx", label))
    target = "cocoa/glfw/external/glfw/src/cocoa_window.m"
    run("make", "BUILD=cocoa", target)
    assert label + b": a composition" in (work / target).read_bytes()

patch = work / "tools/vterm/state.c.patch"
original = patch.read_bytes()
baseline = original.replace(b"+  state->lineinfo[state->pos.row].continuation = 0;",
                            b"+  state->lineinfo[state->pos.row].continuation = 1;")
assert baseline != original
packages = []
for data in (original, baseline, original):
    restore(patch, data)
    if packages:
        run("make", "-j4", "build/vt-state.o")
        names = " ".join(p.stem for p in patch.parent.glob("*.patch"))
        assert "terminal patches for" in run("python3", "-B", "tools/sdk.py", "build",
            "build", "fixture", "", names, *paths, fails=True)
    run("make", "-j4", "package")
    package = build / "fcmcpux-sdk.tar.gz"
    with tarfile.open(package) as tar:
        sdk = "fcmcpux-starter/fcmcpux/"
        info = json.load(tar.extractfile(sdk + "manifest.json"))
        assert info["terminal"]["patches_sha256"][patch.name] == sha(patch)
        library = tar.extractfile(sdk + info["archive"]).read()
        assert hashlib.sha256(library).hexdigest() == sha(build / "libfcmcpux_sdk.a")
    packages.append((sha(build / "vt-state.o"), sha(build / "libfcmcpux_sdk.a"), sha(package)))
for initial, changed, restored in zip(*packages):
    assert initial == restored != changed
run("make", "-j4", "desktop-tests", *("build/" + name for name in artifacts))
assert {f: sha(build / f) for f in artifacts} == default
print("PASS: backdated terminal, development and Cocoa patches invalidate generated sources and packages")
# Run the same preference bytes against a different catalog order. Keep
# this change confined to the matrix so the ordinary release test exercises
# exactly the catalog included in the APK.
catalog = work / "examples/observatory/catalog.inc"
old = catalog.read_bytes()
rows = old.splitlines(keepends=True)
first = rows.index(b"const SkyObject sky_objects[] = {\n") + 1
rows[first:first+2] = reversed(rows[first:first+2])
catalog.write_bytes(b"".join(rows))
assert "schema 1 Sky migration" in run(sys.executable, "-B", "tests/release.py")
catalog.write_bytes(old)
print("PASS: published Sky selection survives catalog reorder")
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
# A compiler wrapper may exit successfully but omit its dependency list.
before = sha(build / "row.d")
run("sh", "tools/produce.sh", "build/row.o", "compile", sys.executable, "-c",
    "import sys; open(sys.argv[-1], 'wb').write(b'incomplete')", fails=True)
assert sha(build / "row.o") == default["row.o"] and sha(build / "row.d") == before
# Exercise patch failure in a separate tree; it should preserve both
# the previous generated file and its applied input.
run("make", "BUILD=invalid", "invalid/vterm/pen.c")
for folder, src, result in (("build", "src/row.c", ("row.o", "row.d")),
                             ("invalid", "tools/vterm/pen.c.patch", ("vterm/pen.c", "vterm/pen.c.applied"))):
    source = work / src
    old = source.read_bytes()
    before = [sha(work / folder / name) for name in result]
    source.write_bytes(b"#error stopped\n" if src.endswith(".c") else
                       b"--- a/pen.c\n+++ b/pen.c\n@@ -1 +1 @@\n-no such line\n+bad\n")
    run("make", "BUILD=" + folder, folder + "/" + result[0], fails=True)
    assert before == [sha(work / folder / name) for name in result]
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
for sidecar in ("row.d", "libfcmcpux.a.inputs", "preview.inputs", "glfw/external/glfw/src/cocoa_window.m.applied"):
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
                      (vt / "include/vterm_keycodes.h", "terminal.o"),
                     (ray / "LICENSE", "raylib.LICENSE"),
                     (ray / "src/external/glfw/LICENSE.md", "glfw.LICENSE"),
                     (clay / "LICENSE.md", "clay.LICENSE"),
                     (Path("assets/grid/flynn-logo.png"), "grid/flynn-logo.png"),
                     (Path("assets/fonts/Share-Regular.ttf"), "fonts/Share-Regular.ttf"),
                     (Path("assets/fonts/ShareTech-Regular.ttf"), "fonts/ShareTech-Regular.ttf"),
                     (Path("assets/fonts/ShareTechMono-Regular.ttf"), "fonts/ShareTechMono-Regular.ttf"),
                     (Path("assets/fonts/ShareTech-OFL.txt"), "fonts/ShareTech-OFL.txt"),
                      *((p.relative_to(work), "vt-" + p.name.split(".")[0] + ".o"
                         if p.name.endswith(".c.patch") else "vt-encoding.o")
                        for p in sorted((work / "tools/vterm").glob("*.patch"))),
                      (Path("tools/notices.py"), "raylib-third-party.txt"),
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
