# FCMCPUx

**FLYNNCOMM: Master Control Program User Experience**

FCMCPUx is a native C library in development for building interactive system
consoles. Its first target is the [single-shell edition of eDEX-UI][reference]:
one terminal at the center, live system and network panels on either side,
and a file browser and touch keyboard below.

The goal is to keep typing responsive while output scrolls, charts update,
and the FLYNNCOMM Globe turns, all at the original animation cadence.

**Status: design stage.** There is no buildable library or demo yet.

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

[Clay](https://github.com/nicbarker/clay) will lay out the panels and handle
scrolling and pointer hit testing. [raylib](https://github.com/raysan5/raylib)
will provide the window, input, audio, and 2D and 3D drawing.

Clay will lay out the terminal as a single rectangle. Inside it, a dedicated
renderer will draw the text grid, including wide characters, ligatures,
selections, and the cursor. The renderer can then update a row without
recalculating the layout of the whole console.

We still need to choose the terminal engine that will interpret escape
sequences, maintain scrollback, and encode input for the shell.

We'll start with portable C and use **Arm NEON** where profiling identifies
a bottleneck. Each optimized routine must match the portable implementation
and demonstrate a repeatable speed improvement on real hardware.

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
