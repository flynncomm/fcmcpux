"""Compare macOS sanitizer builds and repeat the final link without compiling.

Use only on the private build matrix produced by tests/build.py. Do not
replace any output or run a terminal. Retain every distinct link command.
"""
from collections import Counter
from hashlib import sha256
import os
from pathlib import Path
import shlex
import struct
import subprocess as sp
import sys


def digest(p):
    return sha256(p.read_bytes()).hexdigest()


def regions(data):
    # arm64 little-endian Mach-O. Map file-backed bytes only.
    assert struct.unpack_from("<I", data)[0] == 0xfeedfacf
    n, size = struct.unpack_from("<II", data, 16)
    result = [(0, 32 + size, "header")]
    pos = 32
    for _ in range(n):
        cmd, step = struct.unpack_from("<II", data, pos)
        if cmd == 0x19:
            count, = struct.unpack_from("<I", data, pos + 64)
            for i in range(count):
                sect, seg, _, length, off = struct.unpack_from("<16s16sQQI", data, pos + 72 + 80*i)
                if off:
                    label = ",".join(s.rstrip(b"\0").decode() for s in (seg, sect))
                    result.append((off, off + length, label))
        elif cmd == 0x1d:
            off, length = struct.unpack_from("<II", data, pos + 8)
            result.append((off, off + length, "signature"))
        pos += step
    assert pos == 32 + size
    return result


def compare(a, b):
    x, y = a.read_bytes(), b.read_bytes()
    print("compare", a, b, len(x), len(y))
    if x == y:
        return
    spans = regions(x)
    counts = Counter()
    for i, (u, v) in enumerate(zip(x, y)):
        if u == v:
            continue
        label = next((name for start, end, name in spans if start <= i < end), "linkedit/padding")
        if counts[label] == 0:
            print(label, "first", hex(i), x[i:i+32].hex(), y[i:i+32].hex())
        counts[label] += 1
    print("differing bytes", counts, "length delta", len(y)-len(x))


def main():
    if not __debug__:
        sys.exit("Relink tests require Python assertions")
    assert len(sys.argv) == 2
    os.chdir(sys.argv[1])
    for command in (["cc", "--version"], ["xcrun", "ld", "-v"], ["xcrun", "--show-sdk-version"]):
        sp.run(command, check=True)
    a, b = Path("sanitized"), Path("fresh-sanitized")
    # The Makefile exports its deployment target to the compiler. Reproduce
    # that environment when executing the extracted command outside Make.
    commands = sp.check_output(["otool", "-l", a/"terminal"], text=True)
    target, = [line.split()[1] for line in commands.splitlines() if line.strip().startswith("minos ")]
    os.environ["MACOSX_DEPLOYMENT_TARGET"] = target
    out = Path("relinks")
    out.mkdir()
    inputs = (a/"terminal.inputs").read_text().splitlines()
    assert inputs == (b/"terminal.inputs").read_text().splitlines()
    files = [Path(p).name for p in inputs if p.endswith((".a", ".o"))]
    assert files and len(files) == len(set(files))
    for name in files:
        print("input", name, digest(a/name), digest(b/name), digest(Path("build")/name))
    print("originals", digest(a/"terminal"), digest(b/"terminal"))
    compare(a/"terminal", b/"terminal")
    assert all(digest(a/f) == digest(b/f) == digest(Path("build")/f) for f in files)
    # Ask Make for the production link line, including the current library
    # order and frameworks. Only change the output directory. The basename
    # participates in the Mach-O signature.
    flags = "-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"
    dry = sp.check_output(["make", "-n", "-W", "build/window.o", "CFLAGS="+flags,
                           "build/terminal"], text=True)
    # The wrapper receives target, operation and the recorded dependency list,
    # then passes the remaining arguments to the compiler with -o appended.
    link, = [shlex.split(line)[5:] for line in dry.splitlines()
             if line.startswith("sh tools/produce.sh build/terminal link ")]
    assert [p for p in link if p.endswith((".a", ".o"))] == ["build/"+f for f in files]
    variants = {}
    for i in range(12):
        dest = out/f"default-{i}"/"terminal"
        dest.parent.mkdir()
        command = link + ["-o", str(dest)]
        print("link", *command, flush=True)
        sp.run(command, check=True)
        sp.run(["codesign", "--verify", dest], check=True)
        key = digest(dest)
        if key not in variants:
            compare(b/"terminal", dest)
        variants.setdefault(key, []).append(i)
    print("variants", variants)
    assert len(variants) == 1 and digest(b/"terminal") in variants
    assert digest(a/"terminal") == digest(b/"terminal")


if __name__ == "__main__":
    main()
