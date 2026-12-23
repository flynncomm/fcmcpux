# FCMCPUx

**FLYNNCOMM: Master Control Program User Experience**

FCMCPUx is a native C library in development for building interactive system
consoles. Its first target is the [single-shell edition of eDEX-UI][reference]:
one terminal at the center, live system and network panels on either side,
and a file browser and touch keyboard below.

The goal is to keep typing responsive while output scrolls, charts update,
and the FLYNNCOMM Globe turns, all at the original animation cadence.

**Status: native prototype.** The library lays out five panels and caches a
grid of cells on the GPU. The Input Lab preview accepts printable ASCII
and shows the last repaint size and frame times. It opens no shell or PTY
and never executes typed text. The console below is the longer-term goal.

## Build and try Input Lab

Tested on Apple silicon with macOS, Xcode Command Line Tools, Git and GNU
Make. The first build fetches the Clay and raylib revisions pinned in the
[Makefile](Makefile) into `.deps/`. Build products stay in `build/`.

```sh
make -j4
make run
```

Type or click the on-screen keys. **F1** fills the grid with a test pattern,
**F2** scrolls one row, **F3** clears the buffer, and **Esc** exits. Resizing
can crop text. The preview is a scratch space with no persistent history.

| Command | Check |
| --- | --- |
| `make test` | Layout, hit testing, and changed cells in both default and portable builds. No window required. |
| `make smoke` | Opens two short-lived windows in sequence to compare partial and full redraws, exercise controls, and resize the preview. |
| `make benchmark` | Times cell comparisons on a 145 × 33 grid. Excludes drawing, shell I/O, and display latency. |

The static library is `build/libfcmcpux.a`. [fcmcpux.h](include/fcmcpux.h)
provides layout, picking, and changed spans. [fcmcpux_raylib.h](include/fcmcpux_raylib.h)
adds the render texture and a callback for painting a span. See the
[preview](examples/preview.c) for the lifecycle of both.

## The first console

- **One visible shell, one native pseudoterminal (PTY).** Start the shell
  only when the window is visible and ready for input. Keep the running
  program and scrollback intact across theme and layout changes.
- **Live monitoring.** Show CPU usage, memory, processes, and network traffic
  alongside the globe. Keep local monitoring available offline and make
  external network checks opt-in.
- **Files and input.** Browse directories without sending commands to the
  shell. Support physical and on-screen keyboards. In password mode,
  suppress key highlights and typing sounds.

## Library design

[Clay](https://github.com/nicbarker/clay) lays out the panels on resize.
Drawing and hit testing share the same pixel boundaries.
[raylib](https://github.com/raysan5/raylib) provides the window, input,
and drawing.

Clay treats the center grid as one rectangle. Each cell has a 32-bit ID
representing its appearance. The renderer finds the first and last change
in each row and repaints just that span. If every cell matches, it reuses
the texture without switching framebuffers.

We still need to choose a terminal engine to interpret escape sequences,
maintain scrollback, and encode input for the shell. Wide characters,
ligatures, and selections also need a full text renderer.

On AArch64 with **Arm NEON**, the row comparison skips matching blocks of
16 cells. A portable C implementation handles other targets. Each optimized
routine must match the portable implementation and demonstrate a repeatable
speed improvement on real hardware.

## How we'll measure speed

**No guessing. No estimating. Measure, always.**

We'll alternate runs of FCMCPUx and [eDEX-UI at `3f3586f`][reference] on
the same machine with the same display settings, Tron theme, and live
dashboard. In each 12-second run, the shell will print 12,000 colored lines
in a visible 145 × 33 terminal while the test sends 60 timed keystrokes.

For each keystroke, we'll time how long it takes the renderer to submit
the shell's reply for drawing. We'll report the median and 95th percentile
alongside frame intervals and total application CPU time. Measuring when the
pixels appear on the display is a separate test.

A speedup counts only if we preserve terminal output, appearance, input
behavior, and update cadence. We'll retain the source, build settings,
workloads, and results for every experiment, including failed attempts.

## Origins and licensing

Gabriel “Squared” Saillard created [eDEX-UI](https://github.com/GitSquared/edex-ui).
The FLYNNCOMM Globe builds on Robert Scanlon's [globe and hexasphere work][globe].

eDEX-UI is licensed under [GPLv3][gpl]. FCMCPUx has no declared license yet.
Any reused code, fonts, artwork, or audio must retain the applicable
licenses and credits.

[reference]: https://github.com/anjaustin/edex-ui/tree/3f3586fe1654073bbfd511137d1c9ba958590e8b
[globe]: https://github.com/anjaustin/edex-ui/blob/3f3586fe1654073bbfd511137d1c9ba958590e8b/src/assets/licenses/globe.txt
[gpl]: https://github.com/anjaustin/edex-ui/blob/3f3586fe1654073bbfd511137d1c9ba958590e8b/LICENSE
