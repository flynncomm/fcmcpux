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


def display_kit(work, version):
    name = "fcmcpux-display.tar.gz"
    run("shasum", "-a", "256", "-c", name + ".sha256", cwd=build)
    run(sys.executable, "-B", "tools/sdk.py", "display-kit", work, version)
    assert (work / name).read_bytes() == (build / name).read_bytes()
    with tarfile.open(work / name) as tar:
        for member in tar:
            path = Path(member.name)
            assert member.isfile() and path.parts[0] == "fcmcpux-display"
            assert not set(path.parts) & {"..", "build", "managed_components", ".deps", ".git"}
            assert path.suffix not in {".elf", ".o", ".a", ".bin", ".apk", ".p12", ".keystore", ".jks", ".so", ".wad"}
    run("tar", "-xzf", name, cwd=work)
    kit = work / "fcmcpux-display"
    run("shasum", "-a", "256", "-c", "SHA256SUMS", cwd=kit)
    guide = (kit / "README.md").read_text()
    assert "recompile all stage users" in guide and "fcm_reset_clip" in guide
    for section in ("observer-location", "deep-space-network"):
        assert f"](examples/observatory/README.md#{section})" in guide
    meta = json.loads((kit / "manifest.json").read_text())
    assert meta["version"] == version and meta["protocol"] == 1 and meta["packet_bytes"] == 64
    for path in ("nucleo/main.c", "nucleo/Makefile", "nucleo/memory.ld", "p4/main/panel.c", "p4/main/batch.h",
                 "p4/CMakeLists.txt", "p4/dependencies.lock", "p4/main/idf_component.yml",
                 "s3/Makefile", "s3/board.h", "s3/scene.h", "s3/start.S", "s3/memory.ld",
                 "s3/main.c", "s3/panel.c", "s3/run.py"):
        assert (kit / "examples/display" / path).is_file()
    s3 = kit / "examples/display/s3"
    probe = run("make", "-n", cwd=s3)
    assert "probe.bin" in probe and "panel.c" not in probe and "run.py" not in probe
    assert "panel.bin" in run("make", "-n", "panel", cwd=s3)
    android = kit / "examples/display/android"
    for path in ("AndroidManifest.xml", "apk.py", "DisplayActivity.java", "DisplayLink.java",
                 "physics.c", "physics.h", "check_physics.c", "usb.py", "engine.py", "freedoom.c",
                 "native.c", "res/values/styles.xml", "res/layout/console.xml", "res/color/ink.xml"):
        assert (android / path).is_file()
    for name in ("scope", "wave", "frame", "layers", "control", "mode", "bars", "physics", "gamepad", "usb"):
        assert (android / "res/drawable" / (name + ".xml")).is_file()
    assert "apk.py" in run("make", "-n", "apk", cwd=android)
    assert "apk.py showcase" in run("make", "-n", "showcase", cwd=android)
    assert "engine.py" in run("make", "-n", "freedoom-host", cwd=android)
    assert "--serial" in run(sys.executable, "-B", "usb.py", "--help", cwd=android)
    assert "PASS: Android" in run("make", "check", cwd=android)
    assert "/fcm build" in run("make", "-n", "observatory", cwd=android)
    assert "release" in run("./fcm", "--help", cwd=kit)
    for item in ("examples/observatory/android/WeatherFeeds.java", "examples/observatory/android/Contacts.java",
                 "examples/observatory/preferences.h", "examples/observatory/android/Viewport.java",
                 "examples/observatory/android/release.json", "examples/observatory/android/res/xml/extraction_rules.xml",
                 "examples/observatory/android/res/mipmap-anydpi-v26/observatory.xml",
                 "examples/observatory/android/res/mipmap-anydpi-v33/observatory.xml",
                 "examples/observatory/android/res/drawable/armillary.xml",
                 "examples/observatory/android/res/drawable/night.xml",
                 "examples/observatory/android/res/drawable/silhouette.xml", "tests/release.c", "tests/release.py",
                 "examples/observatory/android/globe.h", "examples/observatory/android/globe.c",
                 "examples/observatory/android/globe.comp",
                 "examples/observatory/android/FrameClock.java", "tools/studio/download.py",
                 "examples/observatory/android/Places.java", "tools/studio/places.py",
                 "examples/observatory/controls.c", "examples/observatory/controls.h",
                 "examples/observatory/motion.c", "examples/observatory/motion.h",
                 "examples/observatory/observer.c", "examples/observatory/observer.h",
                 "examples/observatory/scope.c", "examples/observatory/scope.h",
                 "examples/observatory/solar_radio.c", "examples/observatory/solar_radio.h",
                 "examples/observatory/android/Callisto.java", "tools/studio/callisto.py", meta["radio"]["notice"],
                 "examples/observatory/missions.c", "examples/observatory/missions.h",
                 "examples/observatory/mission_data.h", "examples/observatory/android/MissionFeeds.java",
                 "examples/observatory/android/LaunchSchedule.java", "examples/observatory/android/YouTubeDialog.java",
                 "tools/studio/missions.py", meta["missions"]["notice"],
                 "examples/observatory/locator.c", "examples/observatory/gazetteer.c",
                 "examples/observatory/gazetteer.h", "examples/observatory/gazetteer.inc",
                 "tools/gazetteer.py", "tools/string_pool.py", meta["gazetteer"]["notice"],
                 "tools/studio/wrs.py", "examples/observatory/wrs.inc", meta["orbit"]["notice"],
                 "examples/observatory/fcm.json", "tests/WeatherTest.java", "include/fcmcpux_app.h",
                 "examples/observatory/android/published.json", "tools/studio/launch_schedule.py",
                 "examples/observatory/sky_v1.inc", "examples/observatory/preferences.c", "examples/observatory/state.h",
                 "examples/observatory/catalog.inc", "tools/sky.py", meta["catalog"]["notice"]):
        assert (kit / item).is_file()
    assert meta["catalog"]["license"] == "CC-BY-SA-4.0"
    assert meta["gazetteer"]["license"] == "CC-BY-4.0"
    for script in ("tools/gazetteer.py", "tools/sky.py"):
        assert "--check" in run(sys.executable, "-B", script, "--help", cwd=kit)
    assert "--offline" in run("./fcm", "dev", "--help", cwd=kit)
    graphics = meta["graphics"]
    run("cc", "-std=c11", "-I", meta["include"], "-DFCM_CANVAS_LOGICAL_WIDTH=800",
        "-DFCM_CANVAS_LOGICAL_HEIGHT=480", *graphics["sources"], root / "tests/stage.c",
        *graphics["ldflags"], "-o", "stage", cwd=kit)
    assert "PASS: stage" in run("./stage", cwd=kit)
    obs = Path("examples/observatory")
    project = json.loads((kit / obs / "fcm.json").read_text())
    run("cc", "-std=c11", "-O2", "-I", meta["include"], "-Iexamples/observatory",
        *graphics["sources"], obs / "app.c", *(obs / path for path in project["sources"]), "tests/canvas.c",
        *graphics["ldflags"], "-o", "canvas", cwd=kit)
    assert "PASS:" in run("./canvas", cwd=kit)
    assert "PASS: Observatory" in run("./fcm", "test", "--out", "frame.png", cwd=kit)
    assert (kit / "frame.png").read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    assert "PASS:" in run(sys.executable, "-B", "tests/studio.py", cwd=kit)
    assert "PASS:" in run(sys.executable, "-B", "tests/release.py", cwd=kit)
    flags = ["cc", "-std=c11", "-I", meta["include"], "-Iexamples/display", *meta["sources"]]
    run(*flags, "tests/display.c", "-o", "test", cwd=kit)
    assert "PASS:" in run("./test", cwd=kit)
    run(*flags, "examples/display/demo.c", "-o", "demo", cwd=kit)
    run("./demo", cwd=kit)
    header = b"P6\n800 480\n255\n"
    remote, capture, overlay = [(kit / (stem + ".ppm")).read_bytes()
                                for stem in ("remote", "capture", "overlay")]
    assert all(p.startswith(header) and len(p) == len(header) + 800 * 480 * 3
               for p in (remote, capture, overlay))
    assert len({remote, capture, overlay}) == 3
    assert capture[len(header):][:300] == b"\xff" * 300
    assert capture[-800 * 3 * 300:] == overlay[-800 * 3 * 300:]
    header = b"P6\n368 448\n255\n"
    portrait = (kit / "s3.ppm").read_bytes()
    assert portrait.startswith(header) and len(portrait) == len(header) + 368 * 448 * 3
    for x, rgb in ((30, b"\xff\0\0"), (140, b"\0\xff\0"), (250, b"\0\0\xff")):
        offset = len(header) + (130 * 368 + x) * 3
        assert portrait[offset:offset + 3] == rgb
    print("PASS: reproducible portable kit, offline C11 simulation and composited frames")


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
    assert info["version"] == "0.4.0" and "recompile all stage users" in (app / "README.md").read_text()
    assert info["schema"] == 1 and info["project_license"] == "MIT"
    assert info["platform"] == "macOS" and info["minimum_macos"] and info["architectures"]
    assert info["canvas"] == {"pixels_per_unit": 1}
    assert set(info["dependencies"]) == {"clay", "raylib", "libvterm"}
    assert info["terminal"]["engine"] == "libvterm"
    assert info["terminal"]["patches_sha256"] == {
        p.name: sha256(p.read_bytes()).hexdigest() for p in (root / "tools/vterm").glob("*.patch")}
    assert (sdk / info["archive"]).read_bytes() == (build / "libfcmcpux_sdk.a").read_bytes()
    # The wrapper and each engine member must agree with the archived ABI.
    engine = {name: sha256((build / "vterm" / name).read_bytes()).hexdigest()
              for name in ("vterm.h", "vterm_keycodes.h", "vterm_internal.h")}
    for path in (build / "libfcmcpux_sdk.a.inputs", build / "terminal.d", *build.glob("vt-*.d")):
        record = json.loads(path.read_text().splitlines()[-1].split("# fcm-inputs ")[1])
        expected = {k: v for k, v in engine.items() if path.name != "terminal.d" or k != "vterm_internal.h"}
        assert record["engine"] == expected, path
    assert not any(p.name.startswith(("fcmvt-", "compat-")) for p in
                   map(Path, run("ar", "t", sdk / info["archive"]).splitlines()))
    assert set(p.name for p in sdk.iterdir()) == {
        "include", "lib", "licenses", "manifest.json", "fcmcpux.mk", "SHA256SUMS"}
    assert set(p.name for p in (sdk / "licenses").iterdir()) == {
        "LICENSE", "NOTICE.md", "clay.LICENSE", "libvterm.LICENSE",
        "raylib.LICENSE", "glfw.LICENSE", "raylib-third-party.txt"}
    assert (sdk / "licenses/LICENSE").read_bytes() == (root / "LICENSE").read_bytes()
    assert set(p.name for p in (sdk / "include").iterdir()) == {
        "fcmcpux.h", "fcmcpux_display.h", "fcmcpux_canvas.h", "fcmcpux_stage.h", "fcmcpux_app.h",
        "fcmcpux_raylib.h", "fcmcpux_terminal.h", "raylib.h"}
    display_kit(work, info["version"])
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

    # An extracted starter should inherit the packaged deployment floor.
    local = env.copy()
    local.pop("MACOSX_DEPLOYMENT_TARGET", None)
    assert "PASS:" in run("make", "bundle", cwd=app, settings=local)
    obsolete = app / "build/Console.app/Contents/Resources/licenses/obsolete.txt"
    obsolete.write_text("left by an older SDK")
    run("make", "bundle", cwd=app, settings=local)
    assert not obsolete.exists()
    previous = snapshot(app / "build/Console.app")
    (app / "Info.plist").rename(app / "missing.plist")
    run("make", "bundle", cwd=app, settings=local, fails=True)
    assert snapshot(app / "build/Console.app") == previous
    assert not list((app / "build").glob(".bundle.*"))
    (app / "missing.plist").rename(app / "Info.plist")
    bundle = work / "Moved Console.app"
    (app / "build/Console.app").rename(bundle)
    run("codesign", "--verify", "--strict", bundle)
    commands = run("otool", "-l", bundle / "Contents/MacOS/console")
    assert any(line.split() == ["minos", info["minimum_macos"]] for line in commands.splitlines())
    assert "PASS:" in run(bundle / "Contents/MacOS/console", "--check", cwd=work)
    assert snapshot(bundle / "Contents/Resources/licenses") == snapshot(sdk / "licenses")
    print("PASS: reproducible SDK package, offline starter and relocated signed app")

    # The link contract works without Make, pkg-config or private headers.
    inc, lib = sdk / info["include"], sdk / info["archive"]
    # A caller compiled before the stage grew must fail to link, even if
    # it bypasses the application descriptor and calls just one function.
    symbols = set(run("nm", "-gU", lib).split())
    for name in ("begin", "advance", "cancel", "reuse", "reuse_contact", "region_at",
                 "profile_at", "end", "button_at"):
        assert f"_fcm_{name}_v3" in symbols and f"_fcm_{name}" not in symbols
    assert f'Version: {info["version"]}\n' in (sdk / "lib/pkgconfig/fcmcpux.pc").read_text()
    print("PASS: stage ABI 3 exports, kit versions and clean rebuild instructions")
    run("cc", "-std=c11", "-I", inc, root / "tests/terminal.c", lib, "-o", "terminal-test", cwd=work)
    assert "terminal checks, no PTY" in run("./terminal-test", cwd=work)
    print("PASS: shipping terminal profile from the packaged archive")
    run("cc", "-std=c11", "-I", inc, root / "tests/stage.c", lib, "-lm", "-o", "stage-test", cwd=work)
    assert "PASS: stage" in run("./stage-test", cwd=work)
    print("PASS: stage input and Inspect in both extracted kits")
    for compiler, language, standard in (("cc", "c", "c11"), ("c++", "c++", "c++17")):
        diagnostic = run(compiler, "-x", language, "-std=" + standard, "-DNDEBUG", "-I", inc,
                         "-fsyntax-only", root / "tests/consumer.c", cwd=work, fails=True)
        assert "tests require assertions" in diagnostic
        run(compiler, "-x", language, "-std=" + standard, "-pedantic-errors", "-I", inc,
            root / "tests/consumer.c", "-x", "none", lib, "-o", "consumer", cwd=work)
        assert "PASS:" in run("./consumer", cwd=work)
        assert "OpenGL" not in run("otool", "-L", "consumer", cwd=work)
    run("cc", "-Wall", "-Wextra", "-Werror", "-std=c11", "-I", inc, app / "main.c",
        lib, *info["graphics_ldflags"], "-o", "console", cwd=work)
    run("./console", "--check", cwd=work)
    print("PASS: standalone C11, C++17, headless linking and JSON build instructions")
    pcdir = sdk / "lib/pkgconfig"
    assert (pcdir / "fcmcpux.pc").is_file()
    if shutil.which("pkg-config"):
        pc = dict(env, PKG_CONFIG_PATH="", PKG_CONFIG_LIBDIR=str(pcdir))
        assert run("pkg-config", "--modversion", "fcmcpux", settings=pc).strip() == info["version"]
        flags = run("pkg-config", "--cflags", "--libs", "fcmcpux", settings=pc)
        run("cc", app / "main.c", *shlex.split(flags), "-o", "pkg-console", cwd=work)
        run("./pkg-console", "--check", cwd=work)
        print("PASS: relocated pkg-config consumer")
    else:
        print("SKIP: pkg-config unavailable; relocated pkg-config consumer not compiled")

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
