"""Run independent terminal groups; require a clean profile before migration."""
from pathlib import Path
import hashlib
import re
import struct
import subprocess
import sys


def check_engine(program, profile, *, wrapper=True):
    # The two engines implement the same public API. A shipping binary
    # substituted for the candidate would pass the behavioral checks.
    symbols = subprocess.check_output(["nm", "-g", program], text=True, timeout=30)
    defined = set(re.findall(r"^\S+\s+T\s+_?(\w+)$", symbols, re.MULTILINE))
    required = {"vterm_screen_get_cell"}
    if wrapper:
        required.add("fcm_terminal_feed")
    # The constructor is supplied by the engine and called by the wrapper.
    # A cluster accessor alone identifies both development profiles.
    common = "vterm_new_with_allocator"
    compat = common + "_compat"
    cluster = "vterm_screen_get_cluster"
    markers = {"shipping": {common}, "modern": {common, cluster}, "compat": {compat, cluster}}
    found = defined & {common, compat, cluster}
    if not required <= defined or found != markers[profile]:
        sys.exit(f"Unexpected terminal engine in {program}: expected {profile}, found {sorted(found)}")


def observations():
    """Required labels, independent of the two programs producing the data."""
    # Byte lengths, including incomplete UTF-8 and escape sequences.
    lengths = (24, 14, 7, 19, 53, 26, 23, 50, 17, 24, 24, 24, 19, 21, 23, 19, 32, 38,
               30, 33, 11, 23, 47, 34, 31, 40, 28, 30, 22, 23, 29, 30, 21, 17, 18, 16, 13)
    for i, length in enumerate(lengths):
        for cut in range(length + 1):
            for phase in ("prefix", "final"):
                yield f"split/{i}/{cut}/{phase}"
    for width in range(2, 12):
        for glyph in range(4):
            for mode in range(4):
                for phase in ("repeat", "history"):
                    yield f"{phase}/{width}/{glyph}/{mode}"
    for text in range(4):
        for old in range(4, 13):
            for new in range(2, 15):
                for phase in ("resize", "restore"):
                    yield f"{phase}/{text}/{old}/{new}"
    for mode in range(5):
        for i in range(20):
            yield f"credit/{mode}/{i}"
    for cols in range(2, 15):
        for rows in range(2, 7):
            for phase in ("alternate", "primary", "grow"):
                yield f"{phase}/{cols}/{rows}"
    for mode in range(3):
        for mods in range(8):
            yield f"input/{mode}/{mods}"
    for i, steps in enumerate(((15, 13), (25, 9), (25, 12), (23, 8),
                               (14, 8), (23, 8), (19, 0), (7, 35), (17, 13), (3, 6),
                               (17, 13), (11, 13), (6, 6), (14, 8), (22, 8), (20, 8),
                               (6, 13), (5, 11), (7, 5), (6, 5))):
        for step, length in enumerate(steps):
            for j in range(length):
                yield f"redraw/{i}/{step}/{j}"
            yield f"redraw/{i}/{step}/end"


def check_inventory(records, profile):
    labels = list(observations())
    cell = re.compile(rb"\d+:[0-9a-f]+/[0-9a-f]+/[012]/\d+/\d+/\d+(?:\.[0-9a-f]+){8}")
    if len(records) != len(labels):
        sys.exit(f"{profile}: expected {len(labels)} terminal views, got {len(records)}")
    for label, record in zip(labels, records):
        name, _, view = record.partition(b" ")
        header = re.match(rb"(?:[0-9a-f]{2})* ([1-9]\d*)x([1-9]\d*) h\d+\+\d+ a[01] @-?\d+,-?\d+ ", view)
        if name != label.encode() or not header:
            sys.exit(f"{profile}: expected observation {label}, got {record[:70]!r}")
        cols, rows = map(int, header.groups())
        fields = view[header.end():].split(b" ")
        if len(fields) != rows * (cols + 1):
            sys.exit(f"{profile}: incomplete terminal view at {label}")
        for i, field in enumerate(fields):
            if i % (cols + 1) == 0:
                if field not in (b"+", b"|"):
                    sys.exit(f"{profile}: missing wrap flag at {label}")
            elif not cell.fullmatch(field):
                sys.exit(f"{profile}: incomplete cell at {label}")


def edit_parity(build):
    # Bound peak memory while comparing all bytes, including per-cell IDs.
    header = struct.Struct("=10i")
    batch = 250
    cells = 0
    for first in range(0, 10000, batch):
        a, b = (subprocess.check_output([build / name, "--edits", str(first), str(batch)], timeout=30)
                for name in ("parity", "parity-compat"))
        offset = 0
        for trial in range(first, first + batch):
            for step in range(32):
                case, index, cols, rows, *_, replies = header.unpack_from(a, offset)
                if (case, index) != (trial, step) or not (2 <= cols <= 16 and 2 <= rows <= 7 and 0 <= replies <= 64):
                    sys.exit(f"Incomplete edit trace at sequence {trial}, step {step}")
                cells += cols * rows
                end = offset + header.size + replies + rows + cols * rows * (4 + 44)
                if end > len(a) or a[offset:end] != b[offset:end]:
                    sys.exit(f"Terminal edit mismatch at sequence {trial}, step {step} (zero-based)")
                offset = end
        if offset != len(a) or offset != len(b):
            sys.exit(f"Unexpected edit trace length in batch {first}")
    if cells != 12997386:
        sys.exit(f"Mixed edit corpus changed: {cells:,} cells")
    print(f"Parity: 10,000 mixed edit sequences, 320,000 terminal views with replies, {cells:,} cells")


def parity(build):
    count = 0x110000
    check_engine(build / "parity", "shipping")
    check_engine(build / "parity-compat", "compat")
    reference, candidate = (subprocess.check_output([build / name], timeout=60)
                            for name in ("parity", "parity-compat"))
    if min(len(reference), len(candidate)) <= count:
        sys.exit("Incomplete width or view comparison")
    if reference[:count] != candidate[:count]:
        cp = next(i for i in range(count) if reference[i] != candidate[i])
        sys.exit(f"Width or combining classification changed at U+{cp:04X}")
    # Pin the independent shipping control even if both runs omit the same data.
    legacy = "99d4e7c60cc962c1ea8c1d18f6c66cd547ad9ad4d559757344e8226ddcdd790f"
    if hashlib.sha256(reference[:count]).hexdigest() != legacy:
        sys.exit("Shipping width or combining classifications changed")
    expected, actual = reference[count:].splitlines(), candidate[count:].splitlines()
    if len(expected) != len(actual):
        sys.exit(f"Terminal view count changed: {len(expected)} vs {len(actual)}")
    check_inventory(expected, "shipping")
    check_inventory(actual, "compat")
    for a, b in zip(expected, actual):
        if a != b:
            sys.exit(f"Terminal view mismatch: {a.split()[0].decode()}\n"
                     f"shipping: {a.decode()}\ncompatibility: {b.decode()}")
    print(f"Parity: {count:,} code points and {len(expected):,} terminal views with replies")
    edit_parity(build)


def run(build, strict):
    groups = subprocess.check_output([build / "test-terminal", "--list-groups"], text=True).splitlines()
    required = {"margins", "erase_wrap", "selective_erase", "sync_output", "history_video",
                "cluster_history", "parser_security", "repeat_budget", "buffers", "wrapped",
                "repeat_glyphs", "boundaries", "model", "inverse_colors", "backgrounds", "chunks",
                "charsets", "reset_screens", "history", "protected_wraps", "combined_scalars",
                "saved_cursor", "mode_reports", "wide_edits", "wide_erase", "double_width"}
    if set(groups) != required or len(groups) != len(required):
        sys.exit("Missing or duplicate terminal groups")
    known = {"margins", "parser_security", "repeat_budget", "wrapped", "repeat_glyphs",
             "boundaries", "charsets", "copy_rows", "saved_cursor", "mode_reports", "protected_wraps"}
    # The flags choose assertions only. Both fcmcpvterm variants link the
    # same test objects; the archived wrapper and engine choose the behavior.
    rows = [("", False, "shipping"), ("-fcmcpvterm", True, "development"),
            ("-fcmcpvterm-compat", False, "migration")]
    if not strict:
        rows.append(("-fcmcpvterm", False, "modern-vs-shipping"))
    differences = set()
    failures = []
    for suffix, profile, label in rows:
        engine = build / ("test-terminal" + suffix)
        copy = build / ("test-input" + suffix)
        if label != "modern-vs-shipping":
            linked = "modern" if profile else "compat" if suffix else "shipping"
            check_engine(engine, linked)
            check_engine(copy, linked)
        if subprocess.check_output([engine, "--list-groups"], text=True).splitlines() != groups:
            sys.exit(f"{label}: inconsistent terminal test groups")
        tests = [(name, [engine, *(["--fcmcpvterm"] if profile else []), "--group", name])
                  for name in groups]
        tests.append(("copy_rows", [copy, "--copy-reflow" if profile else "--copy-rows"]))
        passed = 0
        for name, command in tests:
            proc = subprocess.run(command, capture_output=True, text=True, timeout=60)
            if proc.returncode == 0:
                passed += 1
                continue
            print(f"{label}/{name}: {proc.stderr.strip()}", flush=True)
            expected = (proc.stderr == "Selection after resize includes the next hard line\n"
                        if name == "copy_rows" else
                        re.fullmatch(r"tests/terminal\.c:\d+: profile: .+\n", proc.stderr))
            if label == "modern-vs-shipping" and proc.returncode == 1 and expected:
                differences.add(name)
            else:
                failures.append(f"{label}/{name} (exit {proc.returncode})")
        print(f"{label}: {passed}/{len(tests)} passed ({len(groups)} model groups and copy)")
    if differences:
        print("Modern profile differences:", ", ".join(sorted(differences)))
    if failures:
        sys.exit("Migration blocked: " + ", ".join(failures))
    if not strict and differences != known:
        sys.exit("Compatibility changed; review the matrix and documentation")
    if strict:
        check_engine(build / "test-allocation-fcmcpvterm", "modern")
        check_engine(build / "test-allocation-fcmcpvterm-compat", "compat")
        parity(build)


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[2:] not in ([], ["--strict"]):
        sys.exit("Usage: tests/compatibility.py BUILD [--strict]")
    run(Path(sys.argv[1]), sys.argv[2:] == ["--strict"])
