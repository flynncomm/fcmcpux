# Maintaining FCMCPUx

Run commands from the repository root. The desktop target is macOS with
Xcode Command Line Tools, Git, Python 3.9+ and Perl. The project uses GNU
Make 3.81 and Python's standard library.

## Build and test

- `make help` lists entry points. `make doctor-json` runs offline and prints
  one JSON object on stdout. Schema 1 has `ok` and `checks[]` with `name`,
  `ok` and `detail`. Dependency checks also have `revision` and `cached`.
  A missing checkout is normal. `make -j4 deps` fetches and verifies the
  three public dependencies.
- `make -j4 BUILD=build/agent fcmcpvterm` tests and builds the optional
  development console. Its first build needs a local `FCMCPVTERM` clone
  (default `../fcmcpvterm`). See the [engine profiles](README.md#fcmcpvterm-development-build).
- `make -j4 BUILD=build/agent check strict desktop-tests check-sdk` runs the
  headless suite, compiles the window tests, and tests an offline consumer.
  A nonzero exit means failure. Choose a separate relative `BUILD` without
  spaces for each concurrent configuration.
- `make BUILD=build/agent test-display demo-display display-kit` works
  without fetching desktop dependencies. Keep `src/display.c` freestanding.
  The [board guide](examples/display/README.md) covers the separate vendor
  tools for `remote`, `capture`, `both` and the RAM-only S3 probe. Build
  the S3 panel image separately. Host tests cannot verify wiring.
- `make BUILD=build/agent test-canvas test-studio` runs offline. `./fcm dev`
  opens a local Studio preview; `./fcm test --frames 30` stays headless.
  `./fcm build` creates the separate Observatory test APK. Always specify
  an authorized serial or transport ID for device work. See the
  [Studio guide](examples/observatory/README.md).
- `make -C examples/display/android check` tests the Android panel and
  host protocol offline. `apk` needs the Android SDK, NDK and JDK 17.
  Never package the local test signing key or install on an implicit device.
  `showcase` and `check-physics` opt into pinned Box2D; `freedoom-host`
  builds a separate GPL host without game data. `make btop-host` builds
  the macOS monitor. See the [USB instructions](examples/display/README.md#android-showcase).
- `make -j4 BUILD=build/agent new APP=build/agent/demo` creates an editable
  project in a fresh directory. `make -C build/agent/demo check` needs no
  display. `make -C build/agent/demo bundle` also signs a local `.app`.
- Keep window tests serial on a focused 2× desktop. `make check-desktop`
  uses isolated Bash sessions. `make terminal` runs the user's actual login
  shell. The hosted clipboard test changes the system pasteboard.

## Where changes belong

- `include/` is the public C/C++ contract. `src/` owns layout, row changes,
  surfaces and the terminal model. `examples/` owns the PTY, OS integrations,
  dashboard and example rendering. Keep process startup out of the SDK.
- `tools/starter/` is the project template. `tools/sdk.py` generates the
  Make and pkg-config files, `manifest.json` and checksums. Edit the sources
  and rerun `make sdk`. `make update APP=...` only replaces an intact
  `fcmcpux/` directory. Test changes in `tests/sdk.py`.
- Pins and `SDK_VERSION` live in `Makefile`. For a pin change, review the
  corresponding `tools/vterm/`, `tools/fcmcpvterm/` or `tools/glfw/` patches, notice ranges in
  `tools/notices.py`, and `NOTICE.md`. Keep `.deps/` checkouts pristine.
  Run the [cold-build and relink checks](README.md#checks) for build changes.
- Ship only the generated package and checksum. Keep license notices.
  Exclude example artwork, fonts, local data and `.git/research/`.
