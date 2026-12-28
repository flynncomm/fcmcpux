"""Build the optional, separate GPL host from pinned doomgeneric C sources."""
from hashlib import sha256
import os
import shlex
from pathlib import Path
import subprocess
import sys
import tempfile


def source(stage, revision, checksum):
    cache = Path("build") / ("doomgeneric-" + revision)
    tree = cache if cache.exists() else stage / "source"
    if tree != cache:
        tree.mkdir()

        def git(*args):
            subprocess.run(["git", "-C", tree, *args], timeout=120, check=True)

        git("init", "-q")
        git("remote", "add", "origin", "https://github.com/ozkl/doomgeneric.git")
        git("sparse-checkout", "set", "--no-cone", "/LICENSE", "/doomgeneric/*.h",
            "/doomgeneric/*.c", "/doomgeneric/Makefile")
        git("fetch", "-q", "--no-tags", "--depth=1", "--filter=blob:none", "origin", revision)
        git("checkout", "-q", "--detach", revision)
    # Verify the actual build inputs on every run, including offline builds.
    digest = sha256()
    for path in sorted([tree / "LICENSE", *(tree / "doomgeneric").iterdir()]):
        if path.is_symlink() or not path.is_file():
            sys.exit(f"Unexpected doomgeneric source: {path}")
        digest.update((path.relative_to(tree).as_posix() + "\0").encode())
        digest.update(sha256(path.read_bytes()).digest())
    if digest.hexdigest() != checksum:
        sys.exit(f"Unexpected doomgeneric checksum. Check {tree} before rebuilding.")
    if tree != cache:
        tree.rename(cache)
    return cache / "doomgeneric"


def build(revision, checksum):
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        stage = Path(tmp)
        root = source(stage, revision, checksum)
        # Take the engine's object list verbatim except for its X11 front end.
        lines = (root / "Makefile").read_text().splitlines()
        names = next(line for line in lines if line.startswith("SRC_DOOM =")).split()[2:]
        names.remove("doomgeneric_xlib.o")
        cc = shlex.split(os.environ.get("CC", "cc"))
        common = ["-O2", "-DDOOMGENERIC_RESX=320", "-DDOOMGENERIC_RESY=200",
                  "-I", root.resolve()]
        subprocess.run([*cc, *common, "-std=gnu11", "-DNORMALUNIX", "-DLINUX", "-D_DEFAULT_SOURCE",
                        "-fno-strict-aliasing", "-fwrapv", "-c",
                        *((root / name).with_suffix(".c").resolve() for name in names)],
                       cwd=stage, check=True)
        program = stage / "freedoom-host"
        subprocess.run([*cc, *common, "-std=c11", "-Wall", "-Wextra", "-Werror", "-I..",
                        "-I../../../include", "freedoom.c", "game.c", "../../../src/display.c",
                        *sorted(stage.glob("*.o")), "-lm", "-o", program], check=True)
        program.replace("build/freedoom-host")
        print("Built build/freedoom-host. GPL engine license:", root.parent / "LICENSE")


if __name__ == "__main__":
    try:
        build(*sys.argv[1:])
    except (OSError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
