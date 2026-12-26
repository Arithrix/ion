# Build and verification

Run these commands from the repository root. Every dependency that isn't part of the system is in `third_party/`.

## Requirements

- Linux, a C++20 compiler, CMake 3.25 or later, Ninja and pkg-config. The project checks for the `libpipewire-0.3` and `alsa` development packages. A running audio daemon and a controller are optional for tests and offline edits.
- `release` targets x86-64-v3 where applicable. Use `portable` for earlier x86-64 CPUs. For a build under instrumentation use `sanitize`. Each preset gets its own output folder. Allow several GB of free space for debug information.
- Python 3 enables the command-line and live terminal tests. The optional `librubberband.so.2` enables independent stretch and pitch. To check the library, run `./run song capabilities` and look for `"stretch": true`. R3 needs Rubber Band 3.

```sh
cmake --preset release
cmake --build --preset release
ctest --preset release
```

Substitute `portable` or `sanitize` on all three lines for the corresponding build. Presets use twelve compile jobs. On a smaller machine append `--parallel 4` to the build line. The sanitizer preset enables AddressSanitizer, UndefinedBehaviorSanitizer and leak detection. Run it in a normal Linux process environment where LeakSanitizer can inspect its own process. Avoid benchmarking under sanitizers or on a busy machine.

Reports from a sanitizer can go unseen: the screen tests read stderr as part of the picture, and CTest drops the output of tests that pass. Write them to files and look there afterwards: `ASAN_OPTIONS=log_path=/some/folder/asan` and `TSAN_OPTIONS=log_path=/some/folder/tsan`. UndefinedBehaviorSanitizer ignores `log_path` in GCC's builds, so use `UBSAN_OPTIONS=halt_on_error=1:abort_on_error=1`, or link in a `__ubsan_on_report` that writes to a file. Plant an error first to see that it arrives.

A test that waits for ion to quit uses `Terminal.finish()`, which keeps reading its screen. A terminal nobody reads fills up, and ion then waits for it for good.

`./run` builds missing binaries, then starts the program. Use `ION_REBUILD=1 ./run` after changing source. `ION_PRESET=portable ./run` uses the portable tree. To install elsewhere use `cmake --install build --prefix "$HOME/.local"`. Installation names the TUI `ion` and the CLI `ion-song`. Exports need both in the same directory. Installed applications can run without the source tree.

## Regenerate the tour

To regenerate the [visual tour](TOUR.md) in a separate directory, run `python3 -B tests/capture_ui.py build /tmp/ion-tour`. The script creates a private sample project and a proposal, enters actual keys through a pseudo-terminal and writes truecolor frames as SVG text. The inbox screenshot will contain a new date and IDs.

Exercise the complete example with `python3 -B tests/walkthrough_test.py`. This uses its own project directory and checks proposal retry, audible comparison through the silent clock, one manual note edit, readback and a ten-second WAV.

## What runs in CTest

| Group | Coverage |
| --- | --- |
| ion-tests | C++ DSP, MIDI, engine lifecycle, real-time allocation guard, saved projects, tracker timing, chord theory and controller entry, arrangement, automation, audio clips, rendering, recording, undo, UI interactions and snapshots |
| studio-exchange | Subprocess tests of the agent commands, schemas, cross-process revisions, protected edits, imports, MIDI and WAV files |
| studio-terminal | An interactive UTF-8 pseudo-terminal receiving actual key sequences and resize events while a second process edits projects |
| studio-mastering | Independent calibration signals, channel and peak reports, stem rollback and terminal navigation to a measured peak |
| studio-profile | Independent reconstruction of every stereo slice and peak from raw and normalized float WAV files. Terminal zoom, audition, pinning, mismatched timing, changed mix and row navigation |
| studio-dynamics | Independent 6 dB gain measurement, a muted external key, range silence, scoped report navigation, temporary detector monitoring and jumping to the affected row |
| studio-samples | Phrases found in a recording and placed in time, kept tempo copies, folder scan from a real terminal, independent CLI lookup, marked pad assignment, guarded replacement, undo, sampler and clip loading, rescan, tag persistence and repair of moved, renamed and duplicate files from Project Doctor |
| studio-songs | A song made the way the guide does it: short lists and schema, errors with what fits, the whole order at once, kit and fader levels, loudness, sections and the complete example |
| studio-listen | Section and track measurements, roles, covered parts, the picture and balancing |
| studio-freeze | Recording tracks, thawing on a change, exports that stay live, clean-up of old files |
| studio-keyboard | Letters that play and write notes on a real terminal, Alt and leader shortcuts, key releases |
| studio-live | Edits, playback and views in an open program from another process |
| studio-groups | Sample-by-sample sum of direct and group files, automation across route changes, source exports and failure recovery |
| studio-song-clips | Absolute and pattern audio across swing, repeats and a tempo change. Terminal split, byte-identical exports, media repair, collection and stale revisions |
| studio-next | Compare chord choices by direction, transfer slot operations, test neighbor context and confirm one terminal choice matches the agent result |
| studio-groove | Apply an extracted template, compare frozen and live sources, try a block, cancel, undo, reject collisions and verify that terminal and CLI save the same pattern |
| studio-setups | Starting instruments, reserved strips, preserved mixer settings, chord and pad auditions, pinning, terminal and agent agreement, single undo |
| studio-scenes | One chart and split through a layered arrangement in one request, then terminal layout, audition, local undo, naming, review, linking and exact project parity |
| studio-inspector | Empty project controls, strip activity, event navigation, gate tracing, single row and block audition and protection while following MIDI sync |
| studio-brief | Scoped agent handoff, repeated-pass protection, dense pagination, live terminal state and task proposals |
| studio-chart | Chord symbols and degrees, bars, audition, original references, protected replacement, transfer to Parts and exact CLI comparison |
| studio-chord-parts | Seven part layouts, solo, original and backing previews, numbered voice picks, overwrite protection and comparison with agent edits |
| studio-kits | Six synth drum families, terminal pad auditions, pattern comparison, kit and per-pad load, trigger maps, atomic errors, undo, import and agent parity |
| studio-sounds | Browse, play, star, filter, try a draft chord, save current patch, change the engine with warning, undo, opt-in personal sound access through MCP and agent reuse |
| studio-instruments | Find both samplers in the terminal, load a WAV through each editor, save, reopen, cancel a replacement and read the project from a second process. Open an agent-built pair of instruments and undo an engine change |
| studio-motion | Fractional range previews and before/after, replacement protection, undo, agent and terminal point agreement, control bounds and seeded song lanes |
| studio-voices | Complex slash voicing and register edits, terminal before/after, staged undo and cancel, agent fit and write-back agreement |
| studio-transport-signed, studio-transport-unsigned | Simulated callback, save and edit traffic across the 2³¹ and 2³² frame boundaries |
| studio-clock-signed, studio-clock-unsigned | Timestamped MIDI, overlapping gates, clock following, release and echo checks across those same two boundaries |
| studio-pads | Independent MIDI key and chord assignments, draft transfer, learn cancellation, F3 and F9 transitions, terminal labels merged with an agent proposal |
| studio-reference | Self-comparison against a 32-bit mix, preview a different gain, time bounds, switching sources, browsing and byte-for-byte project integrity |
| studio-timing | Metronome settings, local click conversion, count before an overdub, F8, external clock and project isolation |
| studio-overview | Playable windows, whole-song queries, crossfade, cue ranges, handoff to the punch panel, terminal resize and a staged clip copy |
| studio-punch | Rehearsal, cancel, recording against a silent arrangement, automatic waveform handoff, undo, redo, save and CLI seek |
| studio-takes | Real terminal loop recording with a silent master, choosing takes, undo and redo, agent updates, reload and isolating a repeated occurrence |
| studio-history | Named checkpoints, automatic retention, inspection, a silent A/B comparison, selective restore in the terminal, undo, redo and rescue from a damaged project |
| studio-pool | Working copy navigation from diagnostics, isolated patterns, comparisons, sectional track replacement and matching terminal and agent timelines |
| studio-read-chords | Reconstructing a transposed complex chord, guarding simplified edits, comparing, transferring and undoing from the terminal with the original tracker notes intact |
| studio-chord-play | Editing, comparing and writing a custom rhythm over one complex shape, then checking every event against an independent preview |
| studio-cues | Range playback, repeat locations, a player and agent discussing the same passage, proposal merge, undo, search and removing the anchored section |
| studio-grid | Terminal mouse input on a transposed kit, grouped undo and redo, agent pitch filtering and moving, reload, resize and field editing |
| studio-midi-out | Closed-device route editor in a terminal, exact entry, undo, program and CC assignments, a jump to automation, external-only chord preview and a second process editing the lane |
| studio-proposals | A/B audition, private in-memory renderers, dry runs, retries, comparisons with unsaved player edits, review and reversible archiving |
| studio-mcp | Python 3.9+ separate stdio client, project and media scope, typed calls, schema lookup, pagination, stale writes, cancellation and earlier protocols |
| studio-dsp-init | Synth tests with glibc allocation perturbation enabled to expose unintended dependence on zero-filled storage |

To rerun a subset or stress more deterministic seeds, use the C++ harness directly.

```sh
build/tests/ion-tests --test-case='studio*'
build/tests/ion-tests --test-case='real time:*'
MALLOC_PERTURB_=128 ION_SWEEP_DEEP=50 build/tests/ion-tests --test-case='sweep: every engine*'
```

For a full-length capture run `python3 -B tests/punch_test.py build --long`. It takes about 15 minutes and uses a private temporary project with a silent master. Allow 400 MB of disk space and at least 500 MB of free memory. Watch the file grow while recording, then check the length, queue completion, undo/redo, saved placement and final source position. The regular test uses a short take.

The allocation guard counts C++ new and delete only while the module processes audio. With AddressSanitizer its operator overrides are disabled. The native test is important. The Plaits timing check uses the audio callback's floating-point mode, flushing subnormal filter tails to zero. It restores the original mode afterward. For intentional UI changes inspect the rendered pages first, then regenerate baselines with `ION_UPDATE_GOLDEN=1 build/tests/ion-tests --test-case='ui snapshots*'` and review the modified files in `tests/golden`.

## Additional integration tests

These opt-in commands use temporary workspaces. Durations below are in wall-clock seconds.

```sh
build/tests/studio-soak 60
build/tests/studio-clock-soak 60
build/tests/studio-soak 180 4 unsigned
build/tests/studio-clock-soak 180 4 signed
build/tests/studio-output-soak 60
python3 -B tests/studio_handoff.py build --seconds 60 --interval 5
python3 -B tests/timeline_scale.py build/ion-song
python3 -B tests/sample_scale.py build --count 32768
python3 -B tests/virtual_graph.py build
python3 -B tests/mcp_test.py
python3 -B tests/mcp_interop.py
node tests/schema_test.cjs build/ion-song
```

- Both transport and clock tools take seconds, an optional speed and an optional initial position. `start` begins at frame 0. `signed` and `unsigned` set the fresh audio module's initial clocks so the run crosses 2³¹ or 2³² near its midpoint. These verify frame arithmetic separately from uninterrupted runtime.
- **studio-soak** accepts speeds 1–16 and exercises real-time playback, automation, plan changes, transport restarts, saves and undo on independent control and render threads.
- **studio-clock-soak** accepts simulated seconds and an optional wall-clock speed multiplier (1–12). For example, `build/tests/studio-clock-soak 61440 8` passes the 32-bit signed frame boundary at 48 kHz. The callback processes the same number of frames, with shorter waits. It adds an independent MIDI thread and simulated jitter, dropouts, transport changes, overlapping controller gates, sustain and chord pads. A run of 44,800 seconds crosses the signed 32-bit audio-frame boundary at 48 kHz.
- **studio-output-soak** sends 64 moving CCs, clock, tracker and controller gates through a separate MIDI delivery thread to a memory receiver. It changes tempo, delay, routing and mutes while checking gate and transport balance. No ALSA device is needed.
- **studio_handoff.py** repeats project edits, revision checks and saves between the CLI and a running silent terminal. It also accepts an installed `bin` folder. For a long run use an isolated install so rebuilding does not replace either executable.
- **timeline_scale.py** uses one million silent cut commands to check paging, range and position queries, memory use and rejection of a larger arrangement. It scans a preview with one million attacks on empty strips and verifies that the doctor returns one finding per pattern and strip.
- **sample_scale.py** creates temporary hard links to short silent files, exercises initial and incremental scans, checks the last page and times a terminal search. This measures catalog costs. Actual storage and decoder performance depend on your media.
- **steps_test.py** compares text entered in the tracker with an agent batch, then replaces one key. The C++ test round-trips a 512-row strip with 8,192 events, preserving fractional delays, gate lengths, chance, ratchets, velocity and pitch.
- **print_test.py** compares track, group, preroll and compensated master prints with their reference exports, checks input taps and alternate version placement, and drives preview, undo, save and resampling to an empty pad in a terminal.
- **groups_test.py** checks a low-level stereo reference across individual, grouped and automated paths. It sums the exported float files at each frame, checks the spectral report and verifies file rollback on output collisions.
- **mcp_test.py** checks the launcher with the standard library. **mcp_interop.py** is a separate optional client test that needs the Python `mcp` SDK 1.x and `jsonschema` in its own environment. Both tests accept the installed path to `ion-mcp` as an argument. Neither dependency is required by the server.
- **virtual_graph.py** needs PipeWire, pw-dump, WirePlumber with its policy profile and dbus-run-session. It creates private sockets and virtual silent input and output. The test verifies that those are the only audio nodes before it starts Studio and checks a recording.
- **schema_test.cjs** requires Node.js and a locally available Ajv package. It independently compiles the generated JSON schemas and checks representative project data and edits.

The C++ output tests include a private ALSA loopback when the local sequencer device is present. They explicitly report a skip without it. A separate in-memory delivery test exercises timestamp deadlines, disconnection, queue overflow and failed writes. For the real setup, run `./run --list-midi-out`, connect in **Ctrl+O**, check the subscriber count, verify start, stop, sustain and routing on your synth and adjust the delay by ear.

These cover software behavior without using your synth controller, microphone or speakers. For a hardware check, list MIDI devices with `./run --list-midi`, connect the desired port with `--midi` and watch events in **~**. Verify the selected track and MIDI channel, live note release, sustain, **F9** in Tracker and Chords, external Start and Stop after **F10**, and the recording input connection in **R**. Keep input monitoring in the hardware or an external patchbay if needed.
