"""Offline preflight. A missing checkout is normal on the first build."""
import json
from pathlib import Path
import platform
import shlex
import shutil
import subprocess
import sys
import tempfile

from verify import verify


mode, cc, ar, *checkouts = sys.argv[1:]
checks = []


def record(name, ok, detail, **extra):
    checks.append({"name": name, "ok": ok, "detail": detail, **extra})


record("macOS", sys.platform == "darwin", f"{platform.system()} {platform.machine()}")
record("python3", sys.version_info >= (3, 9), platform.python_version() + " (need 3.9+)")
for tool in ("git", "make", "patch", "perl", "lipo", "otool", "shasum", "codesign"):
    path = shutil.which(tool)
    record(tool, bool(path), path or "missing; install the Xcode Command Line Tools")

# Actually compile and link so a stale developer directory or broken tool
# wrapper fails here, before fetching or modifying anything in the checkout.
try:
    with tempfile.TemporaryDirectory() as tmp:
        def probe(*args):
            subprocess.run(args, cwd=tmp, input=b"int main(void) { return 0; }\n",
                           check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

        probe("xcrun", "--show-sdk-path")
        probe(*shlex.split(cc), "-std=c11", "-x", "c", "-", "-c", "-o", "main.o")
        probe(*shlex.split(ar), "rcs", "test.a", "main.o")
        probe(*shlex.split(cc), "test.a", "-framework", "Cocoa", "-o", "test")
    record("toolchain", True, f"{cc}, {ar}, macOS SDK")
except (OSError, ValueError, subprocess.CalledProcessError) as exc:
    detail = exc.stderr.decode(errors="replace").strip() if getattr(exc, "stderr", None) else str(exc)
    record("toolchain", False, f"{detail}; check CC, AR and xcode-select -p")

for path in map(Path, checkouts):
    name, pin = path.name.rsplit("-", 1)
    if path.parent.is_symlink() or path.is_symlink():
        record(name, False, f"linked checkout path: {path}", revision=pin, cached=False)
    elif not path.exists():
        record(name, True, f"will fetch {pin} on first use; run make deps to cache it",
               revision=pin, cached=False)
    else:
        try:
            if not verify(path, pin):
                raise ValueError("checkout does not match the pinned revision")
            record(name, True, f"verified {pin}", revision=pin, cached=True)
        except (OSError, ValueError, subprocess.CalledProcessError) as exc:
            record(name, False, f"{exc}; preserve {path} outside .deps/ and retry make deps",
                   revision=pin, cached=False)

ok = all(item["ok"] for item in checks)
if mode == "doctor-json":
    print(json.dumps({"schema": 1, "ok": ok, "checks": checks}))
else:
    for item in checks:
        print("OK  " if item["ok"] else "FAIL", item["name"] + ":", item["detail"])
sys.exit(0 if ok else 1)
