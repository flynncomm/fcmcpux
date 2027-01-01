"""Assemble the macOS SDK and portable display kit from explicit inputs."""
import gzip
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
from headers import HEADERS, verify


STUDIO = ("fcm", "include/fcmcpux_canvas.h", "include/fcmcpux_stage.h", "include/fcmcpux_app.h", "src/canvas.c",
          "src/stage.c", "tools/studio/worker.c", "tools/studio/starter.c",
          "tools/studio/runtime.py", "tools/studio/studio.py", "tools/studio/weather.py", "tools/studio/download.py",
          "tools/studio/callisto.py", "tools/studio/missions.py", "tools/studio/launch_schedule.py",
          "tools/studio/index.html", "tools/studio/project.py", "tools/studio/places.py", "tools/sky.py", "tools/gazetteer.py",
          "tools/string_pool.py", "tools/studio/wrs.py", "tests/canvas.c", "tests/studio.py", "tests/WeatherTest.java",
          "tests/require_assert.h", "tests/release.c", "tests/release.py")
OBSERVATORY = ("README.md", "app.c", "app.h", "fcm.json", "land.inc", "tiles.h", "weather.h",
               "controls.h", "motion.h", "preferences.h", "state.h", "sky.h", "sky_v1.inc",
               "catalog.inc", "SKY.md", "observer.h",
               "gazetteer.h", "gazetteer.inc", "PLACES.md", "elements.h", "SGP4.h", "orbit.h", "tracking.h",
               "scope.h", "solar_radio.h", "RADIO.md", "wrs.inc", "ORBIT.md",
               "missions.h", "mission_data.h", "MISSIONS.md",
               "android/AndroidManifest.xml", "android/native.c", "android/MissionFeeds.java", "android/LaunchSchedule.java",
               "android/globe.h", "android/globe.c", "android/globe.comp",
               "android/ObservatoryActivity.java", "android/YouTubeDialog.java", "android/WeatherFeeds.java",
               "android/Callisto.java", "android/Contacts.java",
               "android/FrameClock.java", "android/Places.java", "android/res/drawable/orbit.xml",
               "android/Viewport.java", "android/release.json", "android/published.json", "android/res/xml/extraction_rules.xml",
               "android/res/mipmap-anydpi-v26/observatory.xml", "android/res/mipmap-anydpi-v33/observatory.xml",
               "android/res/drawable/armillary.xml", "android/res/drawable/night.xml", "android/res/drawable/silhouette.xml")
DISPLAY = ("demo.c", "pattern.h", "nucleo/.gitignore", "nucleo/Makefile",
           "nucleo/main.c", "nucleo/memory.ld", "p4/.gitignore", "p4/CMakeLists.txt",
           "p4/sdkconfig.defaults", "p4/dependencies.lock", "p4/main/CMakeLists.txt",
           "p4/main/idf_component.yml", "p4/main/panel.c", "p4/main/batch.h",
           "s3/.gitignore", "s3/Makefile",
           "s3/board.h", "s3/scene.h", "s3/main.c", "s3/panel.c", "s3/start.S",
           "s3/memory.ld", "s3/run.py",
           "android/.gitignore", "android/Makefile", "android/apk.py", "android/AndroidManifest.xml",
            "android/DisplayActivity.java", "android/DisplayLink.java", "android/native.c",
            "android/panel.h", "android/panel.c", "android/scenes.h", "android/batch.h",
            "android/net.h", "android/usb.py", "android/engine.py", "android/freedoom.c",
            "android/game.h", "android/game.c", "android/monitor.h", "android/monitor.c",
            "android/physics.h", "android/physics.c", "android/check_physics.c",
            "android/host.c", "android/check.c", "android/res/layout/console.xml",
           "android/res/values/styles.xml", "android/res/color/ink.xml",
           "android/res/drawable/bars.xml", "android/res/drawable/control.xml",
           "android/res/drawable/frame.xml", "android/res/drawable/layers.xml",
            "android/res/drawable/mode.xml", "android/res/drawable/scope.xml",
            "android/res/drawable/physics.xml", "android/res/drawable/gamepad.xml",
            "android/res/drawable/usb.xml",
           "android/res/drawable/wave.xml")
NOTICES = ("LICENSE", "NOTICE.md", "clay.LICENSE", "libvterm.LICENSE",
           "raylib.LICENSE", "glfw.LICENSE", "raylib-third-party.txt")
STARTER = ("main.c", "Makefile", "Info.plist", "README.md", ".gitignore")
ARCHIVE = "lib/libfcmcpux.a"


def sums(files):
    return "".join(f"{sha256(data).hexdigest()}  {name}\n"
                   for name, data in sorted(files.items())).encode()


def assemble(build, version, flags, patched, *checkouts):
    roots = {path.name.rsplit("-", 1)[0]: path for path in map(Path, checkouts)}
    digests = {}
    for name in patched.split():
        patch = Path("tools/vterm") / (name + ".patch")
        applied = (build / "vterm" / (name + ".applied")).read_bytes()
        if patch.read_bytes() != applied:
            raise ValueError(f"{patch} changed during the build; rerun make")
        digests[patch.name] = sha256(applied).hexdigest()
    library = build / "libfcmcpux_sdk.a"
    arch = subprocess.check_output(["lipo", "-archs", library], text=True).split()
    commands = subprocess.check_output(["otool", "-l", library], text=True)
    versions = re.findall(r"^\s*(?:minos|version) ([0-9.]+)$", commands, re.MULTILINE)
    if not arch or not versions:
        raise ValueError(f"cannot determine macOS compatibility for {library}")
    manifest = {
        "schema": 1, "name": "FCMCPUx", "version": version, "project_license": "MIT",
        "platform": "macOS", "architectures": arch,
        "canvas": {"pixels_per_unit": 1},
        "minimum_macos": max(versions, key=lambda v: tuple(map(int, v.split(".")))),
        "dependencies": {key: root.name.rsplit("-", 1)[1] for key, root in roots.items()},
        # The upstream revision alone does not identify the private cell ABI
        # or the terminal behavior. Record only the patches used by this SDK.
        "terminal": {
            "engine": "libvterm",
            "patches_sha256": digests,
        },
        "include": "include", "archive": ARCHIVE, "graphics_ldflags": shlex.split(flags),
    }
    files = {f"include/{name}": (Path("include") / name).read_bytes() for name in HEADERS}
    headers = {Path(name).name: sha256(data).hexdigest() for name, data in files.items()}
    files[ARCHIVE] = library.read_bytes()
    _, record = verify(library, Path(str(library) + ".inputs"), files[ARCHIVE], headers)
    if record["patches"] != digests:
        raise ValueError(f"terminal patches for {library} changed during the build; rerun make")
    files.update({f"licenses/{name}": (build / name).read_bytes() for name in NOTICES})
    files["include/raylib.h"] = (roots["raylib"] / "src/raylib.h").read_bytes()
    files["manifest.json"] = (json.dumps(manifest, sort_keys=True, indent=2) + "\n").encode()
    files["fcmcpux.mk"] = f"""FCMCPUX_DIR ?= fcmcpux
FCMCPUX_MINIMUM_MACOS := {manifest["minimum_macos"]}
FCMCPUX_CPPFLAGS = -I"$(FCMCPUX_DIR)/include"
FCMCPUX_LIBS = "$(FCMCPUX_DIR)/{ARCHIVE}" {flags}
""".encode()
    files["lib/pkgconfig/fcmcpux.pc"] = f"""prefix=${{pcfiledir}}/../..
Name: FCMCPUx
Description: Console layout, terminal model, raylib surfaces and portable displays
Version: {version}
Cflags: -I${{prefix}}/include
Libs: -L${{prefix}}/lib -lfcmcpux {flags}
""".encode()
    files["SHA256SUMS"] = sums(files)
    return files


def read_sdk(root):
    """Only replace intact SDK trees. Never follow a path from a checksum file."""
    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"expected an existing SDK directory at {root}")
    for name in ("SHA256SUMS", "manifest.json"):
        if (root / name).is_symlink() or not (root / name).is_file():
            raise ValueError(f"unmanaged directory: {root}; missing SDK metadata")
    manifest = json.loads((root / "manifest.json").read_bytes())
    if not isinstance(manifest, dict) or manifest.get("name") != "FCMCPUx" or manifest.get("schema") != 1:
        raise ValueError(f"unrecognized SDK in {root}")
    files = {}
    for path in root.rglob("*"):
        if path.is_symlink() or not (path.is_file() or path.is_dir()):
            raise ValueError(f"unexpected link or special file: {path}")
        if path.is_dir():
            if not any(path.iterdir()):
                raise ValueError(f"unexpected empty directory: {path}")
        else:
            files[path.relative_to(root).as_posix()] = path.read_bytes()
    digest = files.pop("SHA256SUMS")
    if digest != sums(files):
        raise ValueError(f"{root} has local changes or is unmanaged; preserve it before replacing")
    files["SHA256SUMS"] = digest
    return files


def publish(dest, files, *, replace=False):
    if dest.is_symlink() or dest.parent.is_symlink():
        raise ValueError(f"refusing linked destination {dest}")
    if replace:
        if read_sdk(dest) == files:
            return
    elif dest.exists():
        raise ValueError(f"{dest} already exists; choose a new APP directory")
    dest.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix=".fcmcpux-", dir=dest.parent))
    new, old = stage / "new", stage / "previous"
    try:
        for name, data in files.items():
            path = new / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        if replace:
            dest.rename(old)
        try:
            new.rename(dest)
        except OSError:
            if replace:
                old.rename(dest)
            raise
        if replace:
            shutil.rmtree(old)
    finally:
        # Preserve the original if restoration itself failed.
        if not old.exists():
            shutil.rmtree(stage)


def starter(sdk):
    files = {name: (Path("tools/starter") / name).read_bytes() for name in STARTER}
    files.update({"fcmcpux/" + name: data for name, data in sdk.items()})
    return files


def display_kit(version):
    from studio.project import observatory_sources

    files = {name: Path(name).read_bytes() for name in (
        "LICENSE", "include/fcmcpux_display.h", "src/display.c", "tests/display.c", *STUDIO)}
    files["README.md"] = Path("examples/display/README.md").read_bytes().replace(
        b"](../observatory/", b"](examples/observatory/")
    for item in DISPLAY:
        path = Path("examples/display") / item
        files[path.as_posix()] = path.read_bytes()
    for item in (*OBSERVATORY, *observatory_sources()):
        path = Path("examples/observatory") / item
        files[path.as_posix()] = path.read_bytes()
    manifest = {"schema": 1, "name": "FCMCPUx Display", "version": version,
                "catalog": {"license": "CC-BY-SA-4.0", "notice": "examples/observatory/SKY.md"},
                "gazetteer": {"license": "CC-BY-4.0", "notice": "examples/observatory/PLACES.md"},
                "orbit": {"notice": "examples/observatory/ORBIT.md"},
                "radio": {"notice": "examples/observatory/RADIO.md"},
                "missions": {"notice": "examples/observatory/MISSIONS.md"},
                "project_license": "MIT", "protocol": 1, "packet_bytes": 64,
                "include": "include", "sources": ["src/display.c"],
                "graphics": {"sources": ["src/canvas.c", "src/stage.c"], "ldflags": ["-lm"]},
                "inputs": ["remote", "capture", "both"]}
    files["manifest.json"] = (json.dumps(manifest, sort_keys=True, indent=2) + "\n").encode()
    files["SHA256SUMS"] = sums(files)
    return files


def package(build, files, stem="fcmcpux-sdk", folder="fcmcpux-starter"):
    # Fixed order, modes, owner and timestamps. No filesystem metadata,
    # working-copy paths, extra build products or example assets.
    dest = build / (stem + ".tar.gz")
    tmp = Path(tempfile.mkdtemp(dir=build))
    previous = tmp / "previous"
    try:
        output = tmp / dest.name
        with gzip.GzipFile(output, "wb", mtime=0) as stream:
            with tarfile.open(fileobj=stream, mode="w") as tar:
                for name, data in sorted(files.items()):
                    entry = tarfile.TarInfo(folder + "/" + name)
                    if name == "fcm":
                        entry.mode = 0o755
                    entry.size = len(data)
                    tar.addfile(entry, io.BytesIO(data))
        digest = output.with_suffix(".gz.sha256")
        digest.write_bytes(sums({dest.name: output.read_bytes()}))
        # Each rename is atomic, but the filesystem cannot replace both
        # names at once. Keep the old inode until the checksum is in place.
        if dest.is_symlink() or (build / digest.name).is_symlink():
            raise ValueError(f"refusing linked package destination for {dest}")
        if dest.exists():
            if not dest.is_file():
                raise ValueError(f"expected a regular file at {dest}")
            os.link(dest, previous)
        try:
            output.replace(dest)
        except OSError:
            previous.unlink(missing_ok=True)
            raise
        try:
            digest.replace(build / digest.name)
        except OSError:
            if previous.exists():
                previous.replace(dest)
            else:
                dest.unlink()
            raise
        previous.unlink(missing_ok=True)
    finally:
        # Keep the original for recovery if the rollback itself failed.
        if not previous.exists():
            shutil.rmtree(tmp)
    print(f"Package: {dest} and {dest}.sha256")


def main(action, directory, *args):
    build = Path(directory)
    sdk = build / "sdk"
    if action == "build":
        publish(sdk, assemble(build, *args), replace=sdk.exists())
        print(f"FCMCPUx {args[0]} SDK: {sdk}")
    elif action == "package":
        package(build, starter(read_sdk(sdk)))
    elif action == "display-kit":
        package(build, display_kit(*args), "fcmcpux-display", "fcmcpux-display")
    elif action in ("new", "update"):
        if not args[0].strip():
            raise ValueError("supply APP=path/to/project")
        app = Path(args[0])
        if action == "new":
            publish(app, starter(read_sdk(sdk)))
        else:
            publish(app / "fcmcpux", read_sdk(sdk), replace=True)
        print(f"Ready: make -C {shlex.quote(str(app))} check")
        print(f"Open:  make -C {shlex.quote(str(app))} run")
    else:
        raise ValueError(f"unknown SDK action: {action}")


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit(f"FCMCPUx: {exc}")
