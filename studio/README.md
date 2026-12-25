# Ion Studio

A keyboard-first tracker, live synthesizer and recorder for the Linux terminal. Studio lives alongside the original Ion. A player and an agent work on the **same project.json**. Changes made in the terminal are available to the CLI on save. The terminal notices a newer revision and lets the player decide when to reload it.

**[Take the illustrated tour](docs/TOUR.md)** to try a playable chord sketch and a working example of the agent handoff. It takes one local project and no account.

## Start here

From the Ion repository root, launch a named project.

```sh
./studio/run --project Workshop
```

For one track, press **e** in the tracker to [choose an instrument](docs/WORKFLOW.md#choose-and-play-an-instrument). Try **e s Enter** for **Sampler** or **e d Enter** for the 16-pad **Drum Sampler**. Press the keys in order. **I** reopens the editor and **Ctrl+B** finds samples.

For several tracks, press **i** to [browse setups](docs/WORKFLOW.md#start-with-a-set-of-instruments). **Space** tries one note. **c** tries a ninth chord, or a chord you already saved. **← →** compares six setups. **Enter** loads the selected tracks. **C** loads them and goes straight to Chords. **Ctrl+S** saves.

**Try your first progression** with **C w**. Press **1–7** to hear choices, **t** for richer chords and **Enter** to keep one. Repeat until you like the progression. Press **Esc**, **Space** to hear it, then **!** to start your first loop at row zero. For a song that already has material, **N** adds new patterns after the current section. The chord draft stays editable.

![Chords with color filters, seven suggestions and a keyboard showing what changes](docs/screens/choices.svg)

| I want to… | Start here |
| --- | --- |
| Navigate the tracker | [**F4** for the inspector and activity map](docs/WORKFLOW.md#tracker), **F3** to hear a row, **{ }** to jump between events, **'** to go from a hold to its attack |
| Use my controller | [Choose an input](#connect-a-controller), **T** for channels, **F9** in the tracker to record |
| Type or paste chord symbols | [**C :** for the chord sheet](docs/CHORDS.md#type-or-paste-a-chord-sheet), **Tab** to review, **Space** to listen, **Q** to split the voices |
| Turn a loop into sections | [**A f** for Scenes](docs/WORKFLOW.md#turn-a-loop-into-sections), **1–8** for layers, **o** to hear the result |
| Build a beat | [**S K** for kits](docs/WORKFLOW.md#play-a-drum-kit), then **S G** for the drum grid |
| Play my own samples | [**e s** for Sampler or **e d** for Drum Sampler](docs/WORKFLOW.md#open-a-sampler), then **Enter** |
| Work with an agent | [Shared project workflow](#pass-a-project-between-a-person-and-an-agent), **Ctrl+P** to review proposals |
| Draw or record changes | [**U** for automation](docs/WORKFLOW.md#program-automation-with-u) |
| Mix, master and export | [**M** mixer, **F** effects, **B** master and **E** export](docs/AUDIO.md) |

Press **C** to try chords, **S** for the tracker and **?** or **F1** for the current screen's keys. **Ctrl+K** finds screens and actions by name. Enter runs the selected command if marked ↵. Use an ordinary UTF-8 terminal. 112 columns by 32 rows is comfortable. The compact layout works at 80 × 24.

<details>
<summary>Screen shortcuts and feature tour</summary>

- For a [guided progression](docs/CHORDS.md#find-the-next-chord-by-ear), press **C w**. **1–7** tries seven possible changes. **← →** asks for a different feel. **t** cycles up to rich chords, **F9** puts the choices on the white keys, and **Enter** keeps one and suggests the next. **Esc** returns with your draft.
- To [try a synth sound](docs/WORKFLOW.md#find-a-sound-for-a-chord), select a track and press **I h**. Browse 48 factory patches. **Space** tries a note, **l** listens to your controller, **c** tries your draft chord, **o** returns to the original and **Enter** loads the selection. **s** saves your own sound.
- For [drums](docs/WORKFLOW.md#play-a-drum-kit), press **S K**. Try the four rows **zxcv**, **asdf**, **qwer**, **1234**. **← →** switches kits, **F6** loops your pattern, **o** compares the original and **Enter** loads it. Use **i** to swap one sound.
- To **find a chord by ear**, press **C** then **/**. Try **Tab** until **Rich** is selected, then **↑ / ↓** to listen. **g** lets your controller supply notes to keep. **k** includes notes outside the key. **Enter** brings a match back to the palette. Press **Enter** again to keep it in your draft.
- In **Chords**, press **1–7** to audition, **t** to extend a chord, or **f** to explore families. **u** builds the chord one tone at a time. **G** tries arpeggios or opens a grid for choosing how each voice plays. Press **J** to try a named chord such as `Dbmaj9(#11)/Ab`. **Enter** adds your selection. **F3** captures a take from your controller, with full voicings or white-key pads. **Space** previews the draft and **o** loops it. **Tab** edits individual slots. Use **n** to keep a version and **V** to compare versions by ear. **b** switches between hearing the instrument alone and hearing it with the arrangement at the tracker cursor. **N** writes into fresh patterns. The first audition or write on an empty strip without MIDI output sets up an eight-voice Plaits instrument. Use **[** and **]** to choose the strip.
- To [split a chord across instruments](docs/CHORDS.md#split-a-draft-across-instruments), press **C Q**. Try **2** for bass and upper voices, **3** for three parts or **5** to add a rising arpeggio. **Space** hears the parts, **s** isolates a track and **b** compares with the arrangement. On an empty arrangement, **!** fits the first loop to the draft. **Enter** writes editable notes.
- To smooth a progression, press **C v** for [voice leading](docs/CHORDS.md#shape-the-movement-between-chords). Press **g** to fit the draft. Compare **A** and **a** before and after, **+ / −** to move one voice, **Enter** to keep the result. **O** and **o** compare whole loops.
- To map your own [controller pads](docs/CHORDS.md#map-your-own-chord-pads), press **C y**. Choose a square and press **r** to assign the current chord. **l** learns its trigger, **F9** enables held keys and **F3** records a take. **Tab** also puts an existing draft or your favorites under the same keys.
- In **Tracker**, press **Enter** for note entry and **Esc** to return to commands. The two keyboard rows start on **z** and **q**. **F9** arms MIDI entry. **F5** plays from the start, **F6** from the cursor, **F7** loops the current pattern, **F8** stops, and **p** is panic in command mode.
- **Ctrl+W** counts in and records a MIDI overdub on the current pattern. **F8** stops and disarms this shortcut. **Ctrl+E** opens the [metronome and count-in settings](docs/WORKFLOW.md#count-in-and-follow-the-beat). **Ctrl+L** toggles the click throughout playback.
- **S P** opens [Print](docs/AUDIO.md#print-and-resample). Select a track, group, return or the master. **Space** previews. **c** places a song clip, **s** loads a sampler, **d** loads a drum pad and **f** saves only the file. Confirm with **Enter**.
- **S t** opens [Step text](docs/WORKFLOW.md#step-text). Type one line, or press **Ctrl+R** to read the current strip as editable text. **Enter** reviews, **Space** listens, **Enter** writes. Agents can read and write the same lines with `ion-song steps`.
- **S k** opens [Timing and Groove](docs/WORKFLOW.md#timing-and-groove). Press **2** to tighten a take or **7** to learn from another part. **Space** loops the result and **o** plays the original. Mark a block first with **b** to edit several tracks.
- **S → G** opens the [piano roll or drum grid](docs/WORKFLOW.md#piano-roll-and-drum-grid). **Enter** toggles a hit. On a kit, drag across the pad row to paint hits. On a melodic strip, drag right for note length. **h** folds the grid down to the scale or the keys in use. **t** toggles editable bars for velocity and other fields.
- Use **A f** to [build sections from one loop](docs/WORKFLOW.md#turn-a-loop-into-sections). Each row chooses which tracks to include. **1–8** switches layers, **+ −** sets repeats and **o** loops the whole run. **Enter** reviews the new patterns. **Enter** again keeps them.
- Use **A** to arrange sections and set the song's tempo and grid. Press **H** there for [Song View](docs/WORKFLOW.md#song-view). Drag along a track to select time, then loop, punch in or edit audio. Use **U** from a focused control for its automation. **n** searches all controls. Draw curves with the mouse or use **l** and **F9** to record a knob. **D** edits audio clips with waveform selection, loop, split, trim, and varispeed fit. Press **G** there to work with a single recording spanning multiple sections. **h** adjusts time and pitch independently. **R** records, with **Shift+P** for a punch across sections and **t** for loop takes. **M** mixes, **F** edits effects, **B** controls the bus and master, and **E** analyzes and exports.
- For [automation](docs/WORKFLOW.md#program-automation-with-u), focus any supported control and press **U**. Draw with the mouse, record its MIDI knob with **F9** or mark a range with **z** and open **d** to try a sweep, pulse, pump or random motion. **Space** and **o** compare the change with the original.
- From **M**, press **o** to [route tracks](docs/AUDIO.md#route-tracks-to-a-group) to four stereo groups. Mark several with **x**, choose a destination and press **Enter**. **g** jumps to that fader. **M**, **F** and **B** follow the selected strip.
- Use **R t** to [record several passes](docs/AUDIO.md#loop-recording-and-comping) of a range. Highlight a take and press **Space** to hear it. Choose rows with **z** and the arrows, keep with **Enter**, compare with **c** and place editable clips with **K**.
- In **M** or **B**, press **V** for [mix versions](docs/AUDIO.md#save-and-compare-mixes). **n** stores a balance. **Space** switches between live and saved settings. Left and Right blend toward the selected mix. **Enter** applies it or **Esc** leaves your current balance in place.
- Press **B j** to [compare a mix with a reference file](docs/AUDIO.md#compare-with-a-local-reference). Open the file with **o** or press **Shift+J** on a local sample in **Ctrl+B**. **Enter** measures, **Space** switches between the two level-matched excerpts and **Tab** compares 13 frequency bands.
- Press **z** in **M** or **B** for the [live spectrum and EQ](docs/AUDIO.md#listen-and-adjust-eq-with-the-spectrum). Drag a filter, pin a reference with **n** and switch between pre EQ, post EQ and output with **t**. In **E**, use **z** after analysis for the [frequency-band report](docs/AUDIO.md#compare-frequency-balance).
- **F** includes [dynamic EQ, three-band compression and transient shaping](docs/AUDIO.md#control-dynamics-by-frequency-and-attack). Press **h** for [presets and A/B](docs/AUDIO.md#find-an-effect-setting) or **n** to store settings. Use **t** to listen to the detector, individual bands or the difference. In **E**, use **d** after analysis to locate the strongest gain changes.
- **Ctrl+B** or **L → b** opens [Samples](docs/WORKFLOW.md#search-the-sample-library). Press **i** to scan a folder, **/** to search and **Space** to preview. Mark files with **m** for consecutive drum pads or load one as a sampler or clip. Agents can search the same index. Press **l** to [reconnect moved audio](docs/WORKFLOW.md#reconnect-moved-audio).
- In **B**, press **h** for loudness history and **a** to check mono, side or individual channels. In **E**, press **a** to analyze, **h** to [follow levels through the song](docs/AUDIO.md#follow-levels-through-the-song), **Tab** to see strip levels and **Enter** to jump to a measured peak. **b** renders a WAV with optional stems, loudness target or peak protection.
- Record [pitch bend, wheel and pressure](docs/WORKFLOW.md#capture-controller-expression) with the notes on your controller. Choose **Y** on the tracker for repeating curves, one continuous pass or notes only. **U** then **Y** opens those curves for editing. To play from the middle of a sustained chord, use **F6**. **A j** chooses which instruments restart held notes.
- **C → Z** [reads tracker notes back into Chords](docs/CHORDS.md#read-a-tracker-part-back-into-chords). Compare the original and recovered draft by ear. Keep a section as a new idea or bring it into the editor without changing a single tracker note.
- For MIDI files, **i** in Arrange imports and **i** in Export writes the selected range. Both include controller expression. **Y** on those two screens adds learned CC moves.
- **Ctrl+O** opens [MIDI Out](docs/WORKFLOW.md#send-midi-to-external-instruments). Use **Enter** to route a track, **d** to choose a device, **a** for chord previews and **o** for eight assignable CC controls per track. **u** opens the selected automation lane. **c** chooses clock and transport. Connections start closed.
- **F2** opens the [pattern pool](docs/WORKFLOW.md#compare-patterns-and-combine-tracks). **Tab** finds unused alternatives. **Space** plays a source, **c** plays the current section and **b** tries the proposed change there. Mark individual tracks with **1–8** and press **r** to bring just those parts into an independent copy of one repetition.
- If a track is silent or a chord drops notes, open [Project Doctor](docs/WORKFLOW.md#find-a-playback-problem) with **Ctrl+D**. **Enter** jumps to the issue. **F4** fits voices when the instrument allows it. Agents get the same checks through `ion-song doctor` or `ion_doctor`.
- **Ctrl+T** opens [Versions](docs/WORKFLOW.md#versions-and-checkpoints). **n** names a checkpoint of your current edits. Compare by ear with **Space**, **a** and **b**. Recover everything or just the song, chords or one pattern. Studio keeps the most recent 20 previous saves by default, subject to a storage limit.
- **Ctrl+S** saves, **Ctrl+Z** undoes and **Ctrl+Y** redoes. **Ctrl+G** reviews or merges external changes. **Ctrl+R** reloads a saved project when there are no unsaved edits. **W** saves a copy. Press **q** in command mode to quit.

</details>

[Chords and controller guide](docs/CHORDS.md) · [Editing and transport](docs/WORKFLOW.md) · [Sound and export](docs/AUDIO.md) · [Agent interface](docs/AGENTS.md) · [Build and verification](docs/TESTING.md) · [Change log](CHANGELOG.md)

## Pass a project between a person and an agent

Try the complete loop with the [starter edit](examples/first-loop.json) and [agent example](examples/offer_sections.py). These commands create a project called Glass with a single extended chord on three tracks, measure a four-section variation and offer it to the inbox. Open **Ctrl+P** in Studio to compare. Choose a fresh name throughout if Glass already exists.

```sh
./studio/run song new Glass studio/examples/first-loop.json
python3 studio/examples/offer_sections.py Glass --propose
./studio/run --project Glass
```

Press **Ctrl+N** to [mark a passage or leave a task](docs/WORKFLOW.md#mark-a-passage-or-leave-a-task). **a** adds a task, **g** sets an exact row range, **o** assigns an owner and **Ctrl+S** saves it. Press **B** in the cue list to see [a short handoff request and the commands for your agent](docs/AGENTS.md#pick-up-a-passage). An agent can read the range and reply in the same proposal as its edits. **l** loops the passage. **Enter** jumps there to keep working in the tracker.

For an agent with a local MCP client, [connect it to Studio](docs/MCP.md). Use the absolute path to `studio/run` as the command, with arguments `mcp --mode review --project Workshop`. This lets it start the project and send changes to your **Ctrl+P** inbox. You can also enable direct saves with `--mode edit`. The optional server needs Python 3.9 or later.

Give the agent [the quick start](AGENTS.md) or [the full CLI guide](docs/AGENTS.md). A new project can be created from a single edit transaction. For example, these commands prepare an empty arrangement with eight instruments and a tempo.

```sh
./studio/run song new SessionOne - <<'JSON'
{
  "song": { "bpm": 108 },
  "setup": "loft"
}
JSON
./studio/run song inspect SessionOne
./studio/run --project SessionOne
```

Start the next batch with the revision returned by `inspect`. Use `apply NAME EDIT.json --dry-run` before applying it. Use `timeline NAME --at ROW --edit EDIT.json` to inspect held keys, active clips and automation before committing an edit. Agents can query `capabilities`, `schema`, `harmony`, `catalog`, `params`, `song` and `show`. The CLI needs neither PipeWire nor an ALSA device for project edits, analysis or file rendering.

To **listen before accepting an edit**, leave the project open and have the agent use `propose`. Try this from another terminal in the repository.

```sh
printf '%s\n' '{"params":{"track1.fader":-9}}' |
  ./studio/run song propose SessionOne "Leave headroom" - --message "Compare the track level"
```

Open **Ctrl+P** in Studio. **d** shows the changed values, **Space** starts a comparison, and **a** and **b** switch versions. A blank arrangement will be silent. **Enter** accepts a compatible change into your open copy. **Ctrl+Z** undoes it, and **Ctrl+S** saves it. [See the inbox guide](docs/WORKFLOW.md#review-agent-proposals).

## Connect a controller

```sh
./studio/run --list-midi
./studio/run --project Workshop --midi OXI
./studio/run --project Workshop --silent --no-midi
```

Match by a substring of your ALSA input name. **F10** or `--sync` enables external transport follow. Local play or chord preview returns to internal time. The last command is for editing offline. The audio input stream opens only when you arm a recording with **PipeWire input** selected. Input monitoring is off.

## Files and migration

Studio uses `~/ion-studio/projects/NAME/project.json` with adjacent media, recordings and recovery files. Settings and library data have their own `ion-studio` directories under XDG config and data. Set `ION_STUDIO_HOME` in both processes for a self-contained workspace. Studio does not change the original Ion installation or automatically migrate its library.

Import a previous Ion project under a new name. Change the source path to match your folder.

```sh
./studio/run song import NewCopy "/path/to/source/project.json" --collect
./studio/run song validate NewCopy
./studio/run --project NewCopy
```

The importer reads the existing project and copies referenced media when requested. Review warnings about missing files. To return to an earlier application version, keep its original files. Studio saves format 11.

## Build

The launcher builds missing binaries. Studio needs CMake 3.25+, Ninja, a C++20 compiler, pkg-config and the PipeWire and ALSA development headers. Other dependencies come from the original repository's vendored code listed in `../third_party/README.md`. Keep `studio/` and `third_party/` as siblings. Independent stretch and pitch use the optional `librubberband.so.2` runtime (`librubberband2` on Debian 13). Other clip features work without it.

```sh
cd studio
cmake --preset release
cmake --build --preset release
ctest --preset release
```

For older x86-64 CPUs use `ION_STUDIO_PRESET=portable ./run`. To force rebuilding from source use `ION_STUDIO_REBUILD=1 ./run`. Optional installation with `cmake --install build --prefix "$HOME/.local"` installs the terminal as `ion-studio`, the CLI as `ion-song` and the agent server as `ion-mcp`. Keep them together for export and agent tools.

For a movable bundle, run `./studio/package` from the repository root. It builds the portable CPU preset and writes `studio/build-portable/ion-studio-linux-x86_64.tar.gz` on x86-64 Linux. The archive contains stripped executables, the guide, examples, source, vendored dependencies, licenses and checksums. It still needs compatible Linux system libraries. See [bundling and verification](docs/TESTING.md#build-a-local-bundle).

Studio retains Ion's [GPLv3 license](LICENSE). The vendored components retain their respective licenses.
