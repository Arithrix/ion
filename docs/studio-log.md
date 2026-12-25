# Ion Studio change log

## 2.0.0-studio · work begun 24 December 2026

### Foundation

- Forked Ion 1.0 in `studio/`. The synth, live controller path, library, effects, recorder, terminal screens and regression tests start from Ion's sources. CMake builds independently and reads the existing vendored dependencies from `../third_party/`. The original application and build folders stay intact.

### Shared song and playback

- Isolated default Studio data in `~/ion-studio` and the matching XDG config/data directories. Set `ION_STUDIO_HOME` to keep everything under one root.
- Introduced format 11 with the `song` object inside the existing project. Older formats load with an empty arrangement. Added typed validation, sorted note events and automation, bounded expansion, undo/redo, autosave and recovery.
- Added reusable patterns and an order list with repeats, section labels, transpose and tempo override. Added meter, grid resolution, swing, deterministic probability, retriggers, note length, microtiming, chords, track release and track labels.
- Added a timeline compiler and audio-thread sequencer. Notes route directly to strips. Scheduled releases identify their own onset so an old release cannot cut a retrigger. Song, pattern and row-range loops use frame boundaries. Playback plans retire on the control thread.
- Added pattern and arrangement automation with linear, hold and smooth curves over native parameter units. Pattern lanes take precedence after their first point. Modulation runs over automation. Saved controls remain independent.
- Added disk-thread audio clip loading, offset, cropped length, pitch, reverse, level, fades and playback through channel EQ, inserts and sends, including on empty synth tracks.
- Added a persisted chord draft, 14 scales, in-key stacks through thirteenths, explicit qualities and alterations, slash bass, inversions, custom intervals, register and spacing choices, optional voice leading, per-slot duration, gate, velocity and strum. Writing the draft expands into ordinary tracker notes.
- Added a project directory lock, whole-file comparison before save, short revision identifiers, newer autosave protection and separate recovery copies on external edit conflicts.
- Verified the inherited test suite and added silent timing, routing, hot edit, loop, file, curve, chord and validation tests.

### Editing from a terminal or an agent

- Added `ion-song` with machine-readable commands for project creation, inspection, validation, song and full project readback, parameter discovery, chord definitions, all-or-nothing edit batches, revision checks and dry runs. Background commands leave the live app's last-project selection alone.
- Studio starts on the tracker. Added shared transport, cursor, mouse targets, shortcut hints, screen help, navigation tabs, Ctrl+S save, Ctrl+R reload for a clean project and Ctrl+U clear in prompts.
- Added a scrolling tracker with per-strip activity meters, name editing, octave and step, two keyboard rows, exact value entry, voice selection, stack mode, rectangular selections, note-block cut/copy/paste, insert/pull, transpose, follow and row loops. MIDI arm supports step-entry chords at rest and velocity/gate capture during overdubs.
- Added arrangement editing for linked, cloned and new patterns, making a section independent, repeats, order changes, labels, pattern length, tempo, meter, swing, seed and transpose.
- Added an interactive Chords workspace with clickable scale degrees, extension cycling, chord spelling and mood labels, a reorderable draft, optional controller pads on the white keys, preview via the actual selected instrument and guarded writing to the tracker. First audition on an empty strip sets up Plaits. Existing engines are kept.
- Added a graphical automation editor with point and lane navigation, mouse entry, curve selection, scopes, bypass, recording learned CC moves and a shortcut from a focused control. Added the audio clip editor with a sample browser, waveform, clip list and numerical controls.
- Added compact and wide screen snapshots and command-line file exchange tests. Reviewed inherited snapshots. Only the header and help changed at this stage.

### Mixing, mastering and output

- Added trim, polarity inversion, stereo width, low-frequency mono control, pre-fader sidechain keys, ducking threshold, depth and timing. These work on strips, returns and the master. The Bus page also exposes the master glue compressor, limiter ceiling and release.
- Added running sample peak, estimated 4× intersample peak, correlation, momentary, short-term and gated integrated loudness. Stereo weighting and gating follow [ITU-R BS.1770-5](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1770-5-202311-I%21%21PDF-E.pdf) at 48 kHz with a bounded histogram. The independent libebur128 runtime comparison passed within 0.05 LU on the test fixture. These are engineering estimates.
- Added `ion-song analyze`, `ion-song render` and an asynchronous terminal Export page. Mixdown uses the sequencer, compensates master lookahead and streams to WAV or RF64. Added selectable tail, row ranges, 16/24-bit PCM with triangular dither, 32-bit float, eight aligned post-fader track files and two returns. Optional loudness adjustment applies constant gain after measuring the mix, subject to a peak cap. Existing outputs are protected.
- Added `studio-soak` to exercise irregular callback sizes, continuous playback, live edits, undo, transport restarts and saves under concurrent load.

### Recording, transport and controller integration

- Added an opt-in stereo PipeWire input source and a tracker clip destination to the recorder. Input opens when the user arms that source. It closes after completion or cancellation. There is no input monitoring or automatic opening on project load.
- Added a bounded stereo ring buffer for unequal input and output callbacks, a two-quantum reserve and compensation for that software buffer. Recording sidecars include the source, clock, meter and input gap count. Physical device and converter latency remain outside that compensation.
- Tested the terminal through a PTY with a private PipeWire socket, isolated WirePlumber policy and two virtual silent nodes. The first take showed 128 missing frames. After buffering, the repeat test recorded 119,808 frames with no reported missing frames and created a linked tracker clip. Added ring wrap, overflow, nonfinite input and repeated-take regression cases.
- Added F10 and `--sync` for optional external Start, Stop, Continue, Song Position and MIDI clock. The song loops with external time. Pulse-aligned events wait for the pulse. Subdivisions use the measured tempo. A lost clock releases notes. Starting local transport or a preview switches to local time.
- Added tests of late pulses, position jumps, clock loss and fractional boundaries over 70 wraps. An unarmed controller can still play live without changing local transport.
- Added `--play`, `--loop`, `--silent` and `--no-midi`. A silent clock keeps the editor operational if no audio device is available. Headless one-shot playback exits after a two-second tail.
- Added internal tracker downbeats and tempo-aware recording. The recorder counts the project's beats per bar, accepts MIDI or tracker downbeats, and stores its clock source. Offline effect tails keep the final automation settings.
- Protected recent edits from stale audio-thread readback. Acknowledged command batches now precede controller value updates. Kept unfinished take storage alive through shutdown and bounded agent track, insert, modulation and pad batches.

### Harmony and chord exploration

- Expanded the catalog to 110 entries, including five stacks derived from the scale and a custom editor. Added altered ninth, eleventh and thirteenth combinations, major and minor extensions, suspended and added-tone families, quartal and quintal shapes. The eight voicing options include rootless and drop 2+4.
- Added the family browser on `f`, pin and unpin on `*`, project favorites on `P`, exact quality entry and a semitone interval editor. Changed scale spelling, inversion handling, shell voicings and voice leading. The bass display follows the actual lowest voice.
- Added `g` to identify held controller notes on the selected channel and `K` to compare keys and scales against those pitches or the draft. The controller recorder uses an exact named shape when possible and preserves the original pitches with custom intervals otherwise. Added `ion-song identify` for a single group of pitches.
- Shared exact note expansion between single-chord preview, full-draft preview and tracker writing. New sections inherit the selected tempo. Writing in place compensates for that section's transpose. Long drafts split at slot boundaries and maintain their voicings. Added `insert_draft` for agent edits.
- Verified a range of held MIDI groups in 1,024 randomized capture trials, preview/write parity over pattern boundaries, key spelling, identification, the family browser, pinning and filtering by controller channel.

### Interchange and project protection

- Fixed reload and recovery when the session's own project name is passed by reference. The open project's identity and its relative media directory now survive Ctrl+R.
- Added preflight checks before replacing live state. Current-format mixer, synth, effects, routing, controller and recorder data get type and range checks. Project and edit JSON reject duplicate keys and excessive nesting. Bad data leaves the previous document and undo history intact.
- Added change detection while an agent edits a project. A clean session can reload with Ctrl+R. A dirty session offers Save As and keeps local changes. Added safeguards against normal quit, reload and project switching during a take or review.
- Extended Collect to include tracker clips, share files with pads and samplers, and stage all metadata changes before committing them. Save As locks the destination during media copy, checks collisions and preserves additional relative media folders.
- Added `ion-song import` for copying older or external projects, optional media collection, `fork` and `collect`. Tested moving the source folders away after collecting and forking. All original project bytes were preserved.
- Added portable, optimized and sanitizer CMake presets. Ran the first AddressSanitizer, LeakSanitizer and UndefinedBehaviorSanitizer pass. The sandbox blocked LeakSanitizer's final inspection. Running the preset with the required permissions succeeded.
- Added a PTY regression that resizes a running terminal, writes an external revision, reloads it in the app, edits a track label, checks the save with a second CLI process, opens the chord browsers, switches sync mode, analyzes, exports and exercises headless one-shot playback. This passed on an isolated silent project.

### Working in the same project

- Added the `studio/run` launcher, preset selection, first-use builds, local installation targets, a quick-start guide and an [agent reference](docs/AGENTS.md). The launcher accepts `song` for CLI commands. Installation keeps `ion-studio` and `ion-song` together.
- Added `capabilities`, compact output, machine-readable instrument and processor catalogs, and JSON Schema for edit batches, songs and full projects. Checked schema compilation, CLI output and negative examples with an independent Ajv test. Runtime validation also checks musical ranges and references that depend on the rest of the project.
- Added targeted order, chord slot, pin, automation point and note region operations, controller assignments and FM patch selection. Dry runs and actual writes now return the same `changes` summary for the same edit.
- Added Ctrl+G to review an external project revision against the version first opened. Merge independent track settings, pattern changes, tracker cells and automation points. An entire note stack is a single cell. Conflicting cells or edits to the same ordered list are held for a decision. W keeps a separate copy. The original project stays untouched until save.
- Accepting a review checks both versions again, locks the folder and validates the combined document. The terminal preserves undo history and provides one undo step for acceptance. Ctrl+R remains available on clean projects. Accepting an external revision stops playback as the engine reloads.
- Made persistent recording setup changes saveable and undoable, with the live punch position kept out of the document. Added regression tests for save races, clean reload, complete stack conflicts, arrangement conflicts, changing pattern length under a note, separate points on one lane, merging recorder settings and keeping local history.

### Standard MIDI files and controller reliability

- Reworked the MIDI reader to retain original ticks, tempo maps, meter, markers, track names and end-of-track silence. Added independent chunk bounds, running status checks, event limits and a single pass through the tempo map. Retained the seconds-based API for the original offline renderer. Added type 1 writing at 960 pulses per quarter note.
- Added `i` in Arrange to import MIDI, `i` in Export to save a MIDI file and `Y` on either page for learned controller assignments. File completion now includes MIDI and supported samples. Added `ion-song midi-import` and `midi-export` with channel and strip selection, editable grid, row ranges, dry-run import and revision checks.
- Import places notes on their source channels where possible, preserves named strips and active instruments, sets up empty strips and retains velocity, fractional timing and sustained lengths. It appends sections to an existing arrangement, splits at tempo and marker positions and respects existing swing. One undo restores the former arrangement and instruments.
- Export uses the playback plan, so repeats, section transposition and tempo, swing, ratchets, deterministic probability, cuts and retriggers follow the tracker. Selected ranges release active notes at the end. Optional mapped CCs follow local and song curves, including fractional points. MIDI carries no audio or synthesizer patches. Existing files are protected.
- Tested malformed and truncated chunks, 12,000 tempo changes, timing across sections, pedal releases, re-import into a swung arrangement, CC range reversal and a tempo-only file in both terminal and CLI. The PTY regression exports MIDI, imports the same file, undoes the import, saves the project and verifies its length with the CLI.

### Chord symbols and saved drafts

- Added `J` to audition a chord by name. The parser understands letter names, common major and minor abbreviations, Unicode and ASCII accidentals, altered extensions including parenthesized alterations, slash basses and six-nine spellings. It preserves a requested enharmonic spelling where the selected scale permits.
- Added `n` to save a named copy of the working draft, `V` to compare, hear, loop, rename, remove and recall up to 16 ideas, `o` to loop the working draft and `c` to clear it. A saved copy includes the original key, scale, register, voice leading and every slot. Recalling a draft leaves tracker notes alone. Long previews follow the currently sounding slot.
- Added `ion-song chord`, a `symbol` shorthand for chord input and `idea` operations for storing, recalling and removing drafts. The project stores canonical relative chord settings. Inspection includes an index of saved ideas. The change review compares saved drafts by name.
- Added tests of every named catalog quality, every pitch class in all keys and scales, saved settings, invalid draft data, the 80 × 24 comparison browser and UI/agent exchange. Independently validated the updated JSON schemas with Ajv.

### Sound engine reliability

- Tracked note ownership separately for the tracker, live controller and cursor auditions. Arming chord pads now preserves the release of a note played before arming. A pad's release no longer cuts a concurrent tracker note of the same pitch. Changing the input channel releases the former channel's held keys and pedal.
- A randomized test returned a non-finite Plaits sample at seed 21. Reproduced using glibc's `MALLOC_PERTURB_=128`. Value-initialized the complete heap voice to match the original firmware's zero-initialized static storage. Kept the existing shared scratch buffer clearing between models.
- Valgrind exposed additional reads of uninitialized state in the inherited FM synth. Added a Studio-only corrected build of Synth_Dexed's constructor in `cmake/StudioSynth.cmake`, with defined LFO, patch, controller and voice storage. The FM wrapper installs a loaded voice's LFO immediately. The shared dependency files remain unchanged.
- Repeated across six allocator fill values. The engine sweep went from 20 Memcheck error contexts to zero. The existing reference waveform and all four CTest groups passed. Added `studio-dsp-init` to repeat the regression with poisoned allocations on glibc.
- Passed another 600 randomized synth seeds with poisoned allocations. A final Memcheck run over the engine sweep, Plaits and FM passed 14 tests with no errors or lost blocks. This excluded the real-time performance assertion, which passed separately without instrumentation. Released ALSA's global configuration after the test device probe.

### Installation and shared-session testing

- Installed a local pair of executables and documentation into a temporary prefix. Verified all four test groups on the portable CPU preset.
- Added `tests/studio_handoff.py`. It alternates live playback, terminal resizing, local track naming, CLI dry runs, revision-checked writes, stale edit rejection, review, clean reload, undo, redo and reopening the project. It also invokes the installed renderer for silent analysis and checks timing-only MIDI files. The short run passed 35 cycles and 146 CLI calls. Started a longer run on that installation.

### Hear a chord in the arrangement

- Added **b** in Chords, Explore and Saved Drafts. Switch between hearing the instrument on its own and hearing it against the existing arrangement starting at the tracker cursor. The temporary timeline retains tempo, swing, clips and automation, and replaces the chosen strip's note events only for the audition. A draft that extends past the arrangement finishes at its final tempo. The project stays untouched.
- Added **Y** to pick up a stack under the tracker cursor as a possible chord, including section transpose. Enter can then keep the shape. Cached the working draft's voiced notes for quicker screen refreshes.
- Fixed an audio-thread timing case where quickly leaving the screen could miss a still-queued preview. A queued normal transport start also takes priority over the preview stop.
- Added tests of computed pitches, onset and release frames across a tempo change and beyond the song end, retained channels, loop position, quick stop, tracker pickup and regular transport. Passed all four native test groups.

### Searchable keyboard guide

- Replaced fixed shortcut windows with a guide that scrolls at compact terminal sizes. Press **?** or **F1** for the current page. Use Tab to switch between local commands, screen navigation, shared commands and controller / mouse reference. Wide terminals show a quick reference alongside the list.
- **Ctrl+K** searches all pages by words or shortcuts. Press Enter or double-click a row marked ↵ to run that command. Multi-key references stay inactive. Tracker write mode and piano mode can open the guide without recording the search text as notes. **F8** also stops transport during a prompt.
- Expanded Tracker and Chords entries into individual actions and tested navigation, keyboard capture, clearing text, unmatched searches and dispatch. Added a compact guide snapshot. Isolated UI test directories so concurrent native and instrumented suites can run without sharing a sample library.

### Arrangement and automation

- Added **k** on Arrange to choose whether global points follow sections. Default on in the terminal. A move keeps each point's repeat and fractional row. Inserting sections shifts later points, deleting a section or trimming a repeat removes its points, and an endpoint follows the end of the song. Pattern automation stays with its pattern. One undo restores the order and curves together.
- Added optional `ripple` to agent order, pattern and chord-write operations. CLI defaults preserve absolute song rows. Added `move` for order entries, favorites and draft slots. Checked 1,024 randomized block moves, linked sections, altered lengths, changed repeat counts, undo and agent exchange. The independent Ajv contract test passed.
- Added **z** to mark whole sections, **G** to loop the marked area, Shift with arrows to move, **y** to copy, **Ctrl+X** to cut, **V** to paste linked sections and **K** for independent copies. Cloning a group preserves links within the duplicate and gives it its own patterns. The clipboard keeps a project snapshot. The agent can use the `sections` operation for the same edits.

### Live chord pads

- Made **F9** on Chords play from a seven-pad map on the audio thread. Held mode follows physical key length, attack velocity and an unmapped sustain pedal. Play over a local or MIDI-clocked song. Press **H** to switch to the timed previews with programmed strum, gate and backing.
- Pads share pitches across overlapping keys and retain a separate copy of the pitches held by each key. Adjusting the palette while holding a pad takes effect on the next press. Releasing a pad preserves any notes held by another controller input, audition or the tracker. Panic now also resets modulation state.
- Tested black and white keys, pitch overlap, sustain, channel switching, stale capture input, panic and external clock follow with MIDI messages delivered directly to the engine. Added the map handoff, pedal and release to the real-time allocation guard. The 61 pad assertions and all four native test groups passed. Physical controllers still require a hardware check.

### Tracker performance capture

- Added **J** for one-strip or all-channel capture on the tracker. Channels shared by layered instruments record into each receiving strip. **Q** now chooses the nearest swung row, with the correct wrap point for a pattern or row range. Free timing preserves repeated attacks at different fractions of a row.
- Input events now carry their original transport run, position, loop boundaries and preview state. A late terminal redraw cannot turn an event from a preview into a recorded note. Stopping playback emits an end marker for unfinished holds. Disarming and sustain pedal release also close gates.
- Batched MIDI edits on the control thread. One stopped group of keys advances one step and undoes together. A continuous pass has one undo group unless interrupted by another edit. A manual change to a captured note takes priority over a later physical release.
- Passed 126 assertions covering capture at swung and short-loop boundaries, delayed polling, multichannel layering and transpose, pedal, stop, repeated free attacks, late releases, undo and redo.

### Vary a single pass

- Added **e** in Arrange and **u** in Tracker command mode to give the current repetition its own pattern. The section splits around that pass. The cursor, total length, labels, tempo, transpose, local lanes, clips and absolute automation stay aligned.
- Exposed the same edit as `order` with `action` set to `isolate` and a zero-based `occurrence`. Checked the first, middle and last repetitions, undo, invalid indices, repeated isolation and editor / agent equivalence. All four native groups and the separate Ajv checks passed.
- Started a silent, three-thread endurance check of clock following, simulated controller pads, clock interruptions, repeated timeline updates and long frame counts. The 18-second preliminary run matched all 206 attacks and releases and handled both simulated clock losses.

### Find and record a control

- Added **n** or **/** on Automation for a searchable control list. Filter by words, track name, agent key or CC, strip and group. See stored values, ranges, mappings and whether a parameter already has a pattern or song lane. The agent's parameter catalog and the picker now share one routing check. Unused master and return slots are excluded.
- Fixed the shared cursor when moving between Tracker and Automation. Song rows resolve the correct section and repetition. Local view shows the underlying song curve until the first local point.
- Reworked **F9** controller recording. The audio thread captures the actual mapped value, including inverted ranges, together with the pattern start and transport pass. The armed knob leaves the base setting unchanged. **Q** selects one row through one eighth of a row. Batched captures group a pass into one undo step. Preview transport and unrelated strips cannot write into the lane.
- Added compact and wide picker snapshots and tests for the active catalog across all six engines, five insert types, controller ranges, shared patterns, delayed polls, new projects, undo and redo. The real-time guard covers controller write-through.

### Draw, select and reuse automation

- Added graph zoom, fractional drawing, drag gestures with one-step undo, and cursor and playhead markers. Discrete controls now read back their actual held value. The graph uses binary search and limits markers per column on dense curves.
- Added **z** to mark an inclusive point range, **G** to loop the rows, **y** and **Ctrl+X** to copy and cut, **V** for protected paste, **H** to replace, **t** to move, **r** to reflect, **c** for shapes, **u** and **o** to multiply and offset, and **h** to reduce point density. Pasting into a marked destination stretches the gesture. Changing targets maps knob ranges.
- Added the agent `curve` operation and updated the edit schema. Both editors use the same C++ transformations. Verified bounded-error thinning on 300 randomized curves, selection shapes, oversize gestures, wrong units, drag limits, protected operations and matching editor / agent results. All four native groups and the separate Ajv validation passed.

### Build and compare complex chords

- Added **u** on Chords. Seven cards toggle scale tones up through thirteenths. The clickable grid covers 37 chromatic positions across three octaves with listening hints and scale membership. Move individual tones by octave or semitone, double them, set an independent bass, adjust spacing and inversion, undo builder edits with Backspace or cancel the whole experiment.
- Press **o** for the original and Space for the edit. Added an on-screen keyboard showing retained, added and removed pitches when there is room. A compact view shows pitch lists. The first Enter keeps the shape in the palette. Choose when to bring it into the working draft.
- Added an instrument voice check and **F4** to fit the active chord when the strip supports it. The tool can raise polyphony and disengage FM mono. Ctrl+Z restores the old settings. Agent inspection includes configured and maximum voice counts, peak simultaneous keys and the first row at that peak.
- Added named and custom tone editing, the agent `tone` operation, a tone catalog, available scale offsets and draft row positions. Typed symbols accept combined alterations, additions, omissions, Unicode accidentals and slash basses. Added readable names for uncatalogued combinations, with explicit semitone offsets as a fallback.
- Checked the seven control pads on all keys, scales and degrees, tone moves and limits, mouse input, held controller modes, comparison, cancellation, draft replacement, agent parity, altered symbols and round trips of custom names derived from each catalog shape. Compact and wide snapshots, all four test groups and independent schema checks passed.

### Unchanged saves and revisions

- The first sustained handoff run stopped during cycle 121. Analysis saved an unchanged project across a one-second time boundary, updating its date and invalidating an agent's revision. Reproduced the problem in the earlier installed build with a forced delay.
- Canonical saves now preserve the existing project file when only the timestamp would differ. Full-file conflict and recovery checks still run inside the project lock. Added a regression for this boundary and for a distinct edit of the same byte length.
- Strengthened the handoff test to force this condition on every analysis and compare the project byte for byte. The new install passed a three-cycle, 16-call smoke run. Restarted the 12-hour test on the fixed build.

### Controller takes for the chord draft

- Added **F3** to Chords. Played keys preserve exact voicings and peak velocity. White-key input uses the chosen degree shape, inversion, spacing, bass, strum and velocity. The panel shows monitored pitches, chord names, a keyboard when space permits, sustain, available slots and voice limits.
- Added reversible comparison between even steps and captured timing. Positions come from the audio clock with loop and pass identifiers. Pedal holds, channel filtering, rolled chords and overlapping pads are accounted for. The take keeps the palette duration while stopped and the quantized onset spacing during transport. An interruption or overfull draft reports a warning.
- Added review, resume, source switching, audition with or without the arrangement, looping, single-slot removal, one-step append and cancellation. Preview retains the preceding draft's voice leading without replaying that draft. Project reloads, screen changes, undo and quit cannot silently replace a pending take.
- Added seven tests covering the MIDI path and review, a compact terminal snapshot and a live pseudo-terminal check of F3, Tab, timing, protected reload and cancellation. The four native test groups passed.
- During the previous instrumented suite a concurrent build delayed the wall-time check of two Plaits models. Three unchanged, isolated reruns passed. The performance threshold remains in place.

### Audio clip editing and playback

- Reworked **D** around a zoomable waveform and a per-pattern clip list. Added mouse drag and keyboard ranges, adjustable grid, fractional row entry, playhead, stereo views, exact selection audition and looping. Added source offset and duration, automatic varispeed Fit, looping a source window, pitch, gain, reverse and fades.
- Added split, trim, reveal, range deletion without shifting later material, clipboard operations, repeat, and undo. Hidden source positions are in pattern rows. A split inherits the existing envelope, including across alternate tempos and swing. A new edge fade can be set explicitly. Source files are unchanged.
- Added a rate-dependent 48-tap, 512-phase interpolation filter, prepared outside the audio callback. Source-window boundaries are isolated, including in reverse and across loop seams. Normal-speed integral playback bypasses interpolation. Clip preview supports sub-row loops while ordinary recording uses the original transport bounds.
- Added the agent `clip` operation with update, split, trim, erase, copy, reveal and remove. Added settings to schema, capabilities and documentation. Drafts and older clips continue to load with default playback options.
- Checked nested split equality on both channels for 18 combinations of pitch, mode and direction, several linked tempos, anti-alias filtering, a one-frame loop, source bounds, dragging, cutting, restoring and undo. A loop test initially read transport block status as sample output. It now checks actual emitted samples across partial buffers, including the limiter's 48-frame delay. All 10 clip tests passed. Added compact and wide waveform snapshots and CLI revision checks.

### Independent stretch and pitch

- Added **h** on the Clips screen to adjust duration and pitch separately. Choose edited audio or the original file window, Fast or Fine processing, and formant preservation. Preview the result, loop it and compare the original. Background processing supports cancellation.
- Added an optional runtime binding to the public offline C interface of Rubber Band. Verified the interface against the Debian development headers in a temporary directory. The remaining clip tools and playback of processed material work without this library.
- Applying a change publishes a separate 48 kHz float WAV without replacing any existing file. One undo restores the old clip. Added the agent `stretch` command, capability discovery, a dry-run measurement report, revision checks before and after processing and documentation for both editors.
- Tested time and pitch processing, processed-window identity, cancellation, safe publication, source preservation and revision conflicts. Added terminal and CLI checks covering comparison before any write, application, save and undo. All four native groups, both updated exchange tests and independent schema verification passed.

### External clock and audio clips

- Reproduced wrong clip lengths, fade positions, split offsets and seek positions under external MIDI clock. Four new tests produced 17 mismatches on the original implementation. It used nominal project frames to stop playback and calculate hidden material.
- Added a clock-specific map of unrounded clip boundaries. Once and Loop keep the selected pitch until the source ends or the controller reaches the crop. Fit reads at a variable rate using filtered packet timing and phase correction. Prepared the rate filters outside the callback.
- A bounded history of clock times follows trims, fades and inherited offsets, including after a live timeline edit. Added a separate regression for an edit after the loop wrapped within a fractional clock pulse. It counted three turns instead of two. Preserving the offset fixes this.
- Seven tests compare controller playback to internal playback at the corresponding tempo, exercise both directions, clock location, jitter, cuts, a tempo ramp, edge tempos, a wrapped history beyond 32-bit frame positions and changes during playback. Extended the real-time guard to cover clocked Fit, Loop, editing and release. Zero counted audio-thread heap operations. The four release test groups passed.
- Wrote the [audio guide](docs/AUDIO.md) and [build and verification guide](docs/TESTING.md). The latest sanitizer suite before the clock change passed all four groups, including the independent time and pitch editor.

### Inspect a performance and edit individual voices

- Added `ion-song timeline` for paged sections, note attacks, cuts and clips. It resolves repeats, groove, tempo, chance, transposition, ratchets, carry-in and end positions using the playback plan. Each note points back to a source pattern, cell and match object. A range can be restricted by event kind and strip.
- Added `timeline --at` to inspect any fractional row. It reports held keys and possible chord names, active audio windows, mute and solo, section coordinates and effective automation with song and pattern values. Optional `--param` keys add controls and `--edit` tries a proposed batch in memory. Revision checks protect comparisons.
- Resolved the frame that actually ends a gate, including cuts and retriggers. A cut inserted behind the playhead now releases a held key at the next publication. Near-end delays stay inside their own cell at single-sample precision. Sub-sample ratchets that fall on the same frame coalesce.
- Added the agent `note` operation for targeted update, copy and remove. Use a source match, a zero-based index or both to guard against selecting the wrong voice. Added `cell` to place one protected note stack or expand one named or custom chord with the Chords editor's voicing and strum controls. The existing draft and neighboring cells stay available.
- Added a million-cut stress test. The first run checked 125,000 rows, retrieved the last event, sought to a fractional row and rejected the next event without changing the project in 1.58 s with 198,968 KiB peak process memory. Added batch, range, revision, selector and malformed-input cases. A live pseudo-terminal test placed an altered slash chord via CLI, changed only the second voice's velocity in the tracker and read the result back through `timeline`. Independent schema checks passed.

### Hear and measure the master

- Added a two-minute loudness history to **B**. Toggle with **h** and zoom from 15 to 120 seconds. Added loudness range, peak-to-loudness ratio and maximum momentary and short-term levels. Meter reset clears the history. A 15 LU calibration difference measured 15.011 LU, within 0.005 LU of the independent libebur128 result. Also compared the bounded histogram estimator with a full sorted reference.
- Added a post-meter monitor matrix. **a** steps through stereo, mono, side, left and right. **i** dims by 18 dB. **x** or leaving the screen restores stereo and normal volume. A 5 ms ramp handles changes independently of audio callback size. The recorder, meters, exports and project settings are upstream.
- Corrected the over-ceiling counter to use the selected limiter ceiling. Added the greatest reduction inside each block with its location. The four-times peak estimator compensates for filter delay and flushes interpolated readings at the end of a file without extending the integrated-loudness window.
- Added analysis of proposed normalization, input and output levels, a peak-only attenuation mode, intersample peak locations and all ten strip measurements including RMS, sample peak, correlation and row. Peak capping also works on short files without a gated loudness reading. Press **Tab** after analysis or export for levels, then Enter on a signal to visit the peak.
- Wrote WAV data through the original temporary file descriptor, checked write completion and added rollback of this render's previously published links if a later stem or mix name conflicts. Verified a forced mix/stem collision preserved an existing unrelated file and left no partial output.
- Added equipment-free black-box tests of impulse timing, control-room monitoring, calibration, partial exports, level reports, terminal navigation and matching analysis and render results, plus compact history and export snapshots. The previous full sanitizer run covering the clock and agent changes passed all four groups.

### Compare mixes and keep controller assignments with effects

- Added 16 named mix versions per project. **V** on Mixer or Bus opens the comparison desk. Store, rename, update or remove versions. Compare the current balance and a saved one during playback, blend using keys or a mouse, focus a strip or category, and apply as one undoable edit.
- Saved settings include the track, return and master strips, EQ, sends, sidechains, limiter and matching insert parameters. Preview runs in the audio thread without modifying the saved parameters. Live CC edits continue to update the current mix. Active automation takes precedence. Different effect types are reported and kept intact.
- Added agent mix variants with parameter overrides, scoped recall, per-control diffs, schema descriptions and independent mix analysis or rendering from a saved name or an uncommitted edit. Review merges versions with different names. Competing changes to the same named version raise a conflict.
- Moving an insert now moves its learned controller mappings, ranges, song and pattern automation, modulation links and saved mix settings. Added the equivalent `swap_inserts` batch request. Replacing a device clears obsolete CC assignments and ignores cancelled learn replies. Numeric indices reused by new devices lose the old device's automation immediately.
- Added an offline queue drain to handle large agent batches without running audio or losing commands. Tested 63 consecutive full-strip recalls. Prevented a one-parameter recall from coalescing with the neighboring manual adjustments in undo.
- Reproduced misplaced controller and automation targets before fixing them. Rechecked native and portable builds, the real-time allocation guard, the independent schema validator, file validation and actual playback gain with calibration impulses. Compared a saved mix with an equivalent pending edit and its WAV result. Tested fixed-size terminal frames and live preview navigation.

### Find a chord by ear, by feel or from existing notes

- Added **/** to Chords. Filter by size, character, phrase, key, root, bass, highest note, required and excluded tones, spacing and available voices. Try results on the current instrument, compare with the starting chord, hear the backing, pin or bring the selection to the palette. Large windows explain each tone.
- Added controller modes to keep a group of held notes, follow the exact melody register or choose a bass. **Y** can use tracker notes at the current row. Searches validate the sounding voicing after smooth movement and try inversions before adding a separate bass.
- Added `ion-song find-chords` with optional project, draft slot, tracker position, revision and result paging. Results include directly editable chord objects. The agent test searched for an altered thirteenth, saved a slot, wrote it to the tracker and queried the resulting pitches and touch without changing the file on lookup.
- Verified scale and root combinations, randomized constraints, instrument limits, gate boundaries and MIDI channels. Added mouse, keyboard and controller tests plus compact and wide screen snapshots. The five native test groups and independent schema checks passed.

### Propose, compare and merge work with an agent

- Added `ion-song propose`, `proposals` and `proposal` for submitting an edit, browsing pending and archived work, checking merge status, recovering the original request and inspecting field-level details. Added `--proposal ID` to `inspect`, `timeline`, `analyze` and `render` to preview a compatible merge with the latest saved project.
- Put proposal files in each project's `proposals/` directory. The header, request, base and candidate travel together. The CLI uses the same directory lock as project saves, compares the original file again at publication and uses a flushed staging file and a no-overwrite link. Repeating a request for the same revision returns the same ID. Proposals leave project saves, the last-opened project and recovery files intact.
- Added a pending count and **Ctrl+P** inbox with a compact view and a wide list. Added notes from the agent, timestamps, summary and detailed before/after values. Each tracker stack shows pitch, velocity, gate and non-default timing and trigger settings. Added keyboard and mouse selection, scrolling, archive, restore, conflict review, refresh and acceptance into the open document. Acceptance checks the local state, saved and recovery files and full proposal again before loading. It is one undo step. **Ctrl+S** saves it.
- Added **Space**, **a** and **b** for separate in-memory auditions in the inbox and in **Ctrl+G** external review. Listen to a song excerpt, choose the working draft and strip, switch sides, rewind, or change position and bar count. Use **m** to turn down the louder excerpt when both versions can be measured. Conflicted proposals compare the agent's original base and proposed result. Ready proposals include compatible local edits.
- Isolated instrument and effects processing in child `ion-song` renderers, passing documents and 32-bit stereo audio through anonymous memory descriptors. Windowed excerpts use the same playback path as export, up to 30 seconds. Added 5 ms monitor fades and off-thread reference reclamation. No comparison files are added to the project or library.
- Verified overlapping and independent edits, changed files and local controls during review, duplicate submissions, unreachable and damaged proposals, undo history, archive restore and recovery behavior. Added three terminal layouts and a live terminal test of an agent level change alongside an unsaved human rename. It compared, archived, restored, applied, undid, redid and saved the combined version. Cancelling a draft preview left both the empty strip and the draft intact.
- Compared a calibration reference with the exported float samples and measured levels. They matched. Ran rapid start and cancel, different callback sizes and durations, level matching, slow tempo bounds and the real-time heap guard. Verified Ctrl+G preview and cancellation on a running silent project.
- Fixed an inbox reminder that could immediately replace the reload result on slower terminals. Added a deterministic check for this case. Added thread CPU diagnostics alongside the existing six-voice wall clock limit after a sanitizer run competing with a compile exceeded the budget.

### Keep new controls and existing curves consistent

- Reproduced 23 mismatches when one editor changed a processor while the other altered its settings, or when the old automation shared a key with the replacement. Changing a device now bypasses the previous device's lanes at both scopes. The original points remain available and a deliberate new lane in an edit batch takes precedence.
- Separated moves, undo and file loading from replacement so they retain the intended active curves. Merge now checks that edited modulation, CC and automation targets still address the same device type on the same strip or return. Independent track controls still merge.
- Rechecked all 25 targeted automation, proposal and exchange cases. All 3,110 assertions passed before rerunning the full six native test groups successfully.

### Connect an agent directly to Studio

- Added `ion-song read` for page-by-page source inspection with saved revisions, proposals, JSON Pointer paths, track numbers and pattern IDs. Container summaries flag large values for expansion. Reads use the saved document associated with the revision even if another editor saves in the meantime.
- Added an optional standard-library Python MCP server, `./studio/run mcp` and installed `ion-mcp`. It exposes 16 tools in edit mode and four guides over standard input and output. Added read and review modes, single-project scope, opt-in media roots and mandatory revision checks for existing-project writes. Reused the CLI's checks and tools. Added [setup instructions](docs/MCP.md).
- Added per-operation schema discovery with all referenced definitions, bounded input and output, cancellation, independent pings, command timeouts and support for large edits in both directions. Kept configure/build diagnostics off the protocol stream.
- Checked the launcher and installed program with an independent standard-library client and Python MCP SDK 1.30.0. Verified all 18 operation schemas and three full contracts, four protocol revisions, complex chord preview, stale edits, malformed requests, scope checks and cancellation. Exchanged 4,096 silent events and checked automatic paging. All seven native groups and separate Ajv checks passed. The six groups built before the MCP test was added also passed under ASan and UBSan.

### Inspect a mix in real time and across an entire export

- Added **z** in Mixer and Bus for a live spectrum and EQ graph. Select any track, return or master, before EQ, after EQ or at its output. Inspect stereo, mid, side, left and right. Freeze, compare pinned frames, keep peak traces or probe a frequency. Tune the selected band to the strongest peak or the probe. The graph shows base EQ and a dotted curve when live targets differ.
- Added handle dragging, exact values, band selection, keyboard editing, learn and automation for the focused field. A whole drag undoes as one step, including both frequency and gain. A move back to the initial values cancels the step. Corrected the old mixer caption on returns, where the EQ follows the insert chain.
- Kept transforms and interpolation off the callback thread. A bounded capture queue tags the selected point and the active control values. Switching sources rejects stale blocks and discontinuities clear the live window. Covered every tap in the real-time guard and verified muted and dimmed signals.
- Added a **Spectrum** field to Export and **z** for a 13-band frequency report, L/R or mid/side RMS, energy shares, stereo correlation and a pinned reference with per-band differences. Added `--spectrum SCOPE` to `analyze` and `render` plus the MCP measurement tool. Protected the report from a project switch while measuring. Measurements include master output gain only for the master.
- Verified sinusoidal level calibration, fractional-bin peaks, Nyquist edge behavior, anti-phase signals, silence and full-file mean-square reconstruction at 12 lengths down to one frame. Resolved an equal-amplitude adjacent peak at the Nyquist boundary. Summed band energy agreed with the direct measurement within 1e-12 on these inputs.
- Checked compact and wide layouts, keyboard and drag gestures, undo, live controller mappings and rendering. A real pseudo-terminal ran a looped calibration signal, froze a reference, changed taps and compared two reports through a resize. All seven native groups passed. The previous portable build with MCP passed seven groups too.

### Stereo groups, routing and multitrack export

- Added four stereo groups with names, meters, trim, polarity, width, bass mono, ducking, six EQ bands, three inserts, fader, pan, mute, solo and both sends. Track outputs switch between master and groups with a 64-frame crossfade. Group solos combine with individual track solos. Muting a group closes its members' sends. Fixed center pan to be exactly unity and hard pan to be silent at the opposite channel.
- Added **M o** for assigning one or several outputs in a single undo step. **x** marks tracks, **n** names a group and **g** opens its fader. **M g** swaps banks. The mixer, bus and FX pages remember the selected strip when changing pages. **F g** steps through the group racks and expanded returns. Return slots two and three and the delay-to-reverb level are accessible. Fit the last EQ band at 80 × 24 and give EQ its own space when editing on a small screen.
- Added shared group names, `tracks[].output`, `track1.output` through `track8.output` and `group1` through `group4` scopes. Extended validation, per-control comparison, merges, automation, CC learn, spectra, mix snapshots, timeline queries, the JSON schemas and MCP tools. A legacy project opens with direct routing. Legacy mix snapshots receive neutral defaults for the new controls.
- Added **E** float choices for additive stems, full pre-group sources or both. `ion-song render --stems` includes all four group contributions when routing is used. The eight direct track files, group files and both returns reconstruct the master input without duplication. `--sources` saves each track before grouping. Both sets participate in no-overwrite publication and rollback.
- Tested sample conservation for 1,200 randomized blocks, group and member mutes, solo, files, migrations, conflicts, mouse and keyboard actions. Added a separate calibration-based command-line test for song and pattern automation, crossfades, source and mix exports, spectral levels and filename collisions. Verified all eight native suites, independent schema validation and the external Python MCP client.

### Loop recording and take selection

- Added **R t**. Select a pattern window, microphone or software input, master or track taps, 1–16 passes and up to two rehearsal loops. A capture and its range transport start on the same block. Complete cycles keep their exact frame count with the current tempo override and swing. **r** ends at the next seam, **F8** keeps full passes and **Esc** cancels. The capture grid stays fixed through song edits. Internal time supports up to 180 seconds here. Normal synced captures still handle external clock.
- Keep all passes in one project WAV with timing in its recording sidecar. The **b** browser reopens sets. The editor shows aligned pass waveforms, a row-by-row comp strip, keyboard and mouse range marking, gap insertion, local undo and redo, adjustable crossfades, looping, backing comparison and independent repeats. Use **Space** to hear one pass and **c** to hear the comp.
- **K** places the result as editable Fit clips, leaving the source unchanged. Earlier intact choices can be revised. A changed clip prevents automatic replacement. Explicit double **X** replaces only audio inside the target window and preserves crossing clips on both sides. One undo reverses the placed edit.
- Added `ion-song takes`, MCP `ion_takes` and the `comp` edit operation. A file inspection returns overlap count, linked occurrences, target timing and earlier take choices. The reader checks local filenames, metadata, sample rate, channel count, duration and actual file size.
- Verified non-block-aligned pass boundaries through master lookahead, pre/post track taps and simulated delayed input. Tested early stops, pre-roll cancellation, tempo changes, recording preservation, damaged sidecars, fades at high tempo and 400 randomized edit round trips. Added UI snapshots and drag checks plus a ninth test suite that opens the terminal, records silent passes, saves, undoes, redoes, accepts an agent edit and isolates a repetition. All nine native groups, Ajv and external MCP schema discovery passed.

### Safer recording and project storage

- Replaced process-wide temporary names with unique private files. The shared writer checks writes, flushes data and closes files before publishing. It also requests directory sync. An intentional project or configuration replacement preserves existing permission bits. First saves, WAVs, MIDI and new sidecars refuse occupied names, including dangling links.
- Combined recording and mix exports on one length-checked WAV/RF64 writer. Interleaving/fading now uses a 32 KiB buffer. A three-minute stereo take previously needed a second 65.9 MiB buffer when saving. Recorders can finish concurrently, select a new name after a collision and retain previously orphaned sidecars and slice folders.
- Drum slices are prepared together. On a failed publication the writer removes its own earlier files from the batch. Pads and undo history stay unchanged. A changed sidecar is left alone. Linked recording and slice directories are rejected.
- Added tests for simultaneous captures of identical length, retrying a blocked slice, incomplete audio, changed metadata, permissions and rollback after another writer replaces a file. Extended the audio allocation guard to group processing, live output changes and rehearsed loop captures. All nine native suites passed.

### Project versions and recovery

- Added **Ctrl+T** and a searchable command for version history, including earlier saves, named checkpoints and a local view of autosave conflicts. **n** keeps a snapshot of current work, **p** pins a previous version and **Tab** filters the list. **d** drills down to controls and tracker cells. **Space** compares each candidate against the working copy using the existing isolated A/B player. The player indicates which side is the version, external save or proposal.
- Restore a project, song, Chords workspace or one pattern with a single undo. Recalling a resized pattern retimes arrangement automation by section. A missing pattern returns to the pool. Copied automation for changed devices stays bypassed. Studio rechecks the source and local changes on acceptance. MIDI sync is rearmed across reviews.
- Write ordinary JSON snapshots into `versions/` alongside project media. Retain up to 20 prior saves within 256 MiB by default, always keeping the newest one when enabled. Settings supports 0–100 previous saves. Named snapshots and unrelated files stay outside rotation. An unavailable history folder produces a warning without preventing the main save.
- Added `history`, `checkpoint`, `version`, `restore` and `fork-version` to `ion-song`. Added `--version` to inspection, focused reads, timeline, analysis and rendering. The CLI can rescue an old version under a new name even with a broken main file. Added MCP `ion_history` across modes and `ion_checkpoint` and `ion_restore` in edit mode.
- Preserve separate conflict files for simultaneous sessions and PID reuse. Guard the recovery dialog with the original bytes. Account for equal file timestamps on low-resolution drives. The library preserves edits before switching projects. A failed quit autosave keeps the terminal open for retry or Save As. A last-chance failure reports to stderr.
- Tested history rotation, partial recall, undo/redo, protected device bindings, changed recovery files, missing versions, permissions and retention. Added four screen snapshots, a terminal suite with A/B and file-lock failure, interoperability tests and recovery from a deliberately damaged temporary document. All ten native test groups passed. The official MCP client discovered 17 tools in review mode.

### Playback diagnostics and terminal text

- Added **Ctrl+D** Project Doctor. Check the working copy, search by filename or control, filter by track and severity and follow a finding to the affected editor. A missing instrument, an empty sampler zone, a drum note missing every pad, an unlinked pattern, a broken automation target and an unavailable clip now have separate explanations.
- Check the actual expanded arrangement, including repeats, chance, section transpose, ratchets, linked clips at different tempos and automation precedence. Flag held keys exceeding available voices after cuts and retriggers. **F4** repairs an eligible fixed voice count as one undoable edit. The repair leaves chords and gates unchanged and respects voice automation.
- Added `ion-song doctor` and MCP `ion_doctor` in all modes. Both support revision checks, read-only previews, grouped findings, counts, paged locations and suggested next actions. Fixed `timeline --at` to account for group routing, mute and solo. Added before-group status, destination and four group states.
- Fixed long project and recording headers crowding out clock and device status. Keep the text at the cursor visible on long prompts, filters and paths. Use terminal display cells for ellipses and backspace through combining marks and multibyte characters across the main prompt and search fields. Path completion stops at a complete character.
- Passed ten native suites, including terminal layouts at 20 widths, four new screen snapshots, doctor navigation, voice repair and undo, agent checks and automated group mutes. The separate scale test queried one million cuts and diagnosed one million silent attacks in 125,000 rows. It grouped the latter into 16 actionable findings and left the project unchanged.

### Pattern pool and alternatives

- Added **F2** across Studio. Search by pattern ID, title, track or section. Browse all patterns, unused alternatives or linked patterns with per-strip activity and direct jumps to repeated uses. Open a missing placement from Project Doctor.
- Added auditions of an isolated source, the current destination and a proposed replacement. Loop the comparison before editing. Insertion, independent copy, append, replace and layering support one-step undo. Replacing one repetition splits a linked order and keeps section tempo, transpose and surrounding uses.
- Select individual tracks to bring in their note cells, audio and local automation. Crop to the existing rows or fit to the destination. Create a separate pattern so the originals remain available. Guard the removal of unused patterns and keep linked patterns safe.
- Added usage counts, order links and occupied strips to `inspect`. Added `place_pattern` for agent placements and isolated `--pattern` previews in `timeline`, `analyze` and `render`. Added MCP pattern auditions in timeline and analysis, including unsaved edits.
- Added randomized placement tests, four screen snapshots and an end-to-end terminal test. All eleven native suites passed. An independent JSON Schema validator and the official MCP Python client also checked the new workflow.

### Starting inside a held note

- Added **A → j** to choose note chase. Start with keys still down at the playback cursor, using the original attack order, velocity and remaining length. By default the Drum engine skips chased hits. Choose All to include it or Off to wait for new attacks.
- Indexed the effective gates of each MIDI pitch on the control thread. This keeps seeks and loop restarts bounded and allocation-free on the audio thread. Earlier cuts, retriggers and chance decisions are resolved before lookup. A chord audition with the backing track keeps sustained keys on the other strips.
- Added `song.note_chase` to the project, schema and inspection tools. Playback, MIDI Continue, ranged audio rendering and ranged MIDI files now use the same policy. A timeline position query identifies the policy for each track.
- Tested arbitrary seek frames against a full scan, strummed extended voicings, cut and retrigger boundaries, loop timing, a published edit during playback, external clock positions, ranged MIDI through a tempo change, undo, old files and the real-time allocation guard. All eleven native suites passed.

### Controller expression from performance to MIDI file

- Added `track1.midi.bend`, `track1.midi.wheel` and `track1.midi.pressure` on all eight strips. Gestures use the synth bend range, the wheel input and the channel aftertouch modulation source. Both the terminal and agents can edit the underlying values or write curves. Live movement stays out of the saved parameter store. A short touch overrides a lane, playback stop restores live input, and panic or a channel change clears it.
- **S → Y** chooses pattern expression, a song pass across repeats or notes only. Keep up to 32 samples per row independently from note quantization. Smooth continuous moves, hold during pauses, honor CC1 mappings and skip bypassed or full lanes. Undo a take's notes, gates and expression in one step.
- **U → Y** cycles the three controls directly. **F9** records one from the native MIDI channel without a learned assignment. The parameter picker, automation tools, version history and agent schema use the same keys.
- MIDI files now import and export bend, modulation wheel and channel pressure, including a file of controllers alone. Export resolves overlapping pattern and song lanes, samples explicit breakpoints and smooth ramps, returns to neutral at a range end and reports conflicting channels. Added `--no-expression` and separate CLI event counts. Extremely dense imports keep the endpoints and warn when thinning is needed.
- Added three UI snapshots, live controller and modulation probes, checks of all 16,384 bend values, undo, panic, changing channels, looped overdubs, mapped CC1, dense input, playback, MIDI file round trips, missing assignments, CLI and independent schema tests. All eleven native suites passed with the expanded real-time allocation guard.

### From the tracker back into Chords

- Added **C → Z**. Turn the selected part of one strip into editable slots, compare the original, the draft and individual chords, mark any consecutive slots, append, replace or save a separate named idea. Leave the original tracker notes intact.
- Preserve the section's transpose, register, strum direction and gate when possible. A full upper voicing over a separate bass now has priority over an ambiguous pitch-class match. Named shapes use the palette's spelling. Custom intervals keep unusual voicings. Show the differences when attacks, gates or dynamics require approximation. Octave folding is opt-in.
- Added `ion-song read-chords`, MCP `ion_read_chords`, the `read_chords` edit and order-aware `write_draft`. Recheck the revision, report ignored notes and lossy changes, and require explicit permission for a simplified conversion. Read-only previews accept an edit, stored version or proposal.
- Checked more than 1,200 isolated chord settings across all scales, actual register, gate and strum round trips, a transposed extended slash chord, source comparison, undo, redo, stale edits and four new terminal views. All twelve native suites passed. Ajv and the official MCP client validated the new schema and preview flow.

### Piano roll, drum sequencing and pitch-specific edits

- Added **S → G** as another view of the same tracker strip, with the same cursor, undo history, recording arm and step defaults. The piano roll shows durations, microtiming, retriggers, release marks, chord labels and guide notes. Fold down to a scale or just the keys in use. Keep altered tones visible. The kit view opens on Drum strips and fits all 16 pads on an 80 × 24 terminal.
- Resolve kit triggers from the actual pad assignments and the section transpose. Group layered pads by key and keep unassigned hits editable. Tracker auditions now honor the section's transpose. A reload of the same project preserves the grid view.
- Draw note lengths, paint or erase steps, move and mark pitch ranges by mouse or keyboard. Handle repeated attacks at different times in the same cell. Preserve the selected delay when moving a single hit. Copy and paste pitch ranges without erasing other keys. One drag is a single undo step. The bars edit velocity, gate, delay, probability or roll and interpolate over skipped mouse positions.
- Added pitch lists on the agent `erase`, `transform` and `copy` operations. Added `move` and `overlay` switches for overlapping edits with explicit conflict checks. `inspect` includes kit mappings, sample state, choke groups and parameter keys.
- Checked kit transposition, altered pitches, overlapping moves, collisions, gesture grouping, per-hit values, five UI snapshots and a live terminal mouse handoff to an independent agent process. Updated the suite with `studio-grid` and expanded the schema tests. All thirteen native suites passed.

### Keyed dynamics and mix diagnostics

- Added **DYN EQ** with bell, shelf and detector-driven broadband modes, **3-BAND** with phase-matched Linkwitz–Riley splits and **SHAPER** for independent attack and sustain. Use internal detection or any raw track including a muted one. All settings use the shared parameter, automation, MIDI, mix recall and agent paths.
- Extended **F** with numeric entry, scrolling, live meters and **t** for temporary detector, band and difference listening after the recorder. Return to the full mix with Esc. Added **E → d**, gain statistics and direct jumps to the row or insert. Included the same information in `analyze` and `render`. Kept limiter measurements separate.
- Checked crossover reconstruction, center gain, stereo isolation, sidechain order, automation sweeps, null differences and recording isolation. An independent calibration verified 6 dB of reduction in the rendered file. Added small and full terminal snapshots and a live report navigation test. All 14 native test groups passed.

### Compare effect settings before applying them

- Added **F → h** with 29 task-specific presets and eight reset entries. Search names and descriptions, compare A/B while playing, blend by keyboard or mouse, inspect the changed values and automation, then apply as one edit or leave the original intact. **n** saves a personal setting under a new name and **Tab** jumps to personal settings.
- Keep bypass state, detector sources, fixed wet returns, mappings and automation. Resolve values into each project. Validate local files, skip damaged presets and symlinks, and preserve any file already present when saving.
- Added `ion-song effect-presets`, `capabilities.effect_presets`, factory IDs and blend amounts in insert edits, and preset discovery in MCP `ion_parameters`. Each processor only accepts its own factory keys.
- Independently validated the catalog and edit schema with Ajv. Exercised all 37 factory settings through local files. A real terminal save, search, A/B preview, undo, redo and project save produced the same dynamics report as the equivalent agent edit. All 14 native test groups passed.

### Search large sample folders from the tracker

- Added **Ctrl+B** or **L → b** with background scans, a live search field, waveform audition, personal stars and tags, folder and tempo sorting, and direct placement on sampler tracks, drum pads or the current pattern. Review replacements before changing occupied destinations.
- Added an optional local SQLite index with atomic refreshes, retained labels for missing files, metadata checks and skip rules for hidden files and symlinks. Filename and tag hints are labelled separately from measured file properties.
- Added `scan-samples`, `samples` and `tag-sample`. Agents can use `ion_media` with `indexed` to search current audio within the project and configured roots. Existing projects still load with no sample database.
- Moved default sorting to the worker and coalesced text entry. A 131,072-path silent library test reached the last filtered item in 67 ms after initial loading. Covered simultaneous refresh and tagging, label retention, terminal placement and an independent CLI readback.
- Made the standalone six-voice performance test use the same floating-point mode as Ion's audio callback. It now restores the caller's mode after measuring. This avoided large test-order-dependent slowdowns from tiny decaying signals. The original timing threshold passed ten consecutive runs and all 15 native suites passed.

### Find every use of a file and repair moved audio

- Added **Ctrl+B → l** and **b** on a file warning in Project Doctor. **r** retries remounted files without a project edit. Browse matching names or search for a renamed file. Listen, stage replacements, inspect affected pads and clips and review the list with **W** before applying it. Undo the whole operation at once.
- Rank same-name choices using saved size if available, common directory names and case. Exclude changed index entries, symlinks and audio too short for a source offset. Flag shortened windows and skip them and ambiguous names during bulk staging. Leave file identity to the player.
- Added `ion-song media` and `ion_files` with paging, use locations, preview support and scoped candidates. Added a revision-aware `relink` edit with exact use counts. Simultaneous changes preserve existing clip and pad settings and avoid cascading path substitutions.
- Verified 80 C++ assertions including unused patterns, stale assignments and undo. Tested the terminal with a moved folder, duplicate names, a renamed file and a pad sharing a clip. Undo, redo and save produced the same media inventory as an independent CLI preview. The MCP test excluded an out-of-scope file with the same name. Ajv checked the edit contract.

### Play external instruments

- Added an optional ALSA sequencer output, `--list-midi-out`, `--midi-out`, `--midi-to` and `--no-midi-in`. The new port stays off until enabled. **Ctrl+O** controls the connection, per-strip channels, program, transpose, controller thru, expression, eight assignable controls, clock, delay and whether to include previews. Empty routed strips can drive a hardware synth on their own.
- Added 64 automation targets and exact frame offsets for note, expression and clock events. A separate writer handles delivery and recovers from failures. Transport, mute, overlapping keys, routing changes, queue overload and emergency release track the actual receiving channel. Clock output maintains fractional phase across short loops and pauses while following another clock.
- Added `song.midi_out` to project edits and schemas, route and control readouts to `timeline --at`, and external playback and range checks to Doctor. Audio export remains local to Studio. Record external returns to include them in a bounce.
- Verified all 16,384 bend values, gate balance, 1,200 clock pulses across 350 one-row loops, delivery failures, real-time allocation guards and a silent terminal round trip with an independent CLI reader. All 16 native suites passed. Added a separate sustained MIDI test with an in-memory receiver. This machine has no `/dev/snd/seq`, so the physical-device path and optional ALSA loopback remain unverified.

### Hear a rhythm before writing chords

- Added **C → G**. Audition a stack, pulse, rising, falling or bouncing arpeggio, outside-in or inside-out movement, or alternating bass and upper voices. Copy to Custom and click individual voices. Added rests, ties, voice groups, per-step accents and gates, cycle length, fit, local undo/redo, an overview of velocities and a playhead. Voice positions use the finished inversion, voicing and slash bass.
- Listen to the original, edited shape or pending draft, including arrangement backing. **y** applies the rhythm to every slot while preserving each chord and duration. Saved drafts, favorites, symbols, chord search, timed pad playback and take review carry the style. Held pads still follow physical keys. Voice fitting and search consider the largest simultaneous attack.
- Added optional `chord.play` and `play_chords` edits by style or source slot, `harmony` discovery, `inspect` playback summaries and schemas. Single-cell edits explicitly require a stack. Draft previews and writing use the same clipped gates, strum, step timing and section transpose. All resulting tracker notes remain directly editable.
- Tested 1–13 voices, partial steps, clipping and direction, malformed inputs, working and saved drafts, undo, searches and previews. The first eight focused tests passed 3,303 assertions. An independent terminal run reproduced the agent preview event for event after editing a complex voicing, switching styles, resizing, comparing and saving. Added two visual snapshots. Ajv caught a missing object type in a schema constraint and passed after correction.

### Mark passages and hand off tasks

- Added **Ctrl+N** for named markers, tasks, an inbox, owners, details, replies, completion, filtering, exact ranges, quick drops at the playhead and looped review. Jump to the tracker, arrangement, automation or audio. **F11 / F12** and **Ctrl+Left / Right** visit positioned cues. The tracker and arrangement display their locations.
- Cue edits use the shared undo history without rebuilding the playback plan. Ripple follows the section, repeat and starting row. Losing an anchor retains the conversation in the inbox. Stable IDs allow independent proposal fields to merge and show a conflict for competing replies.
- Added `song.cues`, the `cue` edit, `ion-song cues` and `ion_cues`. Inspect counts, find overlapping rows or reply text, preview proposals and use `timeline --at` to see active items. MIDI exchange carries placed marker titles via cue point metadata. Details, owners, task titles and replies stay in the project.
- Tested 124 focused assertions and two terminal sizes. The real terminal handoff combined an agent reply and fader proposal with the player's unsaved detail on the same cue. Verified undo, redo, save, search, jumping to the second repetition, inbox preservation and unchanged saved bytes before acceptance. Strict schemas, the standard library client and official MCP client passed, including 23 edit operations. All 18 native tests passed.

### Recordings that span the arrangement

- Added up to 1,024 absolute song clips alongside the pattern clip lists. **D G** switches between them. Copy selections across lists, edit fades, split and trim at fractional rows, loop selections, reverse, pitch and stretch across repeated sections. Tracker indicators distinguish song and pattern clip starts. Song clips retain their position during arrangement changes. Shortening the arrangement past a clip start is guarded.
- Added **Song clip** as a recording destination and **C** for song placement in **Ctrl+B**. Included these references in collection, import, Save As, repair, Doctor, change summaries and MIDI omission warnings.
- Added `scope: "song"` to `clips` and `clip` operations, `to_scope` for cross-list copies, `--song` for stretch, absolute-clip counts and timeline source information. Updated the schemas and tested the agent media permissions with clip patches.
- Updated both internal and MIDI-clock playback to carry recordings into later sections on seeks and hot edits. The audio thread keeps open regions in a fixed array. Long clips preserve timing anchors across clock history rollover without retaining every pulse in the song.

- Verified exact stereo split identity across tempo changes, reverse reads, loops, fades and Fit. Checked seeks from the middle, hot updates, 85,000 MIDI clock pulses, transfer between scopes, recording placement and undo. The terminal/CLI handoff produced byte-identical float exports after a split, file relink and project collection. All 19 native test groups and the independent schema validator passed.

### Punch recording and long files

- Added **R P** to rehearse and capture a precise range of song rows, with up to eight bars of lead-in. Use an existing cue, drag the ruler or enter the boundaries. Select the master, input or selected tracks. Use a separate destination strip for overdubs.
- **Layer** keeps earlier audio. **Replace** splits overlapping song clips and preserves the material on either side. Both modes leave notes and pattern clips in place. Placement is one undoable edit. Stopped or interrupted takes stay out of the arrangement. Discarding a take with Esc removes the temporary file.
- Added a 262,144-frame disk queue and a bounded live waveform. The disk worker patches the WAV length and publishes a finished file with frame counts and punch details. The audio thread does no disk I/O. The UI checks for a changed arrangement or incomplete take before placing it.
- Raised the sample loader and index limit to 15 minutes. Conversion reads bounded blocks and retains the processed sample for playback. Tested conversions from 8 to 192 kHz, channel mapping, resampling guards, swung punches, changed tempos, cancellation, source gaps, full queues, early stops and undo/redo. All 20 native test groups passed.
- Ran a continuous 15-minute silent take in a real terminal. All 43,200,000 stereo frames reached disk, the file size was exactly 345,600,044 bytes, the placement survived undo, redo and save, and a new CLI process found the expected source position on the final row. Resident memory during the sampled capture checks was about 23 MB. The decoded sample requires its own memory for playback.

### Song View and crossfades

- Added **A H** for a horizontal arrangement with track meters, note velocity and gate display, waveform estimates, automation points, occurrences and cues. Zoom, follow, step by beat or bar, drag or mark rows, loop, leave tasks, enter the tracker or waveform editor and open punch recording on the marked range.
- Added staged moves, cross-strip copies, splits, trims, repeat, reverse, disambiguation of layers and selection-based editing of song clips. Cut and paste preserve spacing between clips. A full range edit takes one undo.
- Added linear, equal-power and smooth fade shapes. Use **h** or **J** over a partial overlap to match both ramps to the actual playable interval. Added `fade_in_curve`, `fade_out_curve` and the `clip` operation's `crossfade` action. The scheduler shares its tempo and swing calculation with the editor, both clocks and punch recorder.
- Added `timeline --overview` and MCP `ion_timeline` with `overview` for the same row windows. A bounded report covers actual scheduled note density, cuts, held gates, audio windows, enabled automation points, sections, cues and tasks. A zoomed window seeks directly to the first row and preceding held notes.
- Verified gain relationships sample by sample, split equivalence with simulated MIDI clock, every small row window, a million scheduled attacks and a million cuts, agent previews, strict JSON Schema, compact and wide snapshots, mouse selection, keyboard edits, the terminal handoff and stale revisions. All 21 native test groups passed.

### Make a controller layout for complex chords

- Added **C y** with 16 independent project pads, per-pad labels, exact MIDI trigger numbers, one-key and full-layout learning, and a mode for ordinary notes between chord triggers. The existing seven white-key pads are still available.
- Use **Tab** for the working draft, favorites or a scale page. Copy, swap or clear sounds without changing hardware assignments. Select a pad and use **e** to bring the shape back to the editor. **F4** checks polyphony across the whole page.
- Extended the **F3** chord recorder to capture a page with each shape's timing and play style. Through notes stay out of the draft. Sustain, legato keys, shared pitches and remapping during a held note keep track of the original notes until release. The live audio path uses fixed-size data. Editing pads or the draft during playback leaves the backing plan running.
- Added `song.harmony.pads`, `pad_thru`, the `chord_pad` edit and `chord_pads` summaries to CLI and MCP. A page of learned assignments is one undo. Project merges distinguish individual pads.
- Verified live MIDI simulation, sustained note releases, a complete 16-key remap and undo, record/review, strict schemas and a shared project in an actual terminal. The player set one key and label while an agent renamed another pad. Both changes survived proposal acceptance, save and reload. All 22 native test groups passed.

### Compare a mix with a local recording

- Added **B j** and **Shift+J** in the **Ctrl+B** sample browser. Choose a passage from the unsaved arrangement and a time in a file. The isolated renderer measures both sides over the same duration. Use **Space** to switch in place. Level matching only reduces the louder side. Common monitor trim protects peaks without changing the report.
- Added a loudness graph, raw levels and dynamics, time of each true peak, stereo correlation, mid and side RMS and a 13-band energy difference view. Direct time-domain RMS preserves exact mid or side cancellation. Short files trim both measurements. The file reader seeks with sample-rate conversion aligned to the original timeline and bounds memory to the excerpt.
- Added `ion-song compare` and read-only MCP `ion_compare` with project revisions, edit and version previews, mix versions and pattern isolation. Neither command writes audio or a project edit.
- Verified identical export comparisons, gain and null checks, off-rate seeking, silence, anti-phase signals, cancellation, file permissions, keyboard and browser selection, and unchanged mix and reference files. All 23 native test groups passed.

### Count in before recording

- Added **Ctrl+W** to arm MIDI and loop a pattern from its first row after a count. **F8** or **Ctrl+W** ends this overdub. Added **Ctrl+E** for timing options and **Ctrl+L** for the playback click. Local config stores visual, count-only, armed and always-on modes, 0–4 count bars, level, accent, beat divisions and an optional cue file.
- Embedded one short mechanical click made with Sound. Selected the clear recording, trimmed the attack and decay, folded to mono, leveled it and faded the tail. The built-in and custom sounds both use a preloaded buffer and lock-free exchange. The control room adds clicks after the master tap with the same sample delay as the limiter.
- Counted at the destination tempo and preserved phase for starts between beats. Input and knob recording, outgoing transport and tracker events wait until the first frame. Loop takes and punch starts include the count before any rehearsal. External MIDI clock, previews and exports skip the lead.
- Tested button and keyboard operation, reading a 44.1 kHz custom cue, concurrent sample replacement, non-block-aligned starts, visual count, secondary tempo, incoming and outgoing clock, clean master takes, cancellation and clean mixdown. All 24 native test groups passed.
- Added optional wall-clock acceleration to the simulated clock stress test. The audio engine still renders every frame.

### Hear and edit voice leading

- Added **C v** with a line for each moving voice, a before/after travel readout and clickable notes. Hear one note, one chord, a change or the whole loop against the arrangement. Compare the original with **A / O**. Local undo, release, reset and cancel are available until **Enter** commits a single project edit.
- Added Flow, Compact and Open fits. Search considers each boundary, including an optional return to the first slot. Pin whole chords, keep the top or bass line intact and limit the range. Move one voice, rotate outer notes or shift a slot by an octave. The solver preserves repeated pitch classes and explicit slash basses.
- Stored independent octave choices in projects, saved ideas, favorites and pads. Kept automatic smoothing for unedited slots when it produces the same result. Changing a shape clears the old voice mapping. Changing the rhythm keeps it.
- Added `lead` for agents, `draft[].octaves` and `voice_leading` reports with MIDI key pairs, common keys, travel and largest jump. Covered 110 qualities, 128 slots, changing voice counts, locked and unplayable ranges, undo and agreement between terminal and CLI.

### Draw automation and compare by ear

- Added **U d** to try Ramp, Ease, Triangle, Swell, Pulse, Pump, Steps, Random and Drift. Fit the shape to a marked range or start from one bar. Choose a turn time, number of cycles, seed, native endpoints and knob taper. Edit with keys, fields or mouse. **Space** loops the new shape and **o** plays the original over the same fractional interval.
- Kept individual editable lane points, bypass settings, surrounding points and the outgoing type of an existing last point. Protected occupied ranges until explicitly enabled for replacement. Local undo and cancel preserve the original. Enter writes one undoable edit.
- Added the `curve` action `draw`, agent schema variants, `capabilities.automation_shapes` and tested terminal and agent output against the same values. Verified integral toggles, repeatable random shapes, short lane budgets, protected rows, frequency and fader tapers, edge values and fractional previews.

### Long sessions and large frame counters

- Added optional acceleration and deterministic starting clocks to the transport and external-clock test tools. New CTest cases cross the two 32-bit boundaries with live edits and independent MIDI, render and control threads. No clock offset is applied in normal Studio use.
- Completed two accelerated 1,440-second playback simulations, one around 2³¹ frames and one around 2³², each with 1,440 edits, 48 saves and 12 restarts. Each matching 1,200-second MIDI run received 116,451 events, recovered 102 of 102 deliberate interruptions and balanced note attacks with releases. No faults or lost input were reported.
- The host ended earlier long test processes with signal 15. The last uninterrupted reports covered 38,940 seconds of playback and editing, 31,320 seconds of incoming clock, 6,120 seconds of outgoing MIDI and 980 agent and player handoff cycles over 29,378 seconds. These are partial runs. The independent 15-minute punch recording ran through completion.

### Play and save synth sounds

- Added **I h** with 48 Studio factory sounds for Plaits, FM, Acid and Chip. Filter by text, family, voice count or engine. Hear a note, a chord from the draft or a live controller before loading a sound. Switch between the current patch and the candidate during playback. Mark favorites, save your own patches and undo a load.
- Added smooth transitions into the selected instrument with held keys, sustain, live MIDI and song notes. The audio thread passes old engines to the main thread for disposal. Preview strikes remain local. Switching engine type needs confirmation. Project saves embed the chosen instrument settings.
- Added a level control for FM and Plaits and checked each factory sound's level and release. Fixed sustain, repeated keys under pedal, reset and all-notes-off behavior across the synth engines.
- Added `ion-song sounds` and `save-sound`, `tracks[].sound`, factory match reporting and `ion_sounds`. Personal sound access in MCP requires `--sound-library`. Verified 48 patch renders, no audio-thread allocation during selection, terminal and CLI exchange, SDK operation and compact and wide screens. The native suite passed all 31 groups.

### Edit recorded timing and transfer the feel of a part

- Added **S k** to work on one strip, a marked multi-track range or just the key at the cursor. Compare seven starting points with the original, see changes in milliseconds, velocity and gate, and apply with one undo. Non-destructive previews expose linked uses and edge adjustments.
- Added partial quantization, triplets, swing per part, nudge, repeatable humanization and chord grouping. Repeated pitches, explicit release order, block boundaries and the 16-event cell limit are protected.
- Added **7 Learn** to extract repeating timing, dynamics and gate lengths by median from another strip or pattern. A blank source beat preserves the destination. Agents can inspect the same template with `ion-song groove` or `ion_groove` and transfer it through the `groove` operation.
- Checked fixed versus live references, source preservation, pitch filters, variation over 8,192 notes, compact through wide layouts and identical terminal and agent edits. Fixed a zero-based track number found during snapshot review. The official Python SDK exercised 24 tools and 26 edit schemas.

### Find the next chord by ear

- Added **C w** with seven choices per page. Mix, Settle, Bright, Dark, Float, Tension and Surprise consider the key, actual voices, neighboring chords and the optional return to the first slot. Filter for rich harmonies, allow outside notes, retain a top key or bass pitch and keep choices directly in the working draft.
- Hear a note, chord, transition, trial loop or original loop. The wider layout includes a keyboard, added and removed tones and the movement of individual voices. **F9** puts the choices on the white keys and **F4** fits available synth voices. Enter keeps one change and advances. Ctrl+Z undoes it.
- Added `ion-song next-chords` and `ion_next_chords` with editable slot operations, partial draft previews and support for archived or proposed versions. Verified all scales, three registers, locked notes, complex voicings, controller releases across page changes, the exact operation in the terminal, Ajv checks and the official Python MCP client with 25 tools.

### Print and resample

- Added **S P** for turning an instrument, track, group, effects return or the master into an arrangement clip, sampler, drum pad or 32-bit float WAV. Choose a pattern, block or song range. Preview with meters, include preroll, add a release tail and optionally mute a source strip. Undo reverses the placement and mute together.
- Added dry and instrument-only offline taps. The preview uses a separate process and the current unsaved project. Checked cancellation, protected filenames, occupied destinations, changed revisions and clip lengths when a version's tempo differs from the saved one.
- Added `ion-song print` and edit-mode `ion_print`. A dry run measures without saving. A full print writes media and can return an editable placement packet with the saved revision. Verified terminal and CLI round trips, sample equality against float exports, master latency compensation, Ajv and the Python MCP SDK with 25 review tools and 29 edit tools.

### Compact tracker lines for players and agents

- Added **S t** with typing, mouse caret positioning, per-key and whole-strip readback, undo and redo, an event preview and original versus edited loops. Empty, overlay, replace and single-key modes define which existing notes survive. Pattern use counts and changed event counts are visible before applying.
- Added `ion-song steps`, `ion_steps` and a `steps` operation. Type notes, stacked voices, complex symbols, voiced draft slots, individual draft keys or compact hit strings. Add gates, microtiming, chance, ratchets, ties, releases, stride and repeats. The project stores the same individual tracker events as hand entry.
- Round-tripped a full 8,192-event strip and checked a real terminal against a CLI batch with a complex chord, a single-key edit and one undo. Verified Ajv and Python SDK access to 27 operations, 26 review tools and 30 edit tools.

### Drum kits and pad audition

- Added six original kits and 96 one-shots on **S K** and **I K**. Strike a 4 × 4 pad grid with the keyboard, mouse or controller. Compare a running pattern with its original instrument. Load a kit, switch samples while keeping controls, fill vacant pads or replace one piece. Existing trigger maps stay intact unless reset explicitly.
- Synthesized and cached the drums off the audio thread. Separated local strikes from the saved synth, preserved the transient during instrument changes, and kept simultaneous tails and choke groups alive. Stored versioned references that survive saves, custom kits, import and sample collection without bundling extra files.
- Added `ion-song kits`, `ion_kits`, `tracks[].kit`, `samples[].drum` and per-pad IDs in the agent summary. Checked all 96 waveforms for levels, stereo balance, offset and tails. Verified the schema with an independent validator, the tool calls with a real MCP client and the exact same kit edit in the terminal and CLI.

### Start a session with instruments in place

- Added **S i** and an empty-strip shortcut. Six setups pair 42 synth patches with six drum kits across eight consistent roles. Audition individual notes, draft chords, an in-key ninth, drums or the input channel. Browse, pin roles from other setups and load only the selected tracks. **C** loads and opens Chords.
- Protect existing instruments, timeline and pattern audio, hardware MIDI outputs, names and non-default mixer values. Toggle the suggested balance and hear the fader, pan and send settings before accepting. Load and undo the entire selection in one step.
- Added `ion-song setups`, `ion_setups` and the `setup` edit field. Verified all six setups, saved state after one undo and redo, partial setups and variants with the CLI, a real terminal, JSON Schema and MCP clients. Put the first chord, controller and handoff paths at the top of the README.

### Chord drafts across several instruments

- Added **C Q** with seven starting layouts and per-strip voice choices, octave, velocity and play style. Choose exact numbered voices, follow a slash bass or separate alternating positions. Loop a single chord or a range, solo, compare with the original or hear the result in the arrangement.
- Preview a missing instrument without changing the project. **F4** loads needed sounds and fits voices. Confirm linked edits, replacements and suggested instruments before writing. Emit editable tracker notes into existing or fresh patterns while keeping the draft.
- Added `ion-song parts`, `ion_parts` and the `parts` edit operation. Tested splits and recombination across all nine original play modes, long drafts, transpose, duplicated sections, slot ranges and automation movement. Verified the actual preview signal, a complete terminal-to-agent round trip and the schema with two independent clients.

### Chord sheets for players and agents

- Added **C :** and **C ;** for typing or pasting scale degrees, extended and altered chords, slash bass, barlines, durations in rows or beats, repeats, holds, velocity, inversion and register. Read an existing draft with **Ctrl+R**. References preserve hand-voiced slots and custom rhythms exactly.
- Reused the Step text editor for caret placement, word navigation and Unicode accidentals. **Enter** inserts a bar in typing mode. **Tab** switches to review. A keyboard follows the selected slot or playback, with labels for shared, added and released keys. Audition one chord, the new material, the old draft or the full change, with optional backing. A vacant strip can borrow a sound temporarily. **Q** carries accepted edits into Parts.
- Added `ion-song chart`, `ion_chart` and the `chart` operation. Tested catalog round trips, degree colors across all scales, project meters, custom-slot references and failures. Verified the same seven-note split, replacement confirmation, cancellation and undo in a real terminal and from the CLI. Checked the editor and schema through two MCP clients and an independent schema validator.

### From a player’s cue to a reviewable edit

- Added **Ctrl+N B**, `ion-song brief` and `ion_brief` for a shared starting point. Show an agent request and the concrete commands for the saved project and selected cue. Show unsaved state and allow saving from the handoff page. Opening it leaves all communication up to the player.
- Return the task and replies, active section and pass, chord sheet, track names, assigned drum keys, previewable step operations, scoped automation and clips. Distinguish transport time from pattern rows. Keep all pitches relative to the source before order transpose. Compact pages shrink on dense stacks and end at passage or pattern boundaries.
- On a shared pattern, prepare an isolation operation using the same logic as **S u**. Point the step operations at the independent copy. Keep a linked edit available as an explicit choice and report when there is no capacity for a new pattern. Read assignments before the audio loader finishes so the drum map is complete during startup.
- Added `AGENTS.md` as a short entry point alongside the full editing contract. Tested a proposal affecting only the middle of three passes, retention of the original automation, CLI and MCP rehearsal, full and dense projects, and the live terminal handoff. Separated the handoff snapshot from existing shared test fixtures. Rebuilt portable and sanitizer presets. All 40 groups through this milestone passed in each build.

### Tracker orientation and row audition

- Added a small starting toolbar for a fresh project and a clickable guide for larger windows, with routes into instruments, chords, drums, MIDI, audio and project tasks.
- **F4** shows or hides the strip inspector. Read the current instrument, polyphony, input and hardware route, per-voice velocity and length, pitch changes under section transpose and a chord match for a pitched stack. Read the activity of every track on the pattern map. Click a column to jump to its first event. **{** and **}** wrap between attacks, releases and clip starts on the selected strip.
- Added **F3** to preview one row or a marked row range once across all strips. Bypass count-in, leave the cursor where it was and protect recording and external sync. Checked new and populated layouts, map clicks, cursor wrap, range audition and a real terminal resize.

### Start a song with the draft

- Added **C !**, **C Q !** and the `start:true` destination for `parts`. Fill the first pattern from row zero, set its length to the chord performance and split longer drafts at slot boundaries. Keep names, IDs, tempo, unused patterns, instruments, the working draft and unplaced tasks.
- Protect existing notes, releases, clips, lanes, pinned cues, section transposition and repeats. The existing cursor, replace and new-pattern choices keep their behavior. Added contextual buttons for auditioning and transferring a draft and a chord sheet shortcut to the empty list.
- Tested exact single and split results from both interfaces, long drafts, a full set of refusal cases, undo and JSON Schema. The official MCP client and the standalone client both checked a first loop without saving.

### Follow the master through the song

- Added **E a h** for a time graph of the final master, with sample peak, stereo and channel RMS, momentary and short-term loudness, limiter reduction and channel correlation. Click or drag to inspect, zoom in, press **g** to find an extreme, **Space** to listen to the live mix around it and **Enter** to edit there.
- Pin a measurement with **n**, reanalyze and use **G** to locate the largest change. Compare only matching time and row ranges. Guard listening and navigation after a change. Keep profile and spectrum pins independent.
- Added `--profile` for `analyze` and `render` and the same option in `ion_analyze`. Stream up to 256 slices after gain adjustment, preserve limiter timing and distinguish undefined readings from zero. Verified every slice against unnormalized and normalized float output. Tested terminal controls, timing changes, stale results, tail locations, peak navigation and the Python MCP client.

### Turn a loop into an arrangement

- Added **A f** for Scenes. Start with Build, Contrast, Peel back or Single. Choose layers per scene, change repeats, label and move rows, duplicate and undo. The time map shows layer entries and exits across the proposed run. Click a segment to toggle a track. Loop one scene or all of them before writing.
- Expand one pass or insert after the entire section. Review pattern IDs, links and the effect on arrangement length before committing. Preserve other passes, tempo and transposition. Keep the source in the pool, with an explicit option to link identical selections. Apply the entire change as one undoable edit.
- Added `scenes` to the edit contract and MCP operation schema. Specify new pattern IDs to continue working on individual parts in the same request. Tested empty layers, automation, cue anchors, cuts, clips, shared sections, pattern limits, reversible previews and an exact match between the agent and terminal projects.

### Follow sustained notes in the tracker

- Show written gate lengths on empty rows. Thin lines follow held keys through retriggers, cuts and fractional timing. The end marker shows the final occupied row. **;** hides the marks and **'** jumps to the source voice. The inspector and field bar include a clickable route back to the attack.
- Kept write entry and editing on those rows available. Made long and very short gate values readable in compact cells. Added checks for polyphony, fractional boundaries, silent attacks, rolls, source navigation and narrow cells. Verified the keys in the live terminal without changing the file.

### Playable starter and visual guide

- Added [Glass](examples/first-loop.json), a one-bar example with a seven-note chord, an instrument setup, three separate tracker parts and a smooth pan curve. It creates an ordinary project under a name you choose.
- Added [a short agent example](examples/offer_sections.py) using only Python and the local CLI. Inspect the saved strips, build a layered arrangement, check the exact edit, run diagnostics and measure the mix. The default prints the result. The explicit `--propose` option offers it to the player's inbox without rewriting the song.
- Captured eight truecolor terminal screens for the [illustrated guide](docs/TOUR.md). Added reproduction and walkthrough checks. Verified agent retry, local comparison, acceptance, a player's note change, unchanged source pattern, readback and 24-bit WAV export.

### Build, installation and checks

- Added `./studio/package` to build a local Linux bundle with stripped binaries, documentation, examples, sources, vendored dependencies and licenses. It includes a SHA-256 manifest for the extracted files. System libraries and a Python interpreter for MCP stay external.
- Installed examples alongside the manual. Updated the guide for bundled commands, the silent clock and first-run steps. The three programs can run from an extracted folder without changing the original Ion installation.
- The release and portable builds passed all 43 CTest groups after the tracker gate work. A full sanitizer run through the scenes editor also passed all 43 groups. An independent schema validator and an external MCP client checked the operation schemas, the read and review workflow and the opt-in direct editing mode.

### Verify the bundle and exported audio

- Rebuilt the applications from an extracted source tree. Checked the manifest, used the installed example outside the repository and ran the walkthrough and an independent MCP client against the stripped binaries. The walkthrough drives a real terminal with a silent clock, reviews the suggested sections and verifies a saved player edit from the agent process.
- Checked the proposal renderer on a project and folder with spaces. Requested −14 LUFS with a −1 dBTP ceiling. The preview reported the peak constraint and delivered about −17.75 LUFS. All three bit depths produced the same reported levels.
- SoX warned about a compact floating-point header. Updated ordinary 32-bit float RIFF mixdowns, stems, prints and recordings on little-endian systems to include the [extended format and frame count](https://www.mmsp.ece.mcgill.ca/Documents/AudioFormats/WAVE/WAVE.html). Short takes finalize the header with the frames actually written. RF64 and integer output retain the existing writer. Added header checks for stems and punch recordings.
- Compared all 22 files before and after the header change. SoX read each ten-second file without a warning. The samples matched byte for byte. The private PipeWire test captured 119,040 frames into a saved tracker clip with zero input gaps. The virtual devices and in-memory MIDI tests leave physical controller timing, listening checks and microphone levels to the player's own setup.
- Compared the 32-bit mixdown with the installed libebur128 meter. The two integrated readings agreed within 0.001 LU on the test file. The meters remain engineering estimates.
- Both final release presets passed 43 of 43 CTest groups, including the updated header checks. The installed terminal and CLI completed another 200 handoffs, 822 calls and two launches in 600.7 seconds on the build preceding the header change.
- A sanitizer pass hit a launch error when a parallel rebuild was replacing `ion-song` during proposal review. The other 42 groups passed. After linking finished, the proposal test passed both on its own and in the six-group sanitizer rerun with mastering, takes, stems, print and punch. The final instrumented writer also passed 118 focused C++ cases with leak checks enabled. Avoid rebuilding in a test process's active binary directory.

### Choose Sampler and Drum Sampler by name · 25 December 2026

- Split the tracker shortcuts into **e Instrument** for one track and **i Setups** for several tracks. The [instrument list](docs/screens/instruments.svg) and empty **I** page spell out the six instrument names. **e s Enter** opens **Sampler** and **e d Enter** opens **Drum Sampler**. The active instrument has a dot in the list. **T** identifies both samplers by name alongside the track and MIDI channel.
- Put both sampler entries above the presets in **I h** (Sounds). Search for `sampler`, filter by engine or open a row directly. The 48 built-in synth sounds and personal patches still support preview and the synth-only filters. The sample editors and compact file browsers identify the selected track and instrument.
- Added **S Sampler**, **D Drum Sampler** and **e All instruments** to Studio Setups. They act on the highlighted track. **Esc** returns to the pending setup, and confirming a single instrument leaves the other tracks alone.
- Reopening the same instrument keeps its settings, samples and pad assignments. Replacing an occupied instrument with a different engine, or removing it through the instrument list, takes a second **Enter**. **Esc** cancels. The project format and the `sampler` and `drum` engine IDs used by agents are unchanged.
- Updated the [workflow guide](docs/WORKFLOW.md#open-a-sampler), [agent example](docs/AGENTS.md#choose-a-sampler), MCP tool descriptions, launcher instructions and in-app help. Added screen, keyboard, mouse and save/reopen tests, including a temporary WAV loaded through each editor.
- Fixed a compact-screen snapshot failure caused by the first few characters of a temporary sample directory. At widths below 80 columns the waveform title keeps the instrument, track number and sample name and omits the partial folder path.
- The local release and portable builds each passed all 44 CTest groups. Verified the agent example with project-relative files, then opened both editors in a real terminal using the silent clock. On a separate project with all eight tracks occupied, tested action search, same-instrument selection and cancelled removal without any changes to the saved file.
