"""Build the ARM64 display panel or the optional Showcase."""
import os
from hashlib import sha256
import io
from pathlib import Path
import shlex
import subprocess
import sys
import tarfile
import tempfile
from urllib.request import urlopen

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/studio"))
from android_build import Toolchain, run


def box2d(stage, version, checksum):
    """Only the explicit showcase targets fetch the pinned MIT physics dependency."""
    name = "box2d-" + version
    archive = Path("build") / (name + ".tar.gz")
    if archive.exists():
        data = archive.read_bytes()
    else:
        url = "https://codeload.github.com/erincatto/box2d/tar.gz/refs/tags/v" + version
        with urlopen(url, timeout=40) as response:
            data = response.read()
    if sha256(data).hexdigest() != checksum:
        sys.exit(f"Unexpected Box2D checksum. Check {archive} before rebuilding.")
    if not archive.exists():
        cached = stage / archive.name
        cached.write_bytes(data)
        cached.replace(archive)
    with tarfile.open(fileobj=io.BytesIO(data)) as files:
        for entry in files:
            path = Path(entry.name)
            if not entry.isfile() or ".." in path.parts or path.parts[0] != name:
                continue
            if path != Path(name, "LICENSE") and not (
                    path.parts[1] in ("src", "include") and path.suffix in (".h", ".c")):
                continue
            dest = stage / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(files.extractfile(entry).read())
    return stage / name


def physics(cc, stage, version, checksum):
    root = box2d(stage, version, checksum)
    # Keep third-party flags and C17 code separate from the portable C11 renderer.
    sources = sorted((root / "src").glob("*.c"))
    subprocess.run([*cc, "-std=gnu17", "-O2", "-DNDEBUG", "-ffp-contract=off", "-fPIC",
                    "-fvisibility=hidden", "-I", root.resolve() / "include", "-I", root.resolve() / "src",
                    "-c", *(src.resolve() for src in sources)], cwd=stage, check=True)
    return root, sorted(stage.glob("*.o"))


def check_physics(version, checksum):
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        stage = Path(tmp)
        cc = shlex.split(os.environ.get("CC", "cc"))
        root, lib = physics(cc, stage, version, checksum)
        run(*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", root / "include",
            "-I../../../include", "-I..", "physics.c", "check_physics.c", "../../../src/display.c",
            *lib, "-lm", "-o", "build/check-physics")
        run("build/check-physics")


def build(version=None, checksum=None):
    sdk = Toolchain()
    out = Path("build")
    out.mkdir(exist_ok=True)
    apk = out / ("Showcase.apk" if version else "FCMCPUx.apk")
    sources = ["-I..", "native.c", "panel.c", "../../../src/display.c"]
    java = ["DisplayActivity.java", "DisplayLink.java"]
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp)
        assets = []
        if version:
            root, obj = physics([sdk.cc], stage, version, checksum)
            sources += ["-DFCM_SHOWCASE", "-I", root / "include", "physics.c", "monitor.c", *obj]
            assets.append(("assets/Box2D.LICENSE", root / "LICENSE"))
        sdk.package(stage, Path("."), sources, java, assets)
        sdk.sign_test(stage, apk)


if __name__ == "__main__":
    try:
        if len(sys.argv) == 1:
            build()
        elif len(sys.argv) == 4 and sys.argv[1] in ("showcase", "check-physics"):
            action = check_physics if sys.argv[1] == "check-physics" else build
            action(*sys.argv[2:])
        else:
            sys.exit("Use make apk, make showcase or make check-physics.")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
