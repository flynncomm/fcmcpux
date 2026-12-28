"""Run libvterm's upstream t/ suite against either fixed-row engine.

39 of 42 upstream files run byte-for-byte unmodified. Three files carry
expectations for libvterm's own profile rather than FCMCPUx's documented
reference profile; only their expected output is adjusted in staged copies:
  * 10state_putglyph.test and 61screen_unicode.test: 8 code points per cell
    (excess combining marks replace the last slot with U+FFFD) and the legacy
    Unicode 6 width table (U+1F600 width 1).
  * 31state_rep.test's final "REP till end of line" case: xterm and xterm.js
    DECAWM wrapping with glyph-count repeats, unlike upstream libvterm's
    non-wrapping column-bound loop. The first six upstream REP cases stay
    verbatim. Expected cells are computed from row-major wrapping, never
    captured from engine output.

Every source replacement is count-checked so a pin bump fails loudly instead
of silently skipping an expectation.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

from compatibility import check_engine

if not __debug__:
    sys.exit("Terminal tests require Python assertions")
assert len(sys.argv) >= 3 and sys.argv[3:] in ([], ["--compat"])
build = Path(sys.argv[1]).resolve()
vterm = Path(sys.argv[2]).resolve()
compat = sys.argv[3:] == ["--compat"]
name = "vterm-t-harness-compat" if compat else "vterm-t-harness"
harness = (build / name).resolve()
runner = vterm / "t" / "run-test.pl"
assert harness.is_file() and runner.is_file()
# The upstream harness links directly to the engine, without FcmTerminal.
check_engine(harness, "compat" if compat else "shipping", wrapper=False)


def replace_once(text, old, new):
    count = text.count(old)
    assert count == 1, f"expected 1 match, found {count}: {old[:120]!r}"
    return text.replace(old, new)


def profile_adjust(name, text):
    if name == "10state_putglyph.test":
        text = replace_once(
            text,
            "  putglyph 0x1f600 2 0,0\n  putglyph 0x20 1 0,2\n",
            "  putglyph 0x1f600 1 0,0\n  putglyph 0x20 1 0,1\n",
        )
        old = "  putglyph 0x65," + ",".join(["0x301"] * 5) + " 1 0,0"
        new = "  putglyph 0x65," + ",".join(["0x301"] * 6) + ",0xfffd 1 0,0"
        return replace_once(text, old, new)

    if name == "61screen_unicode.test":
        text = replace_once(
            text,
            "{0x65,0x301,0x302,0x303,0x304,0x305}",
            "{0x65,0x301,0x302,0x303,0x304,0x305,0x306,0xfffd}",
        )
        old = "{0x65," + ",".join(["0x301"] * 5) + "}"
        new = "{0x65," + ",".join(["0x301"] * 6) + ",0xfffd}"
        return replace_once(text, old, new)

    if name == "31state_rep.test":
        directive = '!REP till end of line\nRESET\nPUSH "a\\e[1000bb"\n'
        assert text.count(directive) == 1
        # Confirm the upstream non-wrapping expectation is what we are replacing.
        marker = "  putglyph 0x62 1 1,0\n"
        replace_once(text, marker, marker)
        start = text.index("!REP till end of line\n")
        tail = ""
        end_marker = text.find("\n__END__", start)
        if end_marker != -1:
            tail = text[end_marker + 1:]
        # 1 initial 'a' plus 1000 repeated 'a' glyphs on an 80-column screen:
        # glyph k lands at (k // 80, k % 80); 'b' follows at (12, 41).
        expected = "".join(
            f"  putglyph 0x61 1 {k // 80},{k % 80}\n" for k in range(1001)
        )
        expected += "  putglyph 0x62 1 12,41\n\n"
        return text[:start] + directive + expected + tail

    return text


tests = sorted((vterm / "t").glob("*.test"))
assert len(tests) == 42, f"expected 42 upstream test files, found {len(tests)}"
overridden = {"10state_putglyph.test", "61screen_unicode.test", "31state_rep.test"}
env = dict(os.environ, LC_ALL="C")
failures = []

with tempfile.TemporaryDirectory(prefix="vterm-tests.", dir=build) as tmp:
    stage = Path(tmp)
    # The Perl runner passes -e to open2 as a single command string. Keep
    # the checkout path (which can contain spaces) out of that string.
    executable = os.path.relpath(harness, stage)
    assert executable == "../" + name
    for source in tests:
        text = profile_adjust(source.name, source.read_text())
        dest = stage / source.name
        dest.write_text(text)
        proc = subprocess.run(
            ["perl", str(runner), "-e", executable, dest.name],
            cwd=stage, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, timeout=60,
        )
        out = proc.stdout
        bad = (
            proc.returncode != 0
            or "Test failed" in out
            or "Harness exit" in out
            or "Bail out" in out
            or "AddressSanitizer" in out
            or "runtime error:" in out
        )
        if bad:
            failures.append((source.name, proc.returncode, out))

if failures:
    for name, rc, out in failures:
        print(f"FAIL: {name} (rc={rc})", file=sys.stderr)
        print(out, file=sys.stderr)
    sys.exit(1)

engine = "fcmcpvterm compatibility" if compat else "patched libvterm"
print(f"PASS: 42 upstream libvterm test files against {engine} "
      "(39 verbatim, 3 explicit profile expectation files; no window or PTY)")
