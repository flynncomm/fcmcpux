"""Assemble the macOS SDK and starter from an explicit list of inputs."""
import gzip
from hashlib import sha256
import io
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile


HEADERS = ("fcmcpux.h", "fcmcpux_terminal.h", "fcmcpux_raylib.h")
NOTICES = ("LICENSE", "NOTICE.md", "clay.LICENSE", "libvterm.LICENSE",
           "raylib.LICENSE", "glfw.LICENSE", "raylib-third-party.txt")
STARTER = ("main.c", "Makefile", "Info.plist", "README.md", ".gitignore")
ARCHIVE = "lib/libfcmcpux.a"


def sums(files):
    return "".join(f"{sha256(data).hexdigest()}  {name}\n"
                   for name, data in sorted(files.items())).encode()


def assemble(build, version, flags, *checkouts):
    roots = {path.name.rsplit("-", 1)[0]: path for path in map(Path, checkouts)}
    library = build / "libfcmcpux_sdk.a"
    arch = subprocess.check_output(["lipo", "-archs", library], text=True).split()
    commands = subprocess.check_output(["otool", "-l", library], text=True)
    versions = re.findall(r"^\s*(?:minos|version) ([0-9.]+)$", commands, re.MULTILINE)
    if not arch or not versions:
        raise ValueError(f"cannot determine macOS compatibility for {library}")
    manifest = {
        "schema": 1, "name": "FCMCPUx", "version": version, "project_license": "MIT",
        "platform": "macOS", "architectures": arch,
        "minimum_macos": max(versions, key=lambda v: tuple(map(int, v.split(".")))),
        "dependencies": {key: root.name.rsplit("-", 1)[1] for key, root in roots.items()},
        "include": "include", "archive": ARCHIVE, "graphics_ldflags": shlex.split(flags),
    }
    files = {f"include/{name}": (Path("include") / name).read_bytes() for name in HEADERS}
    files.update({f"licenses/{name}": (build / name).read_bytes() for name in NOTICES})
    files["include/raylib.h"] = (roots["raylib"] / "src/raylib.h").read_bytes()
    files[ARCHIVE] = library.read_bytes()
    files["manifest.json"] = (json.dumps(manifest, sort_keys=True, indent=2) + "\n").encode()
    files["fcmcpux.mk"] = f"""FCMCPUX_DIR ?= fcmcpux
FCMCPUX_CPPFLAGS = -I"$(FCMCPUX_DIR)/include"
FCMCPUX_LIBS = "$(FCMCPUX_DIR)/{ARCHIVE}" {flags}
""".encode()
    files["lib/pkgconfig/fcmcpux.pc"] = f"""prefix=${{pcfiledir}}/../..
Name: FCMCPUx
Description: Native console layout, terminal model and raylib surfaces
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


def package(build, files):
    # Fixed order, modes, owner and timestamps. No filesystem metadata,
    # working-copy paths, extra build products or example assets.
    dest = build / "fcmcpux-sdk.tar.gz"
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        output = Path(tmp) / dest.name
        with gzip.GzipFile(output, "wb", mtime=0) as stream:
            with tarfile.open(fileobj=stream, mode="w") as tar:
                for name, data in sorted(files.items()):
                    entry = tarfile.TarInfo("fcmcpux-starter/" + name)
                    entry.size = len(data)
                    tar.addfile(entry, io.BytesIO(data))
        digest = output.with_suffix(".gz.sha256")
        digest.write_bytes(sums({dest.name: output.read_bytes()}))
        output.replace(dest)
        digest.replace(build / digest.name)
    print(f"Package: {dest} and {dest}.sha256")


def main(action, directory, *args):
    build = Path(directory)
    sdk = build / "sdk"
    if action == "build":
        publish(sdk, assemble(build, *args), replace=sdk.exists())
        print(f"FCMCPUx {args[0]} SDK: {sdk}")
    elif action == "package":
        package(build, starter(read_sdk(sdk)))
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
