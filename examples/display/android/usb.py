"""Run one Showcase host and remove its ADB mapping when the session ends."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
BTOP_CONFIG = """shown_boxes = "cpu mem"
show_disks = False
mem_graphs = False
check_temp = False
show_battery = False
show_coretemp = False
show_cpu_freq = False
show_cpu_watts = False
clock_format = ""
theme_background = False
"""


def command(args, work):
    if args.demo == "btop":
        host = args.build.resolve() / "btop-host"
        if not host.is_file():
            sys.exit("Build the monitor first: make -j4 btop-host in the macOS source tree.")
        program = shutil.which(os.environ.get("BTOP", "btop"))
        if not program:
            sys.exit("Install btop 1.4.8 or set BTOP to its executable.")
        (work / "btop.conf").write_text(BTOP_CONFIG)
        return "tcp:47681", [host, Path(program).resolve()]

    host = HERE / "build/freedoom-host"
    if not host.is_file():
        sys.exit("Build the game host first: make -C examples/display/android freedoom-host")
    if args.test_pattern:
        return "tcp:47682", [host, "--test-pattern"]
    wad = args.iwad.resolve()
    if not wad.is_file() or wad.name.lower() not in ("freedoom1.wad", "freedoom2.wad"):
        sys.exit("Select an existing local freedoom1.wad or freedoom2.wad.")
    with wad.open("rb") as stream:
        if stream.read(4) != b"IWAD":
            sys.exit("Expected an IWAD file.")
    return "tcp:47682", [host, wad]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-s", "--serial", required=True, help="explicit target from adb devices -l")
    demos = parser.add_subparsers(dest="demo", required=True)
    monitor = demos.add_parser("btop", help="read-only CPU and memory monitor")
    monitor.add_argument("--build", type=Path, default=HERE.parents[2] / "build")
    game = demos.add_parser("freedoom", help="stream from a local IWAD, or test the controls")
    source = game.add_mutually_exclusive_group(required=True)
    source.add_argument("--iwad", type=Path)
    source.add_argument("--test-pattern", action="store_true")
    args = parser.parse_args()
    if not args.serial.strip():
        parser.error("specify a device serial")
    adb = [os.environ.get("ADB", "adb"), "-s", args.serial, "reverse"]
    with tempfile.TemporaryDirectory(prefix="fcm-showcase-") as tmp:
        port, host = command(args, Path(tmp))
        subprocess.run([*adb, "--no-rebind", port, port], check=True, stdout=subprocess.DEVNULL)
        try:
            subprocess.run(host, cwd=tmp, check=True)
        finally:
            subprocess.run([*adb, "--remove", port], check=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
