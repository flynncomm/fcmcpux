# Building and comparing terminal engines

For a first program, use the [headless C example](../tools/starter/README.md#try-the-terminal-without-a-window).
For a real Bash session, see [running the console](../README.md#run-the-live-terminal-on-macos).
The build and test commands below run from the FCMCPUx root on macOS and
leave the interactive console closed.

## Choose one engine per executable

| Consumer | Link in this order | Engine |
| --- | --- | --- |
| Generated or unpacked starter | `fcmcpux/lib/libfcmcpux.a` in the app | Patched libvterm 0.3.3 |
| Default console, `btop-host` or a source build of the model | `build/libfcmcpux_terminal.a` then `build/libvterm.a` | Patched libvterm 0.3.3 |
| Development console or a source build testing reflow | `build/libfcmcpux_fcmcpvterm.a` | Patched fcmcpvterm v0.3.0 |
| Compatibility console, monitor or a source build testing SDK behavior | `build/libfcmcpux_fcmcpvterm_compat.a` | Patched fcmcpvterm v0.3.0, fixed rows |

The source paths assume the default `BUILD=build`. `make sdk` puts the
starter's combined archive in `build/sdk/lib/libfcmcpux.a`. The source
tree's `build/libfcmcpux.a` contains the core and graphics interfaces and
leaves the terminal separate.
All choices expose [the same application API](../include/fcmcpux_terminal.h).
Each archive must use its own private headers and cell layout. Mixing
archives can select the wrong implementation even when the link succeeds.
The two fcmcpvterm builds share a verified source copy. The Makefile
defines `FCM_VTERM_COMPAT` for the compatibility objects only. There are
eight inline scalars in that build and six plus a cluster handle in the
modern build. Applications select a single archive at link time.

## Run both profiles

The shipping checks use only the three public dependencies:

```sh
make doctor
make -j4 deps
make -j4 BUILD=build/compare check strict desktop-tests check-sdk
```

`doctor` works offline. A missing public checkout passes with `cached: false`
in `make doctor-json`; `deps` fetches it. Neither command checks the optional
engine. `desktop-tests` compiles the window tests. The copy checks exercise
selection in memory without changing the system clipboard.

For the first development build, point `FCMCPVTERM` at a local Git
repository containing the commit pinned by `FCMCPVTERM_REV` in the
[Makefile](../Makefile). To check a clone with the release tag:

```sh
engine=../fcmcpvterm
git -C "$engine" rev-parse --show-object-format 'v0.3.0^{commit}'
make verify-fcmcpvterm FCMCPVTERM="$engine"
make -j4 BUILD=build/compare test-fcmcpvterm
make -j4 BUILD=build/compare fcmcpvterm fcmcpvterm-compat
make -j4 BUILD=build/compare compare-engines check-migration
```

Use Git with SHA-256 repository support. The Git command should print
`sha256` and the pinned commit. The build imports that commit by ID, so
a tag is optional. It ignores edits and the checked-out branch.
`verify-fcmcpvterm` imports a missing pin into `.deps/` locally and verifies
an existing cache without consulting the clone. Changing `FCMCPVTERM`
alone leaves both the pin and the default console unchanged.

`test-fcmcpvterm` and `test-fcmcpvterm-compat` run model and allocation
checks with no graphics dependencies. `fcmcpvterm` also tests copying
through reflow and builds `build/compare/terminal-fcmcpvterm`.
`fcmcpvterm-compat` tests copying through fixed-row resize and builds
`terminal-fcmcpvterm-compat` and `btop-host-fcmcpvterm-compat` in the same
directory. Launching either console starts `/bin/bash --login -i` under
your account. Building the monitor leaves the USB link closed.

### If a build fails

- **`Set FCMCPVTERM` or missing commit:** Check the path from the project
  root. A source archive lacks the Git objects. A shallow clone may lack
  the pinned commit. Use a local clone containing it.
- **`Unverified dependency`:** Preserve the named checkout outside `.deps/`
  and retry the corresponding verification target. Check for edits, extra
  files and symlinks. Leave other dependencies and local work intact.
- **Patch rejected:** Compare the pin with the patch's original source.
  Patches apply with zero fuzz to copies under `$(BUILD)/vterm/` or
  `$(BUILD)/fcmcpvterm/`. Edit the [shipping patches](../tools/vterm/) or
  [development patches](../tools/fcmcpvterm/); the build replaces generated copies.
- **Unexpected rebuild:** Compare flags, toolchain, `SDKROOT`, `CPATH` and
  `LIBRARY_PATH` in the two launch environments. Each generated patch target
  stores the exact input beside it as `.applied`. Missing or changed inputs
  invalidate that target and its dependents. Use a separate
  relative `BUILD` without spaces for each concurrent configuration.

## Check shipping compatibility

The [profile table](../README.md#fcmcpvterm-development-build) lists the
expected differences. The executable selects the engine **at link time**.
The arguments below select the **expected behavior** in the test harness.

| Test in `build/compare/` | Expectations |
| --- | --- |
| `test-terminal` and `test-input --copy-rows` | Shipping engine, shipping behavior |
| `test-terminal-fcmcpvterm --fcmcpvterm` and `test-input-fcmcpvterm --copy-reflow` | Modern build, modern behavior |
| `test-terminal-fcmcpvterm-compat` and `test-input-fcmcpvterm-compat --copy-rows` | Compatibility build, shipping behavior |
| `test-terminal-fcmcpvterm` and `test-input-fcmcpvterm --copy-rows` | Modern build, shipping behavior (diagnostic only) |

`make compare-engines` checks the linked engine symbols with `nm` and
requires the first three rows to pass all 26 model groups and the copy
test. The last row tracks 11 groups with deliberate differences between
profiles. Only that diagnostic row permits a marked mismatch. The
command fails if the set changes, including when a difference disappears.
Review [the matrix](../tests/compatibility.py) when updating either profile.
To isolate one case:

```sh
build/compare/test-terminal --list-groups
build/compare/test-terminal-fcmcpvterm-compat --group margins
build/compare/test-terminal-fcmcpvterm --fcmcpvterm --group margins
```

The manual **Native checks** workflow offers an `engines` input on `main`.
It requires a self-hosted ARM64 Mac labeled `fcmcpvterm` with `FCMCPVTERM`
pointing to a local repository containing the pin. Ordinary CI needs only
the public checkouts.

`make BUILD=build/compare check-migration` runs the first three rows, both
fcmcpvterm allocation suites and the extra modern history checks. It runs
libvterm's 42 upstream files on both fixed-row engines using [one set of
expectations](../tests/vterm.py). Both runs keep 39 files verbatim and
use the same three existing adjustments for width, cell capacity and REP.
Use `make test-vterm-compat` to run just the candidate's upstream tests.
The gate checks each executable's linked constructor and cluster accessor,
including the allocation and upstream test programs. The compatibility
constructor has a distinct symbol so substituting the modern build fails.

The gate also runs [the comparison program](../tests/parity.c) separately with
patched libvterm and the compatibility archive. It compares width and
combining classification for U+0000 through U+10FFFF, then every observed
cell, revision ID, cursor, wrap flag, history count, scroll offset, screen
choice and reply for the same inputs. Any difference fails this gate.
The runner also checks the shipping classification digest and an independent
list of 4,082 view labels in order. It checks the shape of each row and cell,
so identical omissions in both outputs can fail the gate. The comparisons
cover split writes, redraws after each byte, repeated glyphs, work limits,
cursor and mode reports, primary and alternate screen resizes, keys, paste
and focus reports. A second comparison runs 10,000 deterministic sequences
of 32 mixed operations, including insertions, deletions, color changes,
scrolling and resizes. It checks 320,000 views and 12,997,386 cells.
The failure message gives the zero-based sequence and step. To replay one
sequence, run each `parity` executable with `--edits INDEX 1`; the output
is binary and intended for comparison on the same host. These tests do
not cover every terminal program or input stream.

When reviewing a new pin, check these cases in [the model tests](../tests/terminal.c):

- `margins` and `boundaries`: occupied right margins, split accents, emoji
  clusters and widths with wrapping disabled.
- `wide_edits`: preserve neighboring characters when an edit splits a wide
  glyph. `wide_erase` checks the colors and decoration of both resulting
  blanks. `erase_wrap` and the copy test check line breaks. `saved_cursor`
  checks protection and colors on cropped live and restored rows.
- `double_width`: preserve DEC double-width line geometry on height changes
  and discard a glyph cut by its new right margin, including after scrollback.
- `wrapped`, `repeat_glyphs` and `repeat_budget`: explicit line feeds,
  resizing, and whether REP can continue onto another row. The compatibility
  archive allows a burst of 16,384 units, charges glyph, insert-shift and
  scroll work, and replenishes one unit per input byte.
- `parser_security` and `charsets`: numeric parameter limits and the
  handling of an unfinished UTF-8 character interrupted by a style change.
- `saved_cursor` and `mode_reports`: pending wraps, the inactive primary
  screen, soft reset, character sets, margins, query replies and RGB slots.
- `protected_wraps`: distinguish an early wrap before a protected wide
  glyph from a blank left by cropping. After widening, fixed rows keep the
  join across the new padding; reflow can put both glyphs on the same row.
- `combined_scalars`: check the eight-scalar limit, overflow marker, REP
  and history with clustering disabled in the modern build.

Keep the shared checks for selective erase, inverse colors and synchronized
output. [Copy tests](../tests/input.c) check the bytes selected before and
after widening. The fixed-row selection still spans three rows; reflow
packs the same text into two. Extending either selection onto the next
hard line must add exactly one newline. [Allocation tests](../tests/allocation.c)
target the saved row allocation directly because the engines allocate
different numbers of blocks before pushing history.

Keep patched libvterm as the default until the compatibility checks pass
and the candidate has a distribution path that works without access to
the private repository. Before switching, test a standalone SDK and USB
monitor built with the candidate, review [licenses](../NOTICE.md#live-terminal)
and run the [focused desktop suite](../README.md#checks) against it.
`make check-sdk` and `make check-desktop` still use the shipping engine.

## Verify a packaged SDK

Use the checkout that produced the package. The shipping checks above
put both files in `build/compare/`. For a [downloaded SDK](../README.md#sharing-and-upgrading),
use the directory containing the archive and checksum instead. Stop if
the checksum fails.

```sh
shasum -a 256 tools/vterm/*.patch
(
    cd build/compare &&
    shasum -a 256 -c fcmcpux-sdk.tar.gz.sha256 &&
    tar -xOzf fcmcpux-sdk.tar.gz fcmcpux-starter/fcmcpux/manifest.json
)
```

Check `terminal.engine` (`libvterm`), `dependencies.libvterm` (`VTERM_REV`)
and each basename and digest in `terminal.patches_sha256`. The patch list
identifies the shipping terminal changes. The archive checksum covers the
entire starter, including its documentation. Get the checksum from a
trusted source. SDKs before 0.3.2 lack the `terminal` object.

`make check-sdk` runs the shipping model tests against the extracted library,
checks for development objects and verifies offline C and C++ consumers.
The [cold-build test](../README.md#checks) also exercises backdated patches
and compares restored packages. Its local SHA-256 repository is a fixture.
Run the development commands above to verify the actual pinned engine.
