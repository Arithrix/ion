# Editing and transport

## Find your way around

Start with `./run --project Workshop` from the repository, or `ion --project Workshop` once installed. To work without a sound service or MIDI device add `--silent --no-midi`. A new project has one empty pattern and eight tracks. Add as many more as you like, up to 256, with **a** on the Tracks page.

The top line has five workspaces, **Song**, **Edit**, **Sound**, **Mix** and **Browse**, and the pages of the open one. Click a name, or use its capital letter below. **Ctrl+K** finds any page, track or command: type a few words and press Enter.

**Letters are a piano on the tracker and the instrument page.** The rows of keys play the selected track as two octaves, in the layout trackers use: **z s x d c** from C, **q 2 w 3 e** an octave up. With Edit on (**Enter**) they also write, at the cursor or, while the song plays, where it is. On these two pages:

- A shortcut on a piano letter needs **Alt**: where this guide says **e** opens the instrument list, press **Alt** with it. Or press **`** and then the letter. Capital letters, Ctrl and function keys work as they are.
- **`` ` `` twice** turns the letters back into shortcuts on that page, and back again. Settings (**,**) has it for good.
- **[** and **]** change the octave. On the instrument page **\\** changes how hard the keys play.
- On X11 a note lasts as long as you hold its key. Elsewhere the terminal doesn't say when a key goes up, so notes have a set length, shown at the bottom.
- Pages that aren't for playing keep their letters as shortcuts.

**1–8** pick a track among the eight around the selected one; arrows go past them. On the tracker and instrument pages 2, 3, 5, 6 and 7 are black keys, so use the arrows there, **Alt** with the number, or click. Long lists scroll.

Press **?** or **F1** to look up keys. Tab switches between the current screen, pages, shared commands and input reference. Rows marked ↵ run from there. Press **F8** at any time to stop.

The top bar is clickable. Click a value to focus it, use the wheel or a horizontal drag to change it. The small hint buttons along the bottom show the keys for the current pane. **^** means Ctrl. In a prompt, **Ctrl+U** clears the field, **Tab** completes file paths, **Enter** accepts and **Esc** cancels.

| Key | Workspace |
| --- | --- |
| S | Tracker, note entry, blocks and MIDI capture |
| A | Order, patterns, tempo, grid, meter and MIDI import |
| C | Chords, auditions, draft versions and controller pads |
| U | Automation of the focused control |
| D | Audio clips |
| T · I · O | Tracks, instrument editing and modulation |
| Ctrl+O | Send tracks, automation and clock to an external instrument |
| Ctrl+N | Cues, range loops and notes for an agent. **B** shows a handoff request |
| M · F · B | Mixer, effects and bus processing |
| R · E | Recording and export |
| L | Project and sound library |
| Ctrl+B · L then b | Search, audition and load indexed samples |
| , · ~ | Settings and MIDI monitor |

## Start with a set of instruments

On the tracker press lowercase **i**. The setup browser offers Loft, Tape, Prism, Pulse, Pixel and Organ. The same eight roles appear in each one. Track 1 is Keys, 2 Bass, 3 Drums, 4 Pad, 5 Lead, 6 Pluck, 7 Bells and 8 Texture. You can select just the roles you need.

To put one instrument on the highlighted track, use the **Track only** buttons below the list. **Shift+S** selects Sampler, **Shift+D** selects Drum Sampler and **e** opens all instruments. **Esc** returns to the pending setup. **Enter** opens the selected instrument on that track and leaves the other tracks alone.

1. Use **← →** to change setups and **↑ ↓** or **1–8** to choose a track. **Space** hears a test note or drum hit. **c** tries a chord from your draft. If your draft is empty it tries a ninth in the current key. **[ ]** cycle chords or drum pieces. These previews do not enter notes or change your draft.
2. Press **l** to try the sound from your controller on the displayed input channel. Move to another setup to hear it on the same channel. **o** ends the preview. **F8** stops playback too.
3. **, .** takes just this role from another setup. A diamond marks the pinned sound. It stays while you browse the other setups. **0** unpins it. Click or double-click the lists to select or audition.
4. A filled circle marks a track that will load. **x** toggles one track. **s** selects only the highlighted track and **a** selects all free tracks. **b** switches between starting levels, pan and sends or your current mix. Even with balance on, only controls still at the default value can change.
5. **Enter** loads the selection and returns to the tracker. **C** loads it and opens Chords. **Esc** cancels. **Ctrl+Z** undoes the setup as one step. After loading you can adjust each sound in **I** or change the whole drum kit with **S K**.

Studio skips channels that already have an instrument, an audio clip in any pattern or on the song timeline, or an active hardware MIDI output. You can add an instrument to a strip containing tracker notes. Existing names, MIDI input channels, effects and routing stay. A setup does not add music or change the tempo, scale or structure. An agent can [use the same setup](AGENTS.md#start-with-a-set-of-instruments).

## Choose and play an instrument

Select a strip on the tracker, leave note entry with **Esc** if necessary and press lowercase **e**. Choose a name with **↑ ↓** or its letter, then press **Enter**. A dot marks the current instrument. You can also press **Ctrl+K**, type `sampler` and run **Choose an instrument** from the tracker. Selecting it again reopens the editor and keeps its settings. Replacing an instrument or clearing a track requires a second **Enter**. **Esc** cancels and **Ctrl+Z** undoes a change.

![Tracker instrument list with the chromatic Sampler highlighted below Drum Sampler](screens/instruments.svg)

Press **T** for the tracks. Up and Down or **1–8** selects one. **a** adds a track, **d** copies it with everything on it, **Del** removes it, **Shift+↑ ↓** moves it. **f** freezes a heavy track: ion plays a recording of its instrument until you change something about it. **e** opens the instrument list. Enter opens the instrument if one is loaded. **Tab** moves between the list and details. Set the strip's **input channel** to match the controller. You can also layer instruments by using the same input on more than one track. **Ctrl+O** sets up separate MIDI output routing.

### Open a sampler

| From tracker command mode | What opens |
| --- | --- |
| **e**, **s**, **Enter** | **Sampler** plays one file at different pitches. Pick a file with the arrows and **Enter**. Set the root key, loop points and envelope. **o** reopens the file browser. |
| **e**, **d**, **Enter** | **Drum Sampler** maps files to 16 pads. **Tab** cycles the browser, pads and pad controls. Choose a pad, return to the browser and press **Enter** on a file. **K** opens the [kit browser](#play-a-drum-kit). |

**I** opens the current instrument. **I h** lists both samplers in Sounds. Press **0** to clear any filters and **Home** to see them at the top of the list. To search, press **/** and type `sampler`. **Enter** ends the search. Choose the row and press **Enter** again. Both entries open editors for your own samples. The synth family, starred and chord-fit filters apply to presets. The compact tracker labels are **SMPL** and **DRUM**.

Use [**Ctrl+B**](#search-the-sample-library) to scan a folder, hear the files and load several drum pads at once. **Ctrl+S** saves the assignments in the project.

### Find a sound for a chord

From any track, including an empty one, press **I h**. Sounds lists both sampler editors, 72 built-in synth presets and your saved Studio sounds. Pick a row with **↑ ↓**, or scroll and double-click. For synth presets the right side shows the sound ID an agent can use, the engine, the voice count and a sketch of the amp envelope. The sketch compresses long times. FM operator envelopes, the low-pass gate and other parts of the synth can also shape a note.

1. Use **Tab** to browse families, **← →** to filter by engine and **/** for words such as `warm` or `soft keys`. Press **0** to clear filters. **v** only shows sounds that can play the largest stack in the current chord draft. This is conservative when a slot is arpeggiated.
2. Press **Space** to try the sound. With transport stopped you hear a short local test key. During playback you hear the selected synth in place of the track instrument. **l** listens to the controller without striking a test key. **F5 / F6 / F7** try the sound in the song, from the cursor or in a pattern loop.
3. Try the actual pitches of your draft with **c**. **< >** choose another chord. This audition plays the stack together, so a rhythm or strum cannot hide a missing voice. **z** plays a single key. **[ ]** move by octaves, **− +** by semitones and **y** changes the test velocity. These local test keys never go out over MIDI.
4. While listening, **↑ ↓** auditions the next sound automatically. **a** switches to manual previews. **o** returns to the original instrument. **F8** ends the audition and transport. **Esc** closes the browser without loading.
5. **Enter** loads the highlighted instrument as one undoable edit. If this would change the engine on an occupied track, the first Enter shows a warning. The second confirms. **Ctrl+Z** restores the former instrument. **Ctrl+S** saves the project.

The audition runs through the strip, its inserts, sends and bus. The original synth keeps receiving its own automation, mappings and modulation while you listen. Those controls can change what you hear after you load a patch of the same type. Switching engine types clears instrument-bound mappings and modulation targets and bypasses incompatible lanes. It also replaces any sample assignments on that strip. The channel, mixer, effects, clips and tracker notes stay intact.

Use **\*** to star a sound, **f** to filter to stars, and **u** for your own sounds. To keep a variation, load it, adjust its instrument controls and return to **I h**. **s** saves the track's actual synth under a new name. It stops any temporary audition first. These sounds include synth parameters, an FM voice or a Plaits patch list where applicable. They exclude mixer, FX, CC assignments and modulation routes. Saved projects keep the actual settings and can play without the preset file.

### Play a drum kit

On the desired strip press **S K** or **I K**. Choose between Arc, Sub, Dust, Wire, Room and Glass with **← →**. The 96 one-shots are synthesized in Studio. They travel with the software and need no sample folder. Click or play the squares on the right. Studio remembers the last pad for that track. The selected square shows its actual MIDI trigger and the sound ID an agent can use.

| Keys | Pads | Factory MIDI notes | Pieces |
| --- | --- | --- | --- |
| **1 2 3 4** | 13–16 | 48–51 | Bell, crash, shaker, ride |
| **q w e r** | 9–12 | 44–47 | Pedal hat, high tom, open hat, block |
| **a s d f** | 5–8 | 40–43 | Snap, low tom, closed hat, mid tom |
| **z x c v** | 1–4 | 36–39 | Kick, rim, snare, clap |

1. Press **Space** to hear the selected pad. Change velocity with **− +**. **↑ ↓** move through the pieces. A hat cuts off a previous hat in the factory choke group. The pad keys trigger only the temporary instrument.
2. Press **b** to try your controller through the strip. **F6** plays or stops a pattern loop. With external sync, start from the clock source. **o** returns to the original instrument while the pattern keeps playing. Use **b** to listen to the kit again. **F8** stops. The strip's mute, effects and routing still apply.
3. **m** or **Tab** cycles four ways to load. **Full kit** replaces pad sounds and settings while keeping the MIDI trigger map on an existing drum track. **t** optionally resets those keys to 36–51. **Sounds** switches all samples and keeps existing pad controls. **Fill empty** sets up only vacant pads. **i** goes directly to **One pad**, where **, .** choose the destination. Play any of the 96 pieces to try it on that pad, including its current tuning, trim and choke group.
4. **Enter** loads the choice. If Studio asks to replace an occupied instrument or pad, press **Enter** again. **Esc** dismisses the question, then leaves without applying. **Ctrl+Z** restores the previous instrument after a load. Use **S G** to program the drum grid, or **S t** for a line of hits.

A newly created drum track starts with the factory key map. If you've mapped two pads to the same key they play together. The original sample may still be loading on an unchanged pad when listening starts. Press **b** to refresh its sound and apply recent knob movements to the preview. Built-in and custom audio can share one kit. See [the agent controls](AGENTS.md#load-a-drum-kit) for IDs.

### Edit a synth and use the controller

**I** opens the selected instrument. **Tab** moves between panes, arrows choose and change controls, and Shift makes larger steps. With a control selected, **l** learns a knob or slider and **U** opens its automation. Use **?** for controls specific to each instrument. **p** silences stuck keys and effect tails.

- **Plaits** has 24 models. The meanings of Harmonics, Timbre and Morph change with the model. Try **o** and **a** for the original Plaits preset format and **f** for a custom FM voice list. Studio's sound library on **h** works across four synth types.
- **FM** uses a six-operator voice with brightness, feedback, detuning and velocity macros. The FM list changes the actual patch as you move. Try a factory FM sound first if the local library is empty. Use **L i** to import your own supported banks.
- **Acid** slides between overlapping keys. Harder notes cross the accent threshold. **Chip** has pulse, saw, triangle, sine and noise sources, bit depth and a filter. **Level** on each synth sets the source gain before strip processing.
- **Drum Sampler** has 16 pads. **Sampler** plays one mapped zone. **Ctrl+B** opens the sample browser. Use **L** for projects, the FM collection and stored drum kits. **Tab** changes the active pane and Enter opens the selection. In Projects, **n** starts a new project and **W** saves a separate copy.

A sustain pedal uses CC64. Chip, Plaits and Acid now defer releases until the pedal comes up. Re-pressing a key under the pedal keeps that new key held when you lift the pedal. FM and Sampler have their own pedal support. A one-shot or naturally decaying instrument can still fade away. When Chords owns the pedal for pads, sustain belongs to the pad voices.

### Modulate a control

On a continuous track control, **v** is a shortcut to a modulation route. **O** opens the two LFOs, two envelopes and eight routes on the current strip. **Tab** changes pane. Select a route and press Enter to search for a target. Use **[ ]** to choose its source, such as the wheel or pressure, then **← →** for positive or negative depth. **l** maps that depth to a knob. **x** clears the target. Modulation acts on the current automated value. For a movement you want to edit row by row use [automation](#program-automation-with-u).

## Find a playback problem

Press **Ctrl+D** to check your current work, including edits you have yet to save. Select a finding with the arrows and press **Enter** or double-click to open its source. For example, a missing clip opens in the clip editor, a bad automation point opens on its lane, and an excluded group opens in the mixer. You can be on the right track and still have a group mute between it and the master.

| Key | Action |
| --- | --- |
| Tab / Shift+Tab | Cycle all findings, warnings and errors together, or errors alone |
| 1–8 · 0 | Narrow the scan to one track or see all tracks |
| / · Enter | Search words in the finding, location, target or filename and keep the filter |
| ↑ ↓ · PgUp PgDn | Move through the filtered list |
| ← → | Scroll details that wrap across several lines |
| Ctrl+D | Check again after a controller change. A pending media load refreshes on completion. |
| Esc | Clear the search or return to the previous screen |

**Errors** include unavailable media, unknown controls and out-of-range values. **Warnings** include transposition outside MIDI range, empty sources, missing instruments and more held keys than available voices. **Notes** include intentional choices like solos, external files, disabled automation or a pattern left out of the arrangement. Counts group similar events. A track's activity number on wider terminals counts attacks and playable clip regions before mutes and instrument settings.

On a voice warning, **F4** raises the limit and switches out of mono when needed. The repair keeps the original notes, gate lengths and voicing. **Ctrl+Z** reverses it. If voice count or mono is automated, or the shape exceeds the instrument's maximum, inspect the gates, automation and instrument instead.

The scan uses nominal arrangement time. It checks mutes, solos and routes at each attack or clip start. A later change to an already sounding note, release tails, controller overrides and audible output levels need a separate listening check. Use **E a** to measure the export. For the same scan in a script see [Project checks](AGENTS.md#project-checks).

## Save, reopen and recover

**Ctrl+S** saves in place. The **W** prompt makes a project under a new name, including project-local samples, recordings and sidecars. It keeps absolute paths to external audio. Collect that audio first with `ion-song collect NAME` if the copy needs to travel. A new copy starts its own history and proposal inbox. **Ctrl+Z** steps back and **Ctrl+Y** redoes an edit, including many actions that change the entire document. Use **Ctrl+T** to get back to an earlier save after closing the program.

Press **L** to open the library. It starts in the project list. **↑ / ↓** selects, **Enter** opens and **n** starts an empty sketch. With unsaved edits, press the same key again to keep a recovery copy and change projects. **Esc** cancels. The library opens a newer autosave as unsaved work. **Tab** switches between the contents and the list of sections. The other sections cover FM patches and drum kits.

**q** in command mode opens the exit choices when the document has unsaved changes. **w** saves and quits. A second **q** keeps an autosave for next time. A failed autosave leaves your session open. You can retry with **q**, use **W** for a copy or press **Esc** to stay. Force quit with **Q** only if you can afford to lose the remaining edits.

The default periodic autosave interval is two minutes. Change it under **,** in Settings. Zero disables the periodic timer. An orderly exit still checks for unsaved work. The next launch offers **r** to recover, **d** to discard or **Esc** to decide later. A changed recovery file prevents the old prompt from discarding or silently loading the replacement. After recovery, check the project, then press **Ctrl+S**.

When an agent changes the saved file while you're working, **Ctrl+G** compares the new file with your edits. **Enter** accepts a compatible merge. **Ctrl+R** reloads directly if your working copy is clean. If your edits overlap, use **W** to keep the current version as a separate project. On an autosave conflict, Studio preserves a separate `project.conflict-….json` in the project folder. Load the latest project and open **Ctrl+T** to review it.

## Versions and checkpoints

Use **Ctrl+T** to check a previous arrangement or rescue one part of it. Try **n**, type a name, then press **Enter** before letting an agent work on a wide edit. The checkpoint includes the current working copy, even edits you have yet to save. **Ctrl+S** is still how you hand those edits to an agent.

| Key | Action |
| --- | --- |
| **← / →** | Select a version. **Home** and **End** jump to the newest and oldest. Wide terminals have a clickable list. |
| **Tab** | Cycle through all versions, named checkpoints, previous saves and local recovery conflicts. Shift+Tab goes back. |
| **n** / **p** | Name your working copy or keep the selected version as a named checkpoint. |
| **1** | Restore the project, including instruments, processing and controller assignments. |
| **2** | Restore the song, including its grid, arrangement, patterns, track and group names, automation and harmony. Keep the current devices, mixer and controls. |
| **3** | Restore only the Chords workspace, including key, scale, current draft, saved ideas and favorites. The tracker stays as it is. |
| **4** | Recall the pattern at the cursor by ID. **j / k** switch among patterns in the selected version. |
| **d**, **↑ / ↓** | Toggle details and scroll the changes. Page Up and Page Down scroll further. |
| **Space**, **a / b** | Hear the selected result against your working copy with the [comparison controls](#compare-by-ear). Chord-only review starts in draft listening mode. |
| **Enter** | Restore the selected scope to the working copy as one undoable edit. **Ctrl+S** saves the result. |
| **r** / **Ctrl+T** | Reload the list and recheck the project. **Esc** closes the browser. |

An earlier pattern appears in every section that uses its ID. A change in row count also shifts song automation to follow those sections. Points in removed rows are dropped. If the pattern no longer exists, it returns as an unlinked pattern you can add on **A**. Restoring only song data can bring back lanes that once targeted a different processor. Studio disables those lanes and keeps the points for inspection on **U**.

Each version is an ordinary project document in `versions/`. Recordings and samples stay shared. A checkpoint cannot recreate a removed audio file. Automatic history retains up to 20 previous saves by default, within a 256 MiB budget. The newest previous save stays even when it alone exceeds the budget. Adjust **save history** from 0 to 100 in Settings. Zero stops automatic archiving and leaves existing files in place. Named checkpoints are exempt from rotation. Move their files to a backup folder if needed. Save a full copy with its media for an independent backup.

If a project file becomes unreadable, [fork a version into a new project](AGENTS.md#compare-and-restore-versions). This recovery path works with a missing or damaged `project.json`.

## Mark a passage or leave a task

Press **Ctrl+N**. While listening, **m** drops a numbered marker, **n** lets you name one and **a** starts a task for the current strip. The position is captured when you press the key. When stopped, Studio uses the editor cursor. **i** adds a project-wide task to the inbox. Press **Ctrl+S** to share your changes through the project file.

Select a cue with **↑ / ↓**. **Tab** cycles All, Open, Markers, Done and Inbox. **t** filters to the current strip plus mix-wide cues. **/** searches titles, details, replies and people. **c** clears filters and **f** selects a nearby cue. Use **j / k** to scroll a long thread. **?** shows all keys.

| Key | Action |
|---|---|
| **r · e · o** | Rename the cue, edit details or assign an owner. **Ctrl+U** clears an input |
| **y** | Reply as Player. A thread holds up to 16 replies |
| **d · b** | Mark done or reopen, or switch between task and marker |
| **0 · 1–8** | Assign the mix or one strip |
| **[ · ]** | Pin the start here, or include this row as the last of the range |
| **g** | Enter an absolute row for a point, or two rows for a range. `72 88` covers rows 72 through 87 |
| **u** | Unpin to the inbox, keeping the conversation |
| **Space · l** | Play once or loop. A point plays to the end of its repetition. **F8** stops |
| **Enter · A · U · D** | Jump to the tracker, arrangement, automation or audio at the cue. Follow turns off to keep the cursor in place. A running loop continues |
| **x** twice | Remove the cue and replies. **Ctrl+Z** undoes the change |

Outside the panel, **F11 / F12** or **Ctrl+Left / Right** visit the previous or next placed cue. During internal playback this jumps the transport and leaves a running loop. If recording or following another clock, only the cursor moves. A diamond by a section on Arrange means it has a cue. The tracker shows the start of each marker or task in the row margin.

Press **B** in the cue list. The Agent Handoff page shows the selected task and a short request, a local command for use from the repository and the call for a connected MCP client. It works from the current row when there is no selected cue. **Ctrl+S** saves any pending changes to the project. The page sends nothing. Give your agent the request or the command. The [brief](AGENTS.md#pick-up-a-passage) includes the saved thread and a way to edit one repeat independently. **Esc** returns to the list. Close Cues before opening **Ctrl+P**.

With **k** on in Arrange, the first row of a cue follows its section and repetition. Its length stays the same up to the end of the arrangement. Deleting its anchor moves the item into the inbox, including all replies. Copying a section keeps a single conversation on the original. With **k** off, cues remain at their absolute rows. Shortening past a fixed cue requires moving or unpinning it first.

For an agent handoff, **a** starts a task, **o** assigns it and **e** adds detail. Save, then ask the agent to read [the open tasks](AGENTS.md#project-cues-and-replies). The agent can reply in the same proposal as a mix or arrangement change. Review that proposal with **Ctrl+P**. Owner and author names are project labels. Nothing here sends a message or starts an agent.

## Review agent proposals

An agent can use [`ion-song propose`](AGENTS.md#submit-a-proposal-for-the-player) to send a choice to the project inbox while you keep working. A pending count appears near the bottom. The proposal has its own file in the project folder. Opening it leaves the saved version alone.

1. Press **Ctrl+P** or click the inbox count. In a wide window, click a title in the list. **← / →** or the chevrons choose between proposals at any size. **Ctrl+P** or **r** refreshes. Finish any audio recording or chord take first.
2. Check the title, message, date in UTC, base revision and change list. **d** toggles individual fields and tracker cells, up to 2,048 changes. A cell shows strip, zero-based row, pitches, velocity, gate, optional delay, probability and retriggers. Use **↑ / ↓**, **Page Up / Down**, **Home / End** or the mouse wheel to scroll.
3. Use the listening controls below. In a clean merge the new version includes your compatible edits. When a change would overwrite one of yours, the conflict appears first. The two choices are then the proposal's original base and its proposed result. Accept is unavailable while conflicts remain. You can keep editing, use **W** after leaving the panel to make an independent copy, or ask for a revision.
4. **Enter** applies a ready proposal to the open document as a single edit. Studio rechecks your document, recovery file, saved version and proposal. **Ctrl+Z** undoes the acceptance. **Ctrl+S** saves the combined project. If you see a message about a change on disk, close the inbox and check **Ctrl+G** first.
5. **Esc** leaves the proposal for later. **x** archives it without applying. **Tab** switches between inbox and archive. **x** in the archive restores the selected proposal. Accepted proposals move to the archive and stay available even after undo. If a change is already present, Studio tells you.

### Compare by ear

These controls also work in **Ctrl+G** on a compatible direct edit to the saved file.

| Keys | Listening controls |
| --- | --- |
| **Space** | Prepare a loop and hear the proposed version. Press again to cancel or stop listening. **F8** also stops the underlying transport. |
| **a** / **b** | Hear the current version or the proposal. During listening, switch at the same elapsed time with a short fade. **0** restarts the loop. |
| **m** | Match levels by turning down the louder version when both excerpts have an integrated loudness reading. The displayed LUFS reading is before this adjustment. |
| **t** | Toggle between the arrangement and the working chord draft. A draft-only proposal opens in draft mode. |
| **[** / **]** | Choose a strip for the draft. An empty strip uses a temporary eight-voice Plaits instrument. The instrument and draft in your project stay untouched. |
| **f** | Return to row zero or the tracker cursor. A draft starts at zero. |
| **−** / **+** | Halve or double the excerpt length from 1 to 16 bars. **,** and **.** move by that length on the current project grid. |

Studio prepares the two versions in separate renderer processes. The excerpts pass through each version's instruments, effects and master chain. Each starts fresh at the selected row, stays within 30 seconds and ends on a whole row. When lengths differ, the shorter version plays silence until both loop together. Stop the loop to hear any live transport again. Comparisons play through the output monitor and stay outside recordings, meters and exports. Closing the panel releases the buffers. No comparison WAV is created.

## Transport

**F5** plays from the start. **F6** starts at the cursor. **F7** starts at that row and loops its current pattern occurrence. **F8** stops the sequencer. **p** in command mode is panic. This also releases held keys and clears effect tails. Use **Space** to start or stop from the cursor on editing pages. In Chords, instrument editors and browsers, Space auditions the selected material.

If you start in the middle of a held chord, Studio can replay the keys still down at the cursor. In **A** press **j** to choose note chase. **Pitched** (default) includes synths and the sampler. **All** includes drum pads. **Off** starts with new attacks only. This setting follows the project through loop restarts, MIDI Continue, comparison playback, ranged audio bounces and ranged MIDI exports.

Chased notes start with the original velocity and finish at their original release. An OFF or retrigger exactly at the start prevents a duplicate. Envelopes and instrument samples start fresh. For an exact slice including prior effects and release tails, export from the beginning and trim the audio. Timeline audio clips already seek to their matching source position in every mode.

The position display counts bars and beats from one and rows within a beat from zero. Pattern rows and absolute rows start at zero. A beat is one quarter note. Changing beats per bar changes grouping. Changing rows per beat changes the duration of existing rows. Swing lengthens the first row of a pair by the same amount it shortens the second. An odd final row is straight.

Use **F10** to follow MIDI Start, Continue, Stop, Song Position and clock, or launch with `--sync`. Start playback on the controller. The whole arrangement repeats. The last pulse has to arrive before a pulse-aligned event plays. Clock loss stops playback. Send a fresh Start or Continue after restoring clock. Starting local playback or a timed chord preview switches back to the internal transport. The Held chord pads work while following external clock.

Under external clock, a **Once** or **Loop** clip reads at its selected pitch. Its start and crop follow the controller. An audio clip in **Fit** varies playback speed to follow changes in the incoming tempo. A short clock history smooths jitter and keeps cuts aligned through live edits. Leave the controller sending clock while stopped if possible. Otherwise Studio initially estimates the speed from the local tempo until enough pulses arrive. A sudden change is audible in Fit. End fades and the starting point for a reversed Once clip use estimates of upcoming boundaries.

## Count in and follow the beat

For a quick MIDI take, choose a pattern and strip in **S**. Check the input channel on **T** and adjust quantization with **Q**. **Ctrl+W** arms the existing MIDI capture settings and counts a bar before looping from the top of that pattern. Start playing as the counter ends. **Ctrl+W** again or **F8** stops and disarms. Ordinary **F9** remains available for step entry and other playback ranges. If following an external MIDI clock, use **F9** and send Start instead.

**Ctrl+E** opens Metronome. Settings stay on this computer. Use **↑ ↓** to select a field and **← →** to edit. Press **Space** to check a regular beat or **t** for the bar accent. **Esc** closes and stores your settings.

| Control | What it does |
| --- | --- |
| Click | Choose Visual only, Count only, While recording or All playback. Recording includes an armed MIDI or automation pass and tracker playback during an audio take. **Ctrl+L** toggles All playback and the previous setting. |
| Count-in | **0–4** sets the number of bars. Zero disables the automatic lead. **Ctrl+W** always gives at least one bar. |
| Count before | **a** switches between armed starts and all internal starts. A count precedes any rehearsal loops or lead rows in loop and punch recording. The transport stays on the first row until the countdown ends. A free audio take still starts immediately. |
| Beat level | **+ −** set the regular beat from −60 to −6 dBFS. Shift+Left or Shift+Right on a level field moves 6 dB. |
| Bar accent | Add up to 12 dB on the first beat, capped at −3 dBFS. |
| Beat split | **s** cycles one, two, three or four clicks per beat. The extra clicks are 6 dB quieter. |
| Sound | **f** chooses a local WAV, AIFF or FLAC. Studio finds the first attack in the first second of the stronger channel, takes up to 120 ms and levels it. **d** restores the built-in mechanical click. |

The guide uses the destination's tempo and beat position. Starting halfway through a beat leaves the count in phase with the next beat. Internal counts hold back song events, outgoing transport clock, note recording and automation writing. Live input can still sound. External clock follow starts immediately. Preview playback and mixdown skip the guide. You hear it only after the recorder and master meters, so it follows monitor Dim and disappears in Side mode. Use headphones to avoid acoustic bleed into a microphone.

## Send MIDI to external instruments

**Ctrl+O** opens MIDI Out. Studio saves the routing in each song. The live ALSA connection starts closed unless you ask for one on the command line. Use **--silent** to run the sequencer with the audio device disconnected. **--no-midi** disables the input and output devices but still lets you edit their settings.

1. Choose a track with **1–8**. **Enter** in the Out column assigns the track's input channel if available, or the first free output channel. **n** enters an exact channel. Zero disconnects it. Use a different output channel for each track. Leave the local strip empty to drive hardware alone, or keep an internal synth for a layer.
2. Press **d** to select a writable ALSA port, **r** to rescan and **Enter** to connect. Alternatively press **e** for a virtual source called **ion out** that you can patch to several devices. Check the subscriber count. **e** closes the port and releases notes. If a device disappears, close the output, reconnect and select it again. A virtual port may have zero subscribers.
3. Use **F5**, **F6** or **F7** for playback. **F8** stops. **p** is panic. Output follows track and group mutes and solos. Enabling a destination mid-note waits for the next attack. Starting inside a held note respects **A j**. Changing pitch or channel releases keys on their previous destination.
4. Use **Tab** or **Shift+Tab** to move between fields, **← →** to adjust, **n** for a number, **Del** to reset. **Ctrl+S**, **Ctrl+Z** and **Ctrl+Y** save, undo and redo song routing. Device connections stay local to the running application.

| Field | Effect |
| --- | --- |
| In | Controller input channel from **T** |
| Out | MIDI channel 1–16 on the single source port, or off |
| Pitch | Transpose after section transpose by up to 48 semitones. Out-of-range notes are skipped. |
| Prog | Send program 1–128 at playback start. Zero leaves the device's current program alone. |
| Thru | Forward live keys and sustain from the input. Enable this only when your controller is not already driving the destination. |
| Expr | Send pitch bend, mod wheel and channel pressure from saved controls or lanes, plus controller expression with Thru |
| **a** Hear | Include auditions, chord pads and preview transport. Use Thru for ordinary controller notes. |
| **c** Clock | Off, Pulse for clock only, or Run for clock plus Start/Stop and song position with Continue |
| **[ ]** · **{ }** | Delay MIDI output 0–200 ms in 1 or 10 ms increments to line it up with local playback |

Clock sends 24 pulses per quarter note during internal playback. It follows tempo changes and remains continuous around loops. Preview playback and external clock following do not transmit clock. A start away from the beginning can communicate a position in whole sixteenths, rounded down. Positions past the 14-bit range send Start. To align another sequencer precisely, start on a shared sixteenth or bar boundary. The output worker uses the local audio clock. Device buffers, cable bandwidth and scheduling on the receiving machine can still affect timing. Avoid routing an output back into its own input.

### Automate hardware controls

In **Ctrl+O**, press **o** for the track's eight output knobs. Select a slot with **↑ ↓**. Enter a controller number with **Enter**, switch to Value with **Tab** and choose 0–127. **l** learns an incoming knob, **u** opens the corresponding automation editor and **o** returns to routes. Each slot accepts a different CC from 2–63 or 65–119. Zero disconnects the slot. The wheel and sustain paths own 1 and 64. The knob page shows the underlying values. Playback curves take priority. Remapping a slot redirects its existing automation.

Press **?** inside MIDI Out for its keys. After closing it, **Ctrl+D** finds unassigned lanes or pitches that fall out of range. Your hardware's audio needs to come back to **R** as an input recording to appear in an offline WAV. Record that return as clips, then disable the corresponding live output to avoid doubling the performance.

```sh
./run --list-midi-out
./run --project Workshop --midi-out
./run --project Workshop --no-midi-in --midi-to 24:0
```

Use an address from your current list in place of `24:0`. ALSA can change addresses between connections. **--no-midi-in** leaves the output available without opening an input.

## Tracker

Press **F4** to show or hide the inspector on the right. In a new project it shows starting actions. Compact terminals put the most common ones along the top. With material in the project, the inspector shows the selected strip and the voices in the current cell. On pitched strips the chord name is a possible match for those keys after section transpose. A pitch arrow shows how the order changes the stored note.

- At 24 rows or taller, **Pattern activity** maps eight strips at a time across the selected pass. A taller bar means a stronger attack. **×** is a release and **≈** indicates a clip. Attacks take priority within each column. Click to choose the strip and jump to the first event in that column. A double-click opens the note grid.
- Press **{** or **}** to move to the previous or next attack, release or clip start on the active strip, including global audio. Navigation wraps within this pass.
- **F3** hears the entire mix for the current row once. Mark several rows with **b** and move to the other end to audition a longer range. The track width of the selection affects edits. The preview includes every strip. Clear the block with **b**. **z** plays the selected cell alone. Finish recording, disarm capture and leave external sync before using F3.

Use arrows to move by row and strip. **Page Up / Page Down** move one bar and **Home / End** go to the first or last row. **j** jumps to a row. **<** and **>** move through order entries. **f** toggles following the playhead. Moving the edit cursor during playback turns following off. **1–8** selects a strip outside keyboard entry. **n** names it. **m** and **s** toggle mute and solo.

Press **Enter** to toggle Write. The lower keyboard row starts at **z**, the upper at **q**. The default lower row uses the letters **z x c v b n m** for white notes and the intervening keys above for accidentals. The two rows can be configured. **[** and **]** adjust octave. **H** toggles stacking. **\\** sets the step after entry, including zero to stay on the same row. **!** replaces the cell with a strip release. **Esc** returns to commands. Some command letters play notes while writing, including q. Use **Ctrl+S** to save.

Thin vertical marks under an attack show its **written gate**. Each line is a key, up to five lines and a plus sign. A short line ends in that row. These are nominal lengths inside this pattern. Studio accounts for delayed starts, retriggers, rolls and releases, skips zero-chance notes and treats other attacks as present. Playback can differ because of probability, repeats, transpose, voices or earlier sections. The mark leaves the cell available for new notes.

Press **'** in command mode to jump from a hold back to its most recent source attack on the strip. Press **;** to hide or show the lines. When a duration does not fit in the cell, check the full Gate field at the bottom. On wide screens, click **' From** to visit that row.

Each cell can have a stack of up to 16 attacks. **a** selects the next voice. **z** in command mode auditions a cell. Tab and Shift+Tab switch fields. Use **+** and **−** for small adjustments, Shift+Up and Shift+Down for larger steps, and **/** to type an exact number. A field on a blank cell can set entry defaults. Typing a pitch number on a blank cell writes a note.

| Field | Meaning |
| --- | --- |
| Note | MIDI pitch 0–127. Studio calls MIDI 60 C3. OFF releases the strip's sequenced notes |
| Vel | Velocity 1–127 |
| Gate | Duration in rows from the actual attack. Can extend past the pattern boundary |
| Delay | Fraction of a row before the attack |
| Chance | Probability in percent. The song seed makes the result repeatable |
| Roll | 1–16 evenly spaced attacks in the remaining part of the row, each with its gate capped to its interval |

**b** anchors a rectangle. Extend with arrows, then **y** copies, **x** cuts, and **V** pastes at the cursor. Paste clears the target rectangle, including cells that were blank in the copy. A paste past the grid edge is refused. A selected rectangle also lets you transpose or change fields across the block. **g** loops the selected rows. **Esc** clears the selection. **Del** erases a voice or the selected rectangle. **Insert** opens a row on this strip, refusing to push notes off the end. **Backspace** pulls rows up on this strip.

Press **P** on the tracker to [print part of the song](AUDIO.md#print-and-resample) as a new audio clip or instrument. A marked block supplies the row range. The original notes stay editable.

## Step text

Press **S t** outside note entry to type or paste a tracker line. It starts at the cursor, or at the first row of the marked block. With a block, the line must stay inside those rows. One strip is edited. Its number is above the controls. **Ctrl+R** reads its current notes from here to the end of the range. **Ctrl+L** reads a single key using the selected note or drum pad when present. These shortcuts are local to this panel.

- A space separates steps. **C3** and **60** are the same key. **.** leaves a step empty. **-** extends the previous attack by a step. **!** sends a release for the whole strip. A vertical bar separates groups visually without taking a step.
- **x** plays the chosen hit key, **X** accents it. You can run these letters, dots, releases and ties together. **\*N** at the end of one word repeats the word N times.
- **+** stacks notes. Square brackets around a [chord symbol](CHORDS.md#more-complex-symbols) expand the whole shape. Try `[Dbmaj9(#11)/Ab]` for one extended chord. `@0` takes the first chord of the current draft with voice leading. `@0.low`, `@0.high` and `@0.2` select its lowest, highest and second-lowest voices respectively. Draft slots start at 0. Voice positions start at 1. These are the keys in the chord, independent of its play style. The tracker stores the resolved notes.
- Attach `:v` for velocity, `:g` for gate in rows, `:d` for delay, `:p` for chance and `:r` for ratchets. `60:v82:g1.5` sets a single note's velocity and length. In a stack these suffixes apply to the preceding voice or bracketed chord. See the [complete format](AGENTS.md#compact-tracker-lines).
- **← →** moves the caret, **↑ ↓** moves between words, **Ctrl+W** deletes the preceding word and **Ctrl+U** clears the field. Use **Ctrl+Z** and **Ctrl+Y** for local undo and redo. Unicode flats and sharps work in the editor.

Press **Enter** or **Tab** to review. Adjust the hit key, stride in rows, repetitions or note defaults with **↑ ↓** then **← →**. Press **/** for an exact value. Gate set to Auto gives 90% of the stride. **[ ]** and **Page Up/Down** scroll individual events. **Space** loops the result with other parts and **o** loops the unedited range. **F8** stops. **F6** jumps from typing to the edited loop.

| Mode | Effect inside the line's span |
| --- | --- |
| **1 Empty** | Write only if the selected strip is empty throughout the range |
| **2 Overlay** | Add notes and keep existing events. Duplicate onsets and cells with more than 16 events are rejected |
| **3 Replace** | Remove the strip's events in the range, including under rests, before adding the new ones |
| **4 Hit only** | Replace one pitch and keep other keys and strip releases. The new line may use only this pitch |

**Tab** returns to typing. **Enter** during review applies one undoable edit. **Esc** leaves the tracker untouched. Changes cover exactly the number of steps times stride and repetitions. When shortening a part, include rests for any former notes you want to erase. Patterns may have multiple uses. To change just one occurrence press **u** on the tracker before opening Step text.

## Timing and Groove

In **S**, leave note entry with **Esc**. Put the cursor on a note and press **k**. The whole strip in this pattern is selected. For a shorter passage or several strips, mark a corner with **b**, move to the opposite corner, then press **k**. For a single drum sound, put the cursor on its key and use **x** inside Groove. The top right shows which keys are active and how many times a linked pattern plays. Press **u** in the tracker first if only this repetition should change.

| Starting point | What you hear |
| --- | --- |
| **1 Grid** | Pull to the nearest division |
| **2 Tight** | Move 60% of the way and keep some of your timing |
| **3 Swing** | Delay alternate steps with an 85% pull |
| **4 Late** or **5 Push** | Nudge the whole part by 8% of a step |
| **6 Loose** | Try timing and velocity variations. **r** tries another seed |
| **7 Learn** | Borrow the timing and accents of another part |

Choose with **↑ ↓**, adjust with **← →** or **Shift+← →**, and type a value with **/**. Mouse clicks, drags and the wheel work too. Set **d** to 3 for triplets, 4 for sixteenths. **q** controls the pull. **s** adds swing to alternating steps. **m** shifts all attacks. **j**, **v** and **n** set timing variation, velocity variation and seed. A fixed seed repeats the same adjustments. The arrangement's swing still applies after these edits.

**g** sets how close different notes need to be to move as a chord, in percent of one grid step. At 15% a short strum moves together. At 0% only simultaneous attacks move together. Timing offsets, variation and borrowed accents are shared by the group. Release commands stay put. Crossing a release, reversing repeated attacks on a key, landing two on the same instant or exceeding the cell limit blocks the edit. Try a finer grid or less pull. At the edges, the panel limits displacement to keep the entire group in the selection.

For **7 Learn**, choose the source pattern with **[ ]** and the track with **t**. Set **f** and **e** for its first and exclusive end row. **c** is the repeating step count, initially one bar. Matching positions across repetitions use median timing, strongest chord velocity and longest gate. Empty source steps preserve your take. Set **a** for how much of the velocity to borrow, **l** for gate length. No pitches transfer.

Use **< >**, **PgUp / PgDn** or click the table to inspect each change. ○ shows the original and ● the new attack. The center is the nearest original grid line. The last line gives the time change in milliseconds at the current section's tempo, velocity and gate. **Space** loops the selection with its backing. **o** loops the original. **F8** stops. Use **Ctrl+Z / Ctrl+Y** for settings, **0** to reset, **Esc** to discard, **Enter** to commit one edit. Clips and automation stay put. Moving a probability-controlled note can change which repeats trigger it.

## Piano roll and drum grid

Press **G** in Tracker to turn one strip sideways, with time running left to right. This is another view of the same note cells. The selected voice, row, controller recording and follow switch carry over. Press **G** again to return. **Ctrl+S** saves both views in the same project.

Use the arrows to select a key and row. **Enter** adds or removes a hit. **z** or clicking the key label auditions the instrument. **Space** starts or stops playback. **[ / ]** zoom out and in. **0** returns to a bar where it fits. Page Up and Page Down change pages, **j** jumps to a tracker row and **k** jumps to a sounding MIDI key. **g** loops the current page or the marked rows. **1–8** changes strips. **u** isolates one occurrence of a linked pattern before you edit.

### Read the grid

- **Piano** shows the keys in descending order. A diamond in the label marks the tonic. **h** cycles through the scale and the pitches already used. Scale view keeps any existing altered tones visible. The scale comes from **C**. **i** shows guide notes from other strips as hollow circles. Edits affect only the active strip.
- A line after an attack shows the gate up to a release or retrigger. A small arrow marks a delayed hit, a hollow crossed circle indicates zero chance, and a diamond in a cell indicates probability below 100%. A count can mean a ratchet or several attacks inside the step. Check **Roll** and **a** to inspect individual delayed hits of the same pitch. Strip releases appear as **OFF** or **!** on the ruler. Use the main tracker to change them.
- **Kit** opens first on Drum strips. It uses the saved note mappings in **I**, with enough space for all 16 pads at 80 × 24 and the bars hidden. A plus after a pad number means the same pitch triggers more than one pad. Unassigned existing keys remain visible. The grid uses the base mapping. A lane automating a pad trigger can change the sounding pad during playback.
- Piano and Kit labels show the pitch after section transpose. The tracker stores the original note. For drum entry Studio subtracts the section transpose from the pad's trigger. If the result is outside MIDI 0–127 that pad is unavailable in this occurrence.

### Edit the notes

Press **d** to cycle the mouse tool. Each drag is one undo step.

| Tool | Mouse action |
| --- | --- |
| Draw | Click to add or select an attack. Drag right to end it on a row boundary. |
| Paint | Start on an empty cell and sweep across steps. Start on a single hit to erase along the path. |
| Move | Drag an existing attack or a marked box. Occupied onsets block a move. |
| Mark | Drag across pitches and time to select the attacks in a rectangle. |

**b** also marks a corner. Move with arrows, then **Shift+arrows** moves the selection or a single attack. **y** copies, **x** cuts and **V** pastes with the top left corner at the cursor. The grid clipboard preserves timing and all note fields. When moving between kits, spacing follows the displayed pad lanes. On melodic strips it preserves the pitch intervals. Other keys and strip releases stay in place. **Delete** clears the selection or one attack. **Esc** clears a mark first.

**Tab** cycles velocity, gate, delay, chance and roll. **t** toggles the bar graph. Drag across the bars to edit existing attacks on the selected key. The gate graph spans one beat. An arrow shows a longer gate. For exact values use **/**, or use **+ / −** to nudge. These keyboard commands work on a box, a single attack or the next entry default at an empty cell.

## Record MIDI into the tracker

1. Assign instruments and MIDI channels on **T**. Check the incoming channel and velocity in **~**. Select a strip on **S**. **J one** writes only the selected strip's channel. **J all** routes to all strips by channel, including layered strips sharing a channel. The setting controls recording destinations. Normal live input still follows each instrument's channel.
2. **Q grid** rounds an attack to the nearest row. The last half row of a loop wraps to its first row. **Q free** keeps fractional timing and distinct attacks within a row. **F9** arms and disarms recording.
3. While stopped, hold the keys of a chord together. Releasing the last key advances one step. Each group is undoable together.
4. During playback, the recorder derives gate lengths from the actual key releases, including across loops. An unmapped CC64 pedal holds notes. Stopping transport or disarming closes the current holds. Section transpose is subtracted when recording to keep the resulting pitch. A new attack of the same pitch at the same position replaces the previous one.
5. Press **F9** when done. A continuous pass groups its consecutive note and gate changes into one undo step. Intervening manual edits can split the pass. Leaving the tracker disarms capture. Use **Ctrl+Z** to undo and **Ctrl+Y** to redo.

A linked pattern affects every place it is used. To overdub only the current pass, press **u** in Tracker command mode. Studio gives that pass an independent pattern. Your row, the other passes and global curves stay in place. Undo with **Ctrl+Z**.

### Capture controller expression

In tracking mode, press **Y** before **F9** to set what happens when you move the pitch wheel, move the mod wheel or press harder on a keyboard that sends channel pressure. Choose **J** and **Q** as usual. Press **F6** or **F7** to start playback. The incoming controls follow the same channel selection as your notes.

| Tracker label | What the pass records |
| --- | --- |
| **Y Expr·pat** | Notes and local expression. A linked pattern repeats the gestures. This is the default. |
| **Y Expr·song** | Notes in the pattern and expression along the full arrangement. Use this to play through several repeats. A local lane takes precedence after its first point. |
| **Y Notes only** | Notes, velocities and gates. Controller movements remain live. |

- Note quantization leaves gestures independent. Studio keeps the last input per 1/32 row and connects nearby samples with linear ramps. A pause longer than a quarter of a row holds the previous value. You can edit or thin the result like any other lane. While stopped only the keys enter steps. A bypassed lane stays untouched.
- To record one control without writing notes, select the strip and press **U** then **Y**. Each **Y** cycles pitch bend, wheel and pressure. Select pattern or song with **g**, resolution with **Q**, then **F9** to arm. Move the hardware control during playback. **F9** finishes. The native channel controls need no CC learn. If CC1 already controls another parameter, that mapping takes precedence.
- Pitch bend uses the instrument's bend range. To make pressure or mod wheel audible, choose a destination on the instrument or mixer, press **v** to make a modulation route, then choose **aftertouch** or **mod wheel** as its source on **O** and adjust the depth. FM also receives CC1 directly.
- A hardware gesture can temporarily override an existing expression lane during playback. After 100 ms without input, the lane resumes. When playback stops, the last live setting returns. Panic with **p** releases keys and returns expression to the saved settings. Return the wheel to center before a new take if you want a neutral start.

## Arrangement

A **pattern** is a reusable grid of notes, automation and clips. A **section** is an entry in the order list. Several entries can refer to one pattern. Each entry has its own label, repeat count, transposition and tempo override. A tempo of zero uses the song setting. Pattern names are shared, section labels are local.

Up and Down select a section. Left and Right choose an available pattern. **Tab** opens the section and song settings. Use the arrows to select and adjust, or Enter to type an exact number. Enter in the order list opens that grid in the tracker. **[** and **]** select a repetition. **b** sets the song tempo, **t** sets transpose, **g** sets pattern length, **a** names a section and **h** names a pattern. A grid cannot be shortened past existing note onsets, clip starts or local automation points.

- For a variation on one pass, use **[** and **]** to select the repetition and **e** to isolate it. Studio splits the repeats around the chosen pass and selects the new pattern.
- **n** creates a blank pattern. **r** adds a linked duplicate. **d** adds an independent duplicate. **u** makes the selection independent in place. An independent group retains internal links between entries that previously shared a pattern.
- **z** marks a section. Extend the selection with the arrows, then use **G** to loop it or **Shift+Up / Shift+Down** to move it. **o** loops the whole song. Esc clears the selection.
- **y** copies, **Ctrl+X** cuts, **V** pastes links and **K** pastes independent copies after your selection. A linked paste looks for the original pattern IDs in the current project. If a source pattern was removed or changed length, use K to bring back the copy you made.
- **x** removes the selected entries. The patterns stay in the pool, available to Left and Right. **P** removes unused patterns. Use Ctrl+Z to undo.
- **k** switches between moving global automation with sections and keeping fixed song rows. The initial setting follows sections. Points on a boundary belong to the following section. A final endpoint stays at the end. Removing sections, reducing repeat counts or shortening patterns removes points on the lost rows. Copy and clone include points in the selected rows. The order and curve changes undo together.

Use **i** on Arrange for a Standard MIDI File, or **Y** to include CCs mapped to controls. Imported sections are appended to existing work. Review the assigned channels and any warning, then Ctrl+Z if needed. See the [MIDI file reference](AGENTS.md#midi-file-exchange) for details and supported event types.

## Turn a loop into sections

Try **A f** on a pattern with several parts. On a repeated section use **[ ]** to choose a pass before pressing **f**. Studio suggests an opening, a fuller section and a close. The lower map shows how the layers fit together over time. The strip at the bottom shows the number of active layers. A one-track source starts with a single scene.

| Control | What happens |
| --- | --- |
| **↑ ↓** | Choose a scene. **Space** loops it. Move while listening to compare rows. **o** loops all scenes, **F8** stops. |
| **1–8** | Include or omit an instrument track. Click a square or its segment in the lower map, or use **← →** and **.** |
| **0**, **\*** | Clear a row or include all available layers. A filled diamond means included. A dot marks a track with no source material. |
| **+ −** | Change the number of repeats from 1 to 64 |
| **a**, **d**, **n**, **x** | Label, duplicate, insert a full row or remove a scene. **Shift+↑ ↓** moves the selected row. |
| **f** | Try Build, Contrast, Peel back or Single using the focused strip as a starting point. This replaces the scene list. **Ctrl+Z** and **Ctrl+Y** work within the list. |
| **b** | Switch between expanding one pass in place and inserting after the whole source section |
| **j** | Link matching selections. With this on, a full selection links to the source pattern. With it off, each scene has an independent pattern. Repeats within a scene always share one pattern. |
| **k** | Move later song automation and cue anchors along with their sections. The initial value follows Arrange. |

**Enter** previews the pattern IDs. Check what will be linked before writing. **Esc** from the review returns to editing. **Esc** from the editor discards the list. **Enter** again from review writes ordinary tracker patterns in one undoable step. Press **S** to edit the result. **F2** still has the original pattern. To change a single repeat later, isolate it in Arrange with **e**.

A layer carries its notes, releases, pattern clips and local track automation. Group, return and master pattern lanes stay in every scene. Each new section inherits the original section's tempo override and transposition. Absolute song clips stay at their original rows. A scene without layers can still have earlier releases and absolute audio. This tool builds up to 32 sections per edit. An agent can use [the same operation](AGENTS.md#build-sections-from-a-loop).

## Song View

Press **A** then **H** for the whole arrangement. The order and ruler run left to right. Each group of rows is one track. On a tall terminal, notes, waveforms and automation each have their own row. A compact terminal combines points and notes. **H** returns to the order list.

- The top lane shows attack velocities, sustained gates and cuts. The meters under the track labels follow the sound. The timeline shows scheduled activity even on a muted strip. A cyan waveform belongs to the pattern and a green waveform belongs to the song. **╳** indicates multiple clip regions in a column. Zoom in to see whether they overlap. The waveform is a source peak estimate. Use the meters or Export to measure the mix.
- Purple outlines mark local automation points and filled diamonds show song points. The ruler shows absolute rows, bus points, **◆** for a cue and **!** for an open task. The clock at the bottom uses the song's internal tempo map.
- Click or move with Left and Right. **b** changes the step between row, beat and bar. **< >** move between pattern occurrences. Up, Down or **1–8** select a strip. **g** jumps to a row. **[ ]** visit song clip starts on this track. **+ −** zoom around the cursor and **0** fits the song. Page Up and Page Down move half a view. **f** follows playback.
- Enter opens the tracker at this row. **D** opens the selected song clip. Use **G** there to switch to pattern audio. **U** opens automation. Double-click the corresponding lane for the same actions.
- Drag on a strip or press **z** and move. Shift+Left or Shift+Right also starts a selection. Both highlighted rows are included. **G** loops the range, or the current pattern occurrence if you have no selection. **k** places a marker and **Q** adds an open task on this track. See **Ctrl+N** for details. **P** opens [punch recording](AUDIO.md#punch-in-a-song-recording) with the track, start row and exclusive end filled in. With no selection it uses the cursor to the song end. Esc clears the selection.

### Edit song audio on the overview

These tools change the absolute song clips on the selected strip. To edit a pattern shared by several sections, use Enter or the pattern scope in **D**. Edits keep the source files intact. Use Ctrl+Z to undo or Ctrl+Y to redo.

| Goal | Keys |
| --- | --- |
| Select one clip | Move over its waveform. The footer shows its number, file name and editable row bounds. Tab cycles layers. |
| Move or copy | **e** shows the proposed placement. Move with arrows or click the grid. Shift+Left and Shift+Right move by a beat. Enter moves, **d** copies and Esc cancels. Fractional start offsets stay intact. Playback uses the old location until confirmed. |
| Repeat | **d** places a copy immediately after the current clip. |
| Split or shorten | **c** splits at the cursor while preserving the envelope. Mark a range and leave the cursor on the clip, then **t** trims to that range. **r** reverses the clip. |
| Copy a range | **y** copies the focused clip or all song audio on the strip inside the selection, including the spacing. **Ctrl+X** cuts. Go to another row or strip and press **V** to overlay the audio. |
| Clear | **x** or Delete removes the focused clip. With a selection, it clears all song layers on this strip within those rows and preserves the material on both sides. |
| Crossfade | Choose a row with two overlapping song clips. The earlier clip must end inside the later one. **h** applies equal power. **J** applies linear fades. |

An equal-power crossfade usually suits independent takes. Linear fades suit two aligned copies of the same source. Check both by ear for dips or peaks. The fades match the audible overlap at the current tempo, up to 60 seconds. After a tempo, position or source-length change, repeat the command to recalculate them. In **D** edit the two curves independently, including a smooth S-shaped fade.

## Compare patterns and combine tracks

Move to the destination in the tracker or arrangement first. When an order repeats, **[** and **]** in Arrange choose the repetition. Open **F2**. The destination is shown in the top right. Browsing leaves it in place. **◆** marks its current pattern. The list shows how many times each pattern plays. An unused pattern is available in the project even though the order skips it.

1. **Tab** cycles all, unused and linked patterns. A linked pattern plays more than once. Press **/** and search for an ID, pattern name, section label, track name or `t3` for track 3. **Enter** keeps a search. **Ctrl+U** clears it. **↑ / ↓** moves in the results. **← / →** chooses a specific occurrence. **Enter** or a double-click jumps to that occurrence in the tracker.
2. **Space** plays the source alone at song tempo. Source auditions use instrument and mixer settings, groove and local automation. They leave out absolute song curves and section overrides. **o** loops. Use **c** to hear the current destination and **b** to hear the proposed replacement with its arrangement context. **F8** stops. Auditions start at the section boundary, so notes held from earlier sections enter only if their gates are still active. External clock users can leave sync with **F10** before auditioning.
3. With no tracks marked, **i** inserts a link after the destination section and **a** appends one to the end of the song. **d** inserts a fresh copy. These new sections start at song tempo with no transposition. **r** replaces only the chosen occurrence, keeping its section label, transpose and tempo. Neighbouring repetitions keep their links. Check the confirmation and press **Enter** or **Esc**. **k** shares Arrange's setting for moving global automation with sections. Check the point count before replacing a long pattern with a shorter one.
4. To take selected tracks, mark them with **1–8** or click their rows. **0** clears the marks. **Space** now auditions those tracks. **b** combines them with the remaining tracks in the destination. **r** then **Enter** creates an independent pattern and swaps it into just this repetition. Marking an empty source track clears that track in the copy. The original patterns stay available. Undo with **Ctrl+Z**.

The **Rows** setting keeps the source row positions and requires a source no longer than the destination. **f** switches to **Fit**. Fit scales onsets, gates, clip grid positions, hidden trim lengths and pattern automation to the destination. Ratchets retain their subdivision count within the mapped cell. Clip mode, time offsets in the source file, pitch and fade milliseconds stay unchanged. A clip in Once mode still plays at its original speed. The operation fails if the result would exceed tracker limits or merge identical note onsets.

A track transfer includes notes, cuts, clips and local automation addressed to that track. It leaves the destination instruments, inserts, group and master curves and song-wide automation in place. **h** renames a pattern at every link. **Del** offers to remove an unused pattern and leaves the sample files alone.

## Program automation with U

1. On Mixer, Instrument, Mod, Master or FX, focus a control and press **U**. On Automation, use **n** or **/** to browse. You can type a name, a track name, an agent key such as `master.fader`, a mapped number such as `cc21` or several search words. **Tab** changes the control group. Left and Right filter by strip, including master and returns. **Ctrl+U** resets the filters. Enter or a double-click selects the control. Esc closes the browser.
2. **g** switches between pattern rows and absolute song rows. A pattern curve applies every time that pattern plays. The song curve applies until the first enabled pattern point takes over. Before either starts, the underlying stored value applies. Switching between the two keeps the same parameter selected. Use **Tab** and **Shift+Tab** for existing lanes in the current view. **f** targets the selected track's fader.
3. Up and Down move one row. **Q** cycles the drawing and controller grid between one row, a half, a quarter and an eighth. Shift with Up or Down moves by that grid. **j** accepts a fractional row. Page Up and Page Down jump between points. **<** and **>** select sections. Home and End include the final boundary, where a ramp can end.
4. Press **a** to insert the displayed value. Left and Right change it and add a point if necessary. Shift makes larger changes. Enter accepts a number in native units. A percentage knob usually takes 0–1. **c** cycles through linear, hold and smooth for the segment after the point. Switches and lists of choices always hold. **x** deletes a point, **b** bypasses the lane and **X** removes the whole lane. Undo with **Ctrl+Z**.
5. Click the graph to set a point or drag to draw. A stroke replaces intervening points and undoes as one gesture. The vertical scale follows the tuning of the control, including logarithmic frequency and fader scales. **+** zooms in on the cursor, **-** zooms out, **0** fits all rows, and **[** and **]** move by half a view. The highlighted cursor is the edit position. The green line shows playback.

### Draw a sweep, wave or beat effect

Press **d** on Automation. If you marked two rows with **z**, Draw uses that range, including both ends. Otherwise it starts at the cursor and fills up to one bar. At the lane end it looks back one bar. The top of the panel shows which control and pattern or song you are editing.

1. Choose a shape with **1–9**, **[ ]** or a click. **Ramp** and **Ease** go from A to B once. **Triangle** and **Swell** return to A. **Pulse** switches to B partway through. **Pump** recovers smoothly from A to B, then holds until the next drop. **Steps** walks from A to B, **Random** holds a new value for each step, and **Drift** joins random values in a smooth repeating curve.
2. Select a field with **↑ ↓** or Tab and adjust it with **← →** or Shift and an arrow. **/** types a value. **a** and **b** take the control's native units. **x** swaps the two. **t** changes the number of cycles or steps. **d** sets how far through a cycle the turn or switch comes. **n** sets a repeatable random seed. **f** and **e** adjust the first and last rows. **k** chooses between movement along the knob and interpolation in native units. The difference is easiest to hear on a frequency knob.
3. Use **Space** to hear the new curve in a loop and **o** to hear the original. **F8** stops. **v** switches the graph without playback. A setting change stops the preview. **0** resets, **Ctrl+Z** and **Ctrl+Y** step through shape edits, and **Esc** cancels.
4. **Enter** writes the points. If there are points in the range, check the count and press **r** before Enter to allow replacement. Changing the time boundaries protects the new range again. The lane keeps its bypass state. **Ctrl+Z** restores the entire original lane after committing.

For rhythmic ducking without a detector, choose a strip fader with **f**, mark a bar, open **d** and choose **6 Pump**. Set A a few dB below the mix level and B at the original level. Set the number of cycles to the beats per bar and adjust Turn by ear. To move from left to right and back, choose a pan control and **4 Swell** with A below zero and B above. The new points can be moved, thinned, copied and redrawn like other automation.

### Reuse a gesture

Mark one edge with **z**, then move to the other edge. Both endpoints are included. **G** loops the marked rows. **Esc** clears the mark. **y** copies and **Ctrl+X** cuts the selected points, including gaps up to the edges. Without a mark, those keys work on just the current point.

- Move to another row or lane, then press **V**. For a shorter or longer copy, mark a new destination range before pasting. Between different controls, Studio maps positions on one knob to positions on the other. A normal paste refuses to replace points. **H** allows replacement within the destination.
- **t** moves the points to an exact starting row. **r** reflects marked points in time. **c** sets a common outgoing curve. **u** multiplies values and **o** adds a constant in native units. Out-of-range edits leave the lane intact. **x** deletes a marked group.
- **h** removes redundant points in a selection or the entire lane. Choose a maximum deviation in the control's native units. Zero keeps changes of slope. Smooth segments, hold jumps and selection endpoints stay intact. For example, a tolerance of 0.1 on a dB control allows a tenth of a decibel of error.

### Record a knob

Use **l**, move the physical knob once to learn it, then press **F9** on Automation. Start playback. In pattern mode you write into that pattern, including repeated passes. In song mode each pass has its own absolute position. The last movement inside each drawing grid interval wins. The mapping's low and high limits apply, including reversed ranges. The armed knob is reserved while writing. Chord previews and stopped transport add no points. The base mix value stays intact.

Press **F9** again to disarm. Switching screens or choosing a different target also ends capture. A continuous recording pass is one undo step until interrupted by another edit. While writing to a song lane, check for a local pattern lane that may take priority on playback.

## Search the sample library

Open **Ctrl+B** from the workspace or press **L** then **b**. Press **i** to scan a folder or individual file. Tab completes paths and Ctrl+U clears the input. **r** scans the roots under Settings → Samples and the current project's `samples` and `recordings` directories. **R** rereads the selected file's folder. **u** reloads the index after external changes. **X** requests cancellation of a running scan. You can close the browser with Esc while it works.

Scanning is optional. The ordinary folder browsers still work. The index stores paths, sizes, lengths, tags and favorites, and what ion hears in each file: loudness, brightness, punch, how long it rings, whether it's noisy or tonal, its note, and how busy a loop is. The first scan of some thousands of files takes a minute or two; later ones only read what's new. It skips hidden entries, symlinks inside a folder and proposal directories. Each scan reuses unchanged headers, tracks disappeared files and keeps tags and favorites for returning files. The SQLite file lives at `samples.db` in Studio's data directory. Removing a file from disk does not alter the audio references in a song.

| Keys | Action |
| --- | --- |
| **/**, **Enter**, **Esc** | Type a search. Keep it with Enter or revert with Esc. **x** clears filters. |
| **Tab** / **Shift+Tab**, **o**, **v** | Browse categories, change sort order or include files marked missing, unreadable or longer than fifteen minutes |
| **↑ ↓**, **Page Up/Down**, **Home**, **End** | Select a file. Its waveform, peak on tall screens, length, sample rate and channel count appear at the right. |
| **Space**, **a** | Listen or stop. Toggle automatic preview on movement for this visit. The initial setting and level come from Settings. |
| **F5**, **F7**, **F8** | Play the song, loop the pattern or stop playback and preview |
| **\***, **f**, **t** | Toggle a favorite, filter by favorites or edit tags. Use spaces or commas to separate up to 16 tags. |
| **1–8**, **c** / **C** | Choose the destination track. **c** inserts in the pattern at the cursor and affects every linked use. A loop follows the song's tempo at its own pitch. **C** places a song clip once at this occurrence and can cross section boundaries. |
| **s**, **d** | Choose Sampler or Drum pads. An empty track can become the requested instrument. An unrelated instrument stays intact. |
| **m**, **M**, **[ ]** | Mark or unmark files for drum pads, clear all marks or choose the starting pad. The small numbers show the order. Marks survive changes of search. |
| **Enter** | Place the selection. For occupied pads, review the range and press Enter again to replace. **Ctrl+Z** undoes a whole assignment. |

Search combines all terms, matching names, folders and tags. **By sound:** `kick is:dark is:short`, `pad is:long -is:noisy`. `is:` takes dark, bright, short, long, punchy, soft, noisy, tonal, sub, busy, sparse, loop and one-shot. `fits:Am` finds what sits in a key, `note:F` a pitch, `genre:house` a pack's genre. **y** lists what sounds most like the selected file.

More: try `kick mono len:..1 -room`, `#dry ext:flac` or `bpm:95..105 key:Eb`. Length uses seconds. Other filters include `rate:44100`, `cat:hat` and `state:missing`. Tempo and key are **hints** from filenames, for instance `96bpm` and `F#m`. Category comes from the filename or enclosing folder. Set your own with `bpm:120`, `key:Dbm` or `cat:snare` in the tag editor. Star and tag changes are local to the index. They do not edit the audio file or the project.

## Reconnect moved audio

If a drive was disconnected, reconnect it and press **Ctrl+B**, **l** (lowercase L), then **r**. This retries failed loads at the saved locations without editing the project.

For a moved folder, open **Ctrl+B** and scan the new location with **i** before pressing **l**. You can also open **Ctrl+D**, select a pad or clip warning and press **b** to start on that file. Studio groups pads and clips by their exact stored path, including clips in unused patterns.

1. Move between files with **↑ ↓**. **Tab** switches between unavailable files and all references. **[ ]** steps through the places where the selected file is used.
2. Move between same-name candidates with **← →**. **Space** auditions a file. Matching folders and original file size can help narrow it down. Check by ear, especially with common filenames.
3. If a file also changed names, press **/**, type a search or tag and press **Enter**. **Esc** clears a kept search.
4. Press **Enter** to stage the selected replacement. **a** stages single matches for unavailable files, skipping ambiguous and short matches. **x** unstages one file. A short candidate can start playback but cannot fill an explicit source window. Replacements ending before a clip's start are excluded.
5. Press **W** to review paths. Use **↑ ↓**, **Space** to listen and **x** to remove an entry. **Enter** applies all replacements as one edit. Review the sound in the project, then use **Ctrl+S** to save or **Ctrl+Z** to undo. Esc from the file list offers to discard any uncommitted choices.

To carry a project to another machine, collect external audio after reconnecting it. The index and tags are local to this installation.

## Audio clips

An audio clip plays directly into a strip. A strip can have no synth, can combine a synth and clips, and can play overlapping clips. Audio goes through the strip processing, sends and master. Edits refer to the source file. Cutting, fading, reversing and deleting clips leave that file intact.

**G** in **D** switches between two clip lists. The choice stays visible in the top line and the first shortcut. You can copy a selection in one list, switch lists, then press **V** to paste it at the new cursor. The destination has to support the resulting length and hidden trims.

| Where the clip lives | What happens during playback |
| --- | --- |
| **AUDIO CLIPS** on a pattern | The clip follows every use of its pattern, up to the end of each occurrence. A good place for something that should repeat. |
| **SONG AUDIO** on the full arrangement | The clip starts once on an absolute song row and can run over pattern boundaries, repeats and tempo changes. This suits a full-length recording. |

The tracker shows **▥ WAV** for a pattern clip start, **▥ SNG** for a song clip and **▥ MIX** for both when no notes occupy that cell. Press **D** there to jump to the matching list. Song clips retain their absolute start when you move sections, even with ripple enabled. A shorter arrangement can crop the end. Move a clip or cut it to the clipboard before shrinking the song past its start.

1. Choose the desired strip and row in **S**, then press **D**. With no clips the browser opens. **Tab** switches between clips and browser. Move through folders with the arrows, use **/** to filter and Enter to place a WAV, FLAC or AIFF file. **n** accepts a file path. **<** and **>** change sections.
2. Select a clip with **[** or **]** or click its name. Up and Down select a parameter. Left and Right adjust it, Shift makes larger changes, and Enter permits exact values. Start and length are in rows. Playback ends at the boundary of the selected pattern or song.
3. Click the waveform or use **j** and **k**. **J** and **K** move one beat. **Q** cycles the step and mouse snap through whole, quarter, sixteenth rows and free movement. **g** takes an exact row. Home and End reach the edges. **+** and **-** zoom at the cursor. **0** shows the whole clip.
4. Drag across the waveform to select an interval or press **z** to mark an edge and move to the other edge. Esc or **z** clears the mark. The waveform shows source peaks with clip fades and gain. It combines channels in compact views and separates stereo when there is room. Processing on the strip or master is audible during preview. It is outside the waveform display.
5. **a** plays the selection once, **o** loops it, and **F8** stops. Without a selection these audition the clip by itself. Muting, other solo buttons and the mix can affect the result. **Space** plays or stops the arrangement.

| Key | Clip edit |
| --- | --- |
| **c** | Split at the cursor. Both pieces keep their source positions and original fades. The right piece becomes current |
| **t** | Keep the selected interval and apply fades at the new edges |
| **x** | Erase the selection without shifting time. With no mark, remove the clip |
| **u** | Reveal the original extent of this slice. Sibling clips remain separate and may overlap |
| **y**, **Ctrl+X**, **V** | Copy, cut and paste the selection or clip. Paste places another copy on the current strip at the cursor |
| **d** | Repeat immediately after the current clip if space permits |
| **r** | Reverse playback |
| **f** | Cycle Once, Loop and Fit |

**Offset s** sets where to start reading in the original file. **Source s** sets how many seconds to use from there. A value of zero means the remaining file. **Once** stops when the selected source or clip ends. **Loop** repeats that source until the clip boundary. **Pitch st** changes speed and pitch together in these two modes. **Fit** sets the speed automatically to fill the original row length. The header gives its ratio and pitch change. A split retains the original timing even if the pattern is linked at several tempos.

Fade values are milliseconds. A linked fade continues from an earlier split. Editing its value sets the fade at the visible edge. **Ctrl+Z** undoes clip changes and **Ctrl+Y** reapplies them. For a single variation of a pattern clip, first isolate that repetition in Arrange or Tracker.

### Change duration without changing pitch

Press **h** on a loaded clip in **D**. The panel works on the whole current clip. To apply it to one region, split at the boundaries first. The optional Rubber Band runtime must be available to process the audio. The resulting WAV works on a machine without the library.

1. Change **Output rows** with Left and Right. Use Shift for whole beats or **g** for exact values. Leave **Pitch st** at zero to retain pitch. A value of 12 raises it an octave independently of the duration.
2. Select **File window** to fit the source file from its offset for its source duration. Reverse remains a switch on the new clip. Select **Edited clip** to use the visible audio with trims, loops, pitch, speed and direction already applied. For a short file in a longer Once clip, Edited clip stops at the end of the audible source.
3. **Fine** uses the R3 engine when available. **Fast** uses R2. Compare formant preservation on voices. **r** resets this panel's settings.
4. **Space** prepares the result in memory and plays it. **o** loops it and **a** plays the original. **Esc** cancels processing or leaves the panel.
5. **Enter** creates a separate 48 kHz float WAV in the project's samples folder. The selected clip now plays that WAV once. Gain and fade times remain adjustable. **Ctrl+Z** restores the reference to the previous source. Studio keeps the new WAV for redo. **Ctrl+S** saves the project.

The new length must fit inside the selected pattern or song. Both durations must be 10 ms to 5 minutes with a ratio from 1/16 to 16. The rendered copy follows the selected order entry or the song tempo map and swing. It stays at that speed if the tempo changes later. **Fit** follows the grid by changing speed and pitch together. For an independent change to one use of a pattern, isolate it before processing.
