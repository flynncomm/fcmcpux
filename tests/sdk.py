"""Exercise the delivered files as an offline consumer outside the checkout."""
from hashlib import sha256
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile


root = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1]).resolve()
archive = build / "fcmcpux-sdk.tar.gz"
env = dict(os.environ, MAKEFLAGS="", MFLAGS="", MAKELEVEL="0", GIT_ALLOW_PROTOCOL="none")


def run(*args, cwd=root, fails=False, settings=env):
    result = subprocess.run(args, cwd=cwd, env=settings, text=True, timeout=60,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if bool(result.returncode) != fails:
        sys.exit(f"{args} exited {result.returncode}:\n{result.stdout}")
    return result.stdout


def snapshot(directory):
    return {p.relative_to(directory): p.read_bytes() for p in directory.rglob("*") if p.is_file()}


def test(work):
    run("shasum", "-a", "256", "-c", archive.name + ".sha256", cwd=build)
    with tarfile.open(archive) as tar:
        for member in tar:
            parts = Path(member.name).parts
            assert member.isfile() and parts[0] == "fcmcpux-starter" and ".." not in parts
            assert member.uid == member.gid == member.mtime == 0
    run("tar", "-xzf", archive, cwd=work)
    app = work / "My console"
    (work / "fcmcpux-starter").rename(app)
    sdk = app / "fcmcpux"
    info = json.loads((sdk / "manifest.json").read_text())
    assert info["schema"] == 1 and info["project_license"] == "MIT"
    assert info["platform"] == "macOS" and info["minimum_macos"] and info["architectures"]
    assert set(info["dependencies"]) == {"clay", "raylib", "libvterm"}
    assert set(p.name for p in sdk.iterdir()) == {
        "include", "lib", "licenses", "manifest.json", "fcmcpux.mk", "SHA256SUMS"}
    assert set(p.name for p in (sdk / "licenses").iterdir()) == {
        "LICENSE", "NOTICE.md", "clay.LICENSE", "libvterm.LICENSE",
        "raylib.LICENSE", "glfw.LICENSE", "raylib-third-party.txt"}
    assert (sdk / "licenses/LICENSE").read_bytes() == (root / "LICENSE").read_bytes()
    assert set(p.name for p in (sdk / "include").iterdir()) == {
        "fcmcpux.h", "fcmcpux_raylib.h", "fcmcpux_terminal.h", "raylib.h"}
    assert snapshot(sdk) == snapshot(build / "sdk")
    tool = [sys.executable, "-B", root / "tools/sdk.py"]
    fresh = work / "Developer's copy"
    run(*tool, "new", build, fresh)
    assert snapshot(app) == snapshot(fresh)
    run(*tool, "new", build, fresh, fails=True)
    # A second archive has the same bytes even in a different build tree.
    shutil.copytree(sdk, work / "sdk")
    (work / "unrelated").write_text("must stay out")
    run(*tool, "package", work)
    assert (work / archive.name).read_bytes() == archive.read_bytes()

    assert "PASS:" in run("make", "bundle", cwd=app)
    bundle = work / "Moved Console.app"
    (app / "build/Console.app").rename(bundle)
    run("codesign", "--verify", "--strict", bundle)
    assert "PASS:" in run(bundle / "Contents/MacOS/console", "--check", cwd=work)
    assert snapshot(bundle / "Contents/Resources/licenses") == snapshot(sdk / "licenses")
    print("PASS: reproducible SDK package, offline starter and relocated signed app")

    # The link contract works without Make, pkg-config or private headers.
    inc, lib = sdk / info["include"], sdk / info["archive"]
    for compiler, language, standard in (("cc", "c", "c11"), ("c++", "c++", "c++17")):
        run(compiler, "-x", language, "-std=" + standard, "-pedantic-errors", "-I", inc,
            root / "tests/consumer.c", "-x", "none", lib, "-o", "consumer", cwd=work)
        assert "PASS:" in run("./consumer", cwd=work)
        assert "OpenGL" not in run("otool", "-L", "consumer", cwd=work)
    run("cc", "-Wall", "-Wextra", "-Werror", "-std=c11", "-I", inc, app / "main.c",
        lib, *info["graphics_ldflags"], "-o", "console", cwd=work)
    run("./console", "--check", cwd=work)
    print("PASS: standalone C11, C++17, headless linking and JSON build instructions")
    if shutil.which("pkg-config"):
        pc = dict(env, PKG_CONFIG_PATH=str(sdk / "lib/pkgconfig"))
        flags = run("pkg-config", "--cflags", "--libs", "fcmcpux", settings=pc)
        run("cc", app / "main.c", *shlex.split(flags), "-o", "pkg-console", cwd=work)
        run("./pkg-console", "--check", cwd=work)
        print("PASS: relocated pkg-config consumer")

    # Simulate an older, intact SDK in a customized application.
    main = fresh / "main.c"
    edited = main.read_text().replace("FCMCPUx is ready.", "My app.")
    main.write_text(edited)
    updated = fresh / "fcmcpux"
    manifest = updated / "manifest.json"
    sums = updated / "SHA256SUMS"
    previous = sha256(manifest.read_bytes()).hexdigest()
    manifest.write_text(json.dumps(dict(info, version="0.0.1")))
    sums.write_text(sums.read_text().replace(previous, sha256(manifest.read_bytes()).hexdigest()))
    run(*tool, "update", build, fresh)
    assert main.read_text() == edited and snapshot(updated) == snapshot(sdk)
    run("make", "check", cwd=fresh)
    extra = updated / "keep.txt"
    extra.write_text("local")
    run(*tool, "update", build, fresh, fails=True)
    assert extra.read_text() == "local"
    extra.unlink()
    extra.symlink_to(main)
    run(*tool, "update", build, fresh, fails=True)
    assert extra.is_symlink() and main.read_text() == edited
    extra.unlink()
    header = updated / "include/fcmcpux.h"
    header.write_text("local changes")
    run("make", "verify", cwd=fresh, fails=True)
    run(*tool, "update", build, fresh, fails=True)
    assert header.read_text() == "local changes" and main.read_text() == edited
    print("PASS: upgrade keeps application edits and rejects changed, extra and linked SDK files")


if not __debug__:
    sys.exit("SDK tests require Python assertions")
with tempfile.TemporaryDirectory(prefix="FCMCPUx SDK ") as directory:
    test(Path(directory))
