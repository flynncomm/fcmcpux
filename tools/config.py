"""Fingerprint the selected build tools and options; fail on an incomplete probe."""
from hashlib import sha256
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys


def identity():
    digest = sha256()

    def add(data):
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)

    for arg in sys.argv[1:]:
        add(os.fsencode(arg))
    for command in sys.argv[1:3]:
        words = shlex.split(command)
        path = shutil.which(words[0]) if words else None
        if not path:
            raise ValueError(f"missing build tool: {command}")
        add(os.fsencode(os.path.realpath(path)))
        add(str(os.stat(path).st_mtime_ns).encode())
    cc = shlex.split(sys.argv[1])
    for flag in ("--version", "-dumpmachine"):
        add(subprocess.check_output([*cc, flag]))
    add(subprocess.check_output(["uname", "-sm"]))
    if sys.platform == "darwin":
        add(subprocess.check_output(["xcrun", "--show-sdk-path"]))
        add(subprocess.check_output(["xcrun", "--show-sdk-build-version"]))
    for source in ("Makefile", "tools/config.py", "tools/headers.py", "tools/precise.py", "tools/produce.sh"):
        add(Path(source).read_bytes())
    # precise.py checks each applied patch against its own build copy.
    return digest.hexdigest()


try:
    print(identity())
except (OSError, ValueError, subprocess.CalledProcessError) as exc:
    sys.exit(str(exc))
