# Your FCMCPUx console

Run these commands here on a Mac matching `fcmcpux/manifest.json` with
Xcode Command Line Tools. The project builds offline.

```sh
make check    # Verify the SDK, compile, and test without a display
make run      # Open a local scratch pad. Type ASCII; Esc exits.
make bundle   # Build and verify build/Console.app for local use
```

Start in `main.c`. Change `hello` for your first edit. Replace the sample
readouts in `panels()` with your own data. `frame()` handles input and
draws the window. `paint()` fills changed cells. No text goes to a shell.
`make smoke` draws one frame on a desktop.

The default deployment target comes from `FCMCPUX_MINIMUM_MACOS` in
`fcmcpux/fcmcpux.mk`. You can set `MACOSX_DEPLOYMENT_TARGET` to a newer
minimum. Each `make bundle` replaces the entire local `Console.app` after
verification. Add your resources to the build recipe so they survive rebuilds.

Your files are `main.c`, `Makefile`, `Info.plist` and this guide. Change
the example bundle identifier before shipping. The local ad hoc signature
is for testing; public distribution needs your own signing and notarization.

Keep `fcmcpux/` together. To upgrade, run `make update APP="/path/to/this project"`
from a newer FCMCPUx source checkout, then run `make check` here. Alternatively,
replace only `fcmcpux/` from a trusted SDK package. Keep the old directory
until you've tested the upgrade. Keep `fcmcpux/licenses/` with your app.
The starter and original framework code are MIT licensed; see
`fcmcpux/licenses/NOTICE.md` for third-party terms.
