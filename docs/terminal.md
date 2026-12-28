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

The source paths assume the default `BUILD=build`. `make sdk` puts the
starter's combined archive in `build/sdk/lib/libfcmcpux.a`. The source
tree's `build/libfcmcpux.a` contains the core and graphics interfaces and
leaves the terminal separate.
All three choices expose [the same application API](../include/fcmcpux_terminal.h).
The two engines have different private headers and cell layouts. Mixing
archives can select the wrong implementation even when the link succeeds.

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
make -j4 BUILD=build/compare fcmcpvterm
```

Use Git with SHA-256 repository support. The Git command should print
`sha256` and the pinned commit. The build imports that commit by ID, so
a tag is optional. It ignores edits and the checked-out branch.
`verify-fcmcpvterm` imports a missing pin into `.deps/` locally and verifies
an existing cache without consulting the clone. Changing `FCMCPVTERM`
alone leaves both the pin and the default console unchanged.

`test-fcmcpvterm` runs the model and allocation checks with no graphics
dependencies. `fcmcpvterm` includes those checks, tests copying through
reflow and builds `build/compare/terminal-fcmcpvterm`. Launching that
binary starts `/bin/bash --login -i` under your account.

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
  `LIBRARY_PATH` in the two launch environments. The build also fingerprints
  the contents of the shipping, development and Cocoa patches. Use a separate
  relative `BUILD` without spaces for each concurrent configuration.

## Check shipping compatibility

The [profile table](../README.md#fcmcpvterm-development-build) lists the
expected differences. The executable selects the engine **at link time**.
The arguments below select the **expected behavior** in the test harness.

| Test in `build/compare/` | Expectations |
| --- | --- |
| `test-terminal` and `test-input --copy-rows` | Shipping engine, shipping behavior |
| `test-terminal-fcmcpvterm --fcmcpvterm` and `test-input-fcmcpvterm --copy-reflow` | Development engine, development behavior |
| `test-terminal-fcmcpvterm` and `test-input-fcmcpvterm --copy-rows` | Development engine, shipping behavior |

The last row is a migration check. **Failures are expected with v0.3.0.**
The model test stops at the first mismatch: `margins` expects the final
`Z` to survive a wide glyph that cannot fit. The copy test stops at the
`copy_rows` assertion after widening an eight-column grid to ten columns.
Reflow puts the text on two rows. The original selection now also copies
`\nnext`. A passing `make fcmcpvterm` covers the middle row.

When reviewing a new pin, check these cases in [the model tests](../tests/terminal.c):

- `margins` and `boundaries`: occupied right margins, split accents, emoji
  clusters and widths with wrapping disabled.
- `wrapped`, `repeat_glyphs` and `repeat_budget`: explicit line feeds,
  resizing, and whether REP can continue onto another row.
- `parser_security` and `charsets`: numeric parameter limits and the
  handling of an unfinished UTF-8 character interrupted by a style change.

Keep the shared checks for selective erase, inverse colors and synchronized
output. [Copy tests](../tests/input.c) check the bytes selected while the
grid is narrow. [Allocation tests](../tests/allocation.c) target the saved
row allocation directly because the engines allocate different numbers of
blocks before pushing history.

Before switching the default, pass the migration checks or explicitly agree
on and document each change to the shipping contract. Rebuild and test the
standalone SDK and USB monitor, review [licenses](../NOTICE.md#live-terminal),
and run the [focused desktop suite](../README.md#checks) against the candidate.
Ordinary builds must continue to work without private repository access.

## Verify a packaged SDK

Use the checkout that produced the package. For an archive built by the
shipping commands above:

```sh
shasum -a 256 tools/vterm/*.patch
cd build/compare
shasum -a 256 -c fcmcpux-sdk.tar.gz.sha256
tar -xOzf fcmcpux-sdk.tar.gz fcmcpux-starter/fcmcpux/manifest.json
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
