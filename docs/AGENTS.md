# The full editing contract

Every field, rule and limit of `ion-song`. To make a song, start with [Build a song with ion](SONGS.md). Older passages here call the program Studio, its name while this part was written.

For a direct connection between a local MCP client and Studio, see [Connect an agent](MCP.md). Both interfaces share this edit contract.

Use `./run song` from the Ion repository root. Installed builds call it `ion-song`. The examples below use the short installed name. Help is plain text. Command results are JSON on standard output, and fatal errors are JSON on standard error. Add `--compact` **before** the command to omit indentation. Exit 0 means success, 1 means validation warnings and 2 means a failed command.

## Keep one project editable by both parties

1. Pick the same `ION_HOME` as the terminal user, or let both use their defaults. `list` returns saved project names. Use `new NAME EDIT.json` to begin or `inspect NAME` to read the current revision, track assignments, order and warnings.
2. Read `song NAME` for the editable arrangement. Read `show NAME` for the full stored document, including the synths, inserts, modulation, controllers and recorder. These commands read the saved state. A player should save their edits before passing work back.
3. Prefer a small edit object with a `revision` copied from `inspect`. Use `apply NAME - --dry-run` to check a JSON object on stdin. Successful checks return `written: false`. A dry run retains the base revision and reports the proposed song summary. The `changes` array describes which sections of the project would change. Read its warnings.
4. Submit the same bytes to `apply NAME -`. Save checks the whole on-disk version under a project lock. On a revision conflict, inspect the newer work and rebuild the edit. A newer recovery file must be resolved in the terminal before writing.
5. Run `validate NAME` and inspect the saved tracks, order, draft, lane targets and media. For a reproducible mix report, pass the new revision to `analyze`. Tell the player the project name, affected sections and any missing assets. The player can review changes with Ctrl+G and accept a clean revision with Ctrl+R.
6. Use `fork NAME COPY` for an independent branch. `collect NAME --revision TOKEN` copies external audio into the project and updates shared references. Use `import NAME /path/to/project.json --collect` to bring in an existing Ion or Studio file. A dry-run import reads the source without copying media or creating a project.

The CLI works without audio or MIDI devices. Background edits leave the interactive app's last-opened project alone. A rejected edit never overwrites the saved project. The UI and CLI both use the original synth, mixer, sequencer and sample loader.

## Tracks, sounds and samples

**Tracks.** A song has as many as you give it, up to 256. Naming a track past the last in `tracks` adds it, and any between. `track_edits` changes whole tracks with everything on them: `{"action":"add","count":2}`, `{"action":"duplicate","track":3}`, `{"action":"move","track":9,"to":2}`, `{"action":"remove","track":5}`. They run before the rest of the edit, whose numbers are the new ones.

An entry in `tracks` can carry its whole channel. `params` are names without the track (`{"fader":-6,"send.b":-14}`) and `inserts` a chain in order (`[{"type":"drive","preset":"touch","params":{"mix":0.4}}]`). A setting is a number, true or false for a switch, or the name of a choice (`"output":"Group 1"`). `catalog mixer --short` lists the channel's.

**Instruments** go in `sound` (`sounds --short`, or `"dx7:4799"` from `patches`), `kit`, `samples` or `multisample`. `multisample` takes a folder, or one file of a set recorded note by note, and spreads up to 16 of them over the keys by the notes in their names.

**Drum pads have names.** Wherever an operation takes a pitch it also takes a pad: its name, its sample's name, a piece (kick, snare, clap, rim, closed, open, perc) or `pad 3`. In `steps`, `lines` writes several at once, one line each. In a line `x` is a hit, `X` an accent at velocity 116 and `o` a ghost note at 56.

**The arrangement** in one operation: `{"op":"order","action":"set","items":[{"pattern":"intro","label":"Intro","repeat":2},"drop","drop_b"]}`. An unnamed empty pattern nothing plays any more is dropped.

**Loops in time.** `{"op":"loop","pattern":"drop","track":5,"file":"…"}` places a file as a loop which follows the song's tempo at its own pitch. Its tempo comes from the file's name or its index entry; give `beats` or `bpm` when it isn't known. `key` shifts it from its own key to the one you give, `pitch` by semitones. `length` in rows defaults to the pattern's. Clips made this way have `mode:"stretch"` and `beats`.

**One phrase of a file.** Add `offset` and `seconds`, as `ion-song phrases FILE` lists them, and the operation plays that part once, in time, with short fades. In a clip you write yourself, `beats` counts the part from `offset` on, for `span` seconds or to the end of the file, never the whole file: too many and it plays slowly. `apply` and `doctor` warn about clips that don't match their file's tempo.

**Finding samples.** `samples --lines` searches the folders set up in ion and returns one line a file: kind, tempo, key, length, loudness, brightness and character. Words match names, folders and tags; `-word` leaves out. `is:` dark, bright, short, long, punchy, soft, noisy, tonal, sub, busy, sparse, loop, one-shot. `fits:Am` for what sits in a key, `key:`, `note:F`, `bpm:118-126`, `len:..2`, `genre:house`. `--like FILE` orders by how alike they sound. If nothing matches, `matches_without` gives how many there would be without each word. Tempo and key come from names; the rest is measured.

**Listening.** `listen NAME [--picture FILE.png] [--from ROW --end ROW] [--edit FILE]` reports each section's loudness, brightness and tracks, what covers what, the balance beside records, and what stands out. `balance NAME [--loud LUFS] [--role 3=pad]` sets the faders by each track's part and levels the pads in kits of your own samples. With `--loud` it also sets the master's trim, and its limiter's ceiling to −1 dB.

**Freezing.** `freeze NAME 3 5` (or `--all`) records those tracks' instruments and clips and plays the recording, for less CPU. Effects, fader and sends stay live. A frozen track whose notes, sound or tempo change plays live again by itself. `unfreeze` undoes it. Files made from the song always play every instrument.

**The open program.** `live NAME` says whether the project is open, and where the player is. `live NAME play --row 256 --end 512 --loop`, `stop`, and `show --row 256 --track 3` act on it. While it's open, `apply` changes what's on screen as one undo step and leaves saving to the player.

## Pick up a passage

Use `ion-song brief NAME` or `ion_brief` for a bounded first read. In Studio, **Ctrl+N B** gives the player the command for a selected task. With a project called Workshop and a task called cue-1, start here.

```sh
ion-song --compact brief Workshop --cue cue-1
ion-song --compact brief Workshop --at 72 --track 3 --rows 8 --midi
```

The result has the saved revision, the selected `cue` with replies, a list of up to six open `tasks`, the current chord sheet and a page of tracker data. `section` describes the source pattern and pass in the arrangement. `tracks` lists the strips and attack counts on this page. For selected tracks it also describes the assigned sounds, static fader and drum keys. These are source settings. Check actual sample availability with `doctor`. For held keys, chance outcomes, cuts and effective controls use `timeline --at`.

- `--cue ID` defaults to the item's first row and strip. Inbox items start at the beginning. `--at ROW` is an absolute song row. With a range cue it must be inside the range. `--track N` overrides the cue's strip. Track zero in an output window covers all strips. `--midi` requests pitch numbers.
- `window.from` and `window.end` are absolute. `local_from` and `local_end` are pattern rows. Both ends are exclusive. `--rows` accepts 1–64 and defaults to one bar capped at 64. A page stops at the end of a pattern pass, a cue range or the arrangement. Dense pages shrink to keep lines intact. Use `window.next_at` for the continuation or stop when it is null.
- `clips` lists up to 12 overlapping source clips. `lanes` describes up to 16 automation lanes including non-track scopes. Each has a `total`. Follow up with `read` for more. Use the item's scope and source index. A pattern row repeats and a song row is absolute. `lane_at_start` evaluates that individual lane only. Local automation takes priority after its first point.
- `draft.line` uses [chord sheet](#read-and-edit-a-chord-sheet) syntax. It is null if the normalized text exceeds 1 KiB. Use `chart` for all slots. The draft may differ from the tracker.

### Make one pass independent

For a change to this pass, start `ops` with the contents of `target.prepare`. Add only the changed [step operations](#compact-tracker-lines) from `target.lines`. The pitch names precede the order transpose. Keep the number of steps inside the displayed window. Extending a line in replace mode can overwrite notes beyond the page.

| `target.strategy` | How to use it |
| --- | --- |
| `unique` | The source pattern is already independent. The preparation list is empty. |
| `isolate` | Preparation makes a copy for just this occurrence. The lines already name the new pattern. Use `target.pattern` and `target.order` for additional local changes after preparation. |
| `linked` | Explicit `--linked` keeps the source shared. Pattern changes affect all `section.uses` occurrences. |
| `blocked` | A limit prevents a copy. Read `target.blocked`. There are no writable lines. Keep the original uses intact unless a linked edit is intended. |

Use the exact base revision. Include any preview edits before preparation. After one isolation, get subsequent pages with `--edit FILE` containing **all** pending changes. This resolves any new IDs and order indices. Do not combine independently predicted IDs. For a reply alone, a track parameter or a global automation change, omit preparation. It is needed only for pattern-local changes.

Like `chart`, `brief` accepts `--revision TOKEN` and at most one preview source from `--edit FILE|-`, `--proposal ID` or `--version ID`. A preview leaves the saved project untouched. Check the proposed batch with `apply --dry-run`. [Propose a change](#submit-a-proposal-for-the-player) for the player to hear and accept.

## Simultaneous editing

Ctrl+G opens the change list. Enter accepts a reviewed revision and leaves merged local edits unsaved until the player presses Ctrl+S. Ctrl+Z reverses acceptance. Studio checks the saved file and the open document again on Enter. Ctrl+G refreshes the review if either has moved.

Separate controls, patterns, note cells and automation points can be merged. A cell includes all notes on a single row of a strip, including strums. Changes to the same cell or different edits to the same ordered list such as a draft or arrangement can conflict. W saves the player's version as a separate project. Esc leaves the open document alone. Use `fork` before a wide rewrite or to keep competing versions. Review requires the current Studio file format.

## Compare and restore versions

Use a named checkpoint before an extensive change. The standard save path also keeps recent prior revisions when automatic history is enabled. Here `TOKEN` is the **current** saved revision. `ID` is a separate identifier returned by `history` or `checkpoint`.

```sh
ion-song checkpoint Workshop "Before editing" --revision TOKEN
ion-song history Workshop --kind all --offset 0 --limit 20
ion-song version Workshop ID --revision TOKEN --details
ion-song inspect Workshop --version ID
ion-song read Workshop --version ID --pattern 01 --path /automation --revision TOKEN
ion-song timeline Workshop --version ID --at 0 --revision TOKEN
ion-song analyze Workshop --version ID --tail 2 --revision TOKEN
```

- `history` returns `versions` in descending creation order. Use `--kind all|automatic|named`, `--offset` and `--limit 1..1024`. Follow `next` until null. Each entry has an ID, label, UTC timestamp, byte count, kind and the archived document's own revision. Local conflict autosaves are available to the player on **Ctrl+T**.
- `checkpoint` names the current saved bytes, or keeps a prior ID with `--version ID`. A new file is created on each call. The name uses 1–96 UTF-8 bytes without slashes, control characters or padding. Check `created`. The project itself stays unchanged. The player's **Ctrl+T n** can also name their unsaved edits.
- `inspect`, `read`, `timeline`, `analyze`, `compare` and `render` accept `--version ID`. Use at most one of `--version`, `--proposal` and `--edit` on commands that support them. The response identifies the historical `version_id`. The top-level `revision` still identifies the saved project. Audio files are shared across versions.
- `version` and `restore` support `--part project|song|harmony|pattern`. The default is the entire project. Use `--part pattern --pattern ID` together for a single pattern. Review [how the parts affect automation and linked sections](WORKFLOW.md#versions-and-checkpoints). `--details` adds a field and tracker-cell breakdown.

For direct restoration, check the scope and differences, then dry-run before saving. Leave the decision to the player in **Ctrl+T** when they want to audition the alternatives. An actual restore checks the current revision, saved bytes, recovery state and selected version. Inspect the returned `written`, `changed`, `revision` and `warnings`.

```sh
ion-song version Workshop ID --part pattern --pattern 01 --details
ion-song restore Workshop ID --part pattern --pattern 01 --revision TOKEN --dry-run
ion-song restore Workshop ID --part pattern --pattern 01 --revision TOKEN
```

If the current `project.json` is damaged or missing, `history` can still list intact snapshots with a null project revision and a `project_error`. `ion-song fork-version Workshop ID Rescued` opens one under a new name and preserves the original folder. This copies project-local media. Check `validate Rescued` for unavailable external paths.

## Submit a proposal for the player

Use this workflow when the project is open or the player wants to compare possibilities before saving one. A proposal uses the exact same edit schema as `apply`. Include the saved revision. The following examples use an edit file you have prepared.

```sh
ion-song propose Workshop "Room for vocals" level.json --message "Compare the fader levels" --dry-run
ion-song propose Workshop "Room for vocals" level.json --message "Compare the fader levels"
ion-song proposals Workshop
ion-song proposal Workshop ID --details --edit
ion-song inspect Workshop --proposal ID
ion-song timeline Workshop --at 0 --proposal ID --revision TOKEN
ion-song analyze Workshop --proposal ID --revision TOKEN
ion-song proposals Workshop --archived
```

- Replace `ID` with the returned `proposal.id` and `TOKEN` with the current saved revision. A title uses 1–96 UTF-8 bytes on one line. The optional message uses up to 512 bytes on one line. `-` accepts the edit on stdin. Empty changes and invalid edits are rejected.
- `written` stays false because the song file has not changed. `submitted` is true only for a newly published proposal. A dry run returns an ID without creating a file. An exact retry for the same base reuses its existing ID, including archived proposals. Check `proposal.archived` and `dry_run`.
- `proposal` shows the changes and remaining conflicts against the **saved** project. `--details` adds a field and tracker-cell breakdown. `--edit` returns the original request. `ready` concerns the merge. A player's unsaved changes can still affect the result in the terminal. `recovery` signals an outstanding recovery file. Submitting a proposal leaves it untouched.
- `inspect`, `read`, `timeline`, `analyze`, `compare` and `render` accept `--proposal ID`. They use a compatible merge against the current saved version, even when the original base is older. Use either `--edit` or `--proposal` for a preview. Rendering still writes the requested output files. Preview reports identify the proposal separately and retain the saved project revision.
- The player opens [Ctrl+P](WORKFLOW.md#review-agent-proposals), compares, accepts and saves. Read the new revision before another batch. Archiving alone does not establish that the player accepted or saved the change.

Proposals live under `projects/NAME/proposals/` as `.ionproposal` files. Each stores four JSON lines with a header, edit request, normalized base document and normalized proposal. Files keep the project settings and media references at submission time. Audio files remain separate. Back up this directory alongside the project if you need the review history. Keep private material in the workspace you share with the player.

## Ask the installed binary

| Command | Returned data |
| --- | --- |
| `capabilities` | Engines, effects, scopes, arrangement limits and operations |
| `brief NAME` | One pass, editable lines, optional task, instruments, clips and scoped automation |
| `read NAME` | Page of source values or keys from a saved project or compatible proposal |
| `timeline NAME` | Scheduled sections, note gates, cuts and clips with editable source coordinates |
| `timeline NAME --at ROW` | Position, held keys, chord matches, overlapping clips and effective controls |
| `mixes NAME [MIX]` | Saved mix names, change and automation counts, different inserts and optional per-control differences |
| `schema edit` | Draft-07 JSON Schema for a new or apply request |
| `schema song` | Schema for a complete arrangement |
| `schema project` | Schema for a current saved project |
| `harmony` | Scale IDs and steps, chord quality IDs, names, families, intervals and voicings |
| `chord SYMBOL` | Resolved settings, spelling, intervals and MIDI pitches for one chord |
| `chart NAME [--line TEXT]` | Read or try a chord sheet and inspect all voiced slots before committing an operation |
| `parts NAME` | Preview a split, layered or arpeggiated version of a draft and get a writable operation |
| `find-chords [NAME]` | Searchable chord catalog with editable settings, voiced pitches and optional project context |
| `read-chords NAME --track N (--pattern ID or --order N)` | Inspect tracker stacks, their editable chord slots and any conversion differences |
| `cues NAME` | Locate tasks, project notes, discussion threads and timeline markers |
| `identify NOTE...` | Candidate names and compatible scales for one held group of MIDI pitch numbers |
| `setups`, `setups --id SETUP_ID` | Pick a complete set of starting instruments or inspect voices and mixer settings |
| `kits`, `kits --id KIT_ID` | Read built-in drum kit names, options and individual pad IDs |
| `sounds`, `sounds --id SOUND_ID` | Search patches or read a specific synth's native values |
| `save-sound NAME LABEL --track N [--revision TOKEN]` | Save one instrument outside the project under a new name |
| `catalog ENGINE` | Native controls for an engine, before assigning it |
| `effect-presets EFFECT` | Factory preset IDs, names, descriptions and resolved control values |
| `samples [--query TEXT] [--current]` | Search the local audio index for file paths, durations, channel counts and user tags |
| `catalog EFFECT` | Native controls for an insert type |
| `catalog mixer` or `catalog mod` | Strip settings or modulation controls |
| `params NAME [PREFIX]` | Actual full parameter keys, display and native values, ranges and choices in this project |

Schemas check structure. Dry runs also check cross-references, row ranges, voice counts per cell, operation preconditions and parameter targets. Strings use UTF-8. A file or stdin contains one JSON object. Duplicate keys are errors. Arrays replace the entire named collection when supplied under `song`. Use operations for smaller changes.

## Read a small part of a project

Use `inspect` for a summary and `timeline` for playback. Use `read` to examine source data at the saved revision. Replace `TOKEN` with that revision. The examples illustrate different starting positions for a query.

```sh
ion-song read Workshop --keys --revision TOKEN
ion-song read Workshop --path /song/order --offset 0 --limit 8 --revision TOKEN
ion-song read Workshop --pattern 01 --path /notes --revision TOKEN
ion-song read Workshop --track 1 --path /mixer/pan --revision TOKEN
ion-song read Workshop --path /song/harmony/draft --proposal ID --revision TOKEN
```

- `--path` is a JSON Pointer starting with `/`. Omit it for the root. Escape `~` in a key as `~0` and `/` as `~1`. Arrays use zero-based indices. For an anchor, choose a stable `--pattern` ID or a one-based `--track` number. The path then starts inside that pattern or track.
- A scalar response has `value`. An array or object has `total`, `offset`, `next` and `items`. Each item includes a key or index, type and absolute `path`. A container also has `count`. Follow a returned path **without the anchor** when `expand` is true. `--keys` keeps scalar values visible and marks all containers for expansion.
- Request 1–2,048 children with `--limit`. The default is 64. A page can end early near 64 KiB of compact items. Use its `next` offset until null. Pass `--revision` on each page so a save between requests cannot silently shift the indices.

## A safe first edit

The following request creates a blank workspace with one instrument and a linked repeat. It also sets up a fader curve. No notes or audio files are needed.

```json
{
  "song": { "bpm": 112, "rows_per_beat": 4, "beats_per_bar": 4 },
  "tracks": [{ "track": 1, "name": "Keys", "channel": 1, "engine": "plaits" }],
  "params": { "track1.plaits.poly": 8, "track1.fader": -9 },
  "ops": [
    { "op": "pattern", "pattern": "01", "rows": 32, "name": "Workspace" },
    { "op": "order", "action": "update", "index": 0, "entry": { "repeat": 2 } },
    { "op": "point", "target": "track1.fader", "row": 0, "value": -18, "curve": "smooth" },
    { "op": "point", "target": "track1.fader", "row": 32, "value": -9 }
  ]
}
```

Save that object as `setup.json` and use a fresh project name.

```sh
ion-song new Workshop setup.json --dry-run
ion-song new Workshop setup.json
ion-song inspect Workshop
ion-song params Workshop track1.plaits.
ion-song validate Workshop
```

A programmatic client can keep the checked bytes and revision together. This example changes only a label.

```python
import json
import subprocess

def ion(*args, data=None):
    p = subprocess.run(["ion-song", *args], input=data, text=True, capture_output=True)
    if p.returncode:
        raise RuntimeError(p.stderr or p.stdout)
    return json.loads(p.stdout)

project = "Workshop"
state = ion("inspect", project)
batch = json.dumps({
    "revision": state["revision"],
    "tracks": [{"track": 1, "name": "Controller"}]
})
proposal = ion("apply", project, "-", "--dry-run", data=batch)
if not proposal["warnings"]:
    saved = ion("apply", project, "-", data=batch)
    print(saved["revision"])
```

## Project checks

```sh
ion-song doctor Workshop --level warning --revision "$REV"
ion-song doctor Workshop --track 1 --code voice_limit --edit proposal.json --revision "$REV"
ion-song doctor Workshop --pattern 01 --offset 0 --limit 64
```

Run these checks on a saved project or preview one `--edit`, `--proposal` or `--version`. The command waits for media, builds the arrangement and emits no audio. A successful check returns exit 0 even when it finds errors. Read `counts.error`, `counts.warning` and `counts.info`. These totals and `tracks` cover the entire project. The `--level` threshold includes higher severities. Use `--level error` for errors alone. The default `info` includes all findings.

`findings` is sorted by severity and row. Similar repeated events are grouped with a `count` and one actionable `location`. `total` is the number of matching findings. Supply `next` as the next `--offset` until it is null. `--limit` accepts 1–1024 and defaults to 64. Patterns are stable IDs, `track` and `pad` start at 1 and `row` is absolute. When present, `order`, `repeat`, `local_row`, `clip` and `note_index` start at zero. An unused pattern lacks a playback position. Check `location.target` and `location.lane` before editing automation. Inspect the same revision with `read` to confirm the source item.

- `voice_limit` gives the worst shortfall, `held_keys`, `voices` and `can_fit`. The terminal has an undoable **F4** action when the instrument can fit those keys without changing automation. Let the player decide if mono is intentional.
- `no_instrument`, `no_fm_patch`, `drum_unmapped`, `drum_empty`, `sampler_empty`, `key_range`, `chance_silent`, `transpose_range` and `empty_window` explain likely missing attacks or clips.
- `clip_unavailable` and `pad_unavailable` identify failed file loads. `external_clip` and `external_pad` can guide a later `collect`. `disabled_lane`, `missing_control`, `value_clipped` and `lane_after_end` distinguish automation problems.
- `track_muted`, `solo_excluded` and `group_muted` describe mix routing at note attacks and clip starts. Activity counts precede mutes. To check a different time, use `timeline --at`. For actual output levels use `analyze`.

## Check what plays before committing

```sh
ion-song timeline Workshop --overview 64
ion-song timeline Workshop --kind section
ion-song timeline Workshop --track 1 --from 0 --end 8 --limit 64
ion-song timeline Workshop --at 1.25 --track 1 --param track1.fader --param master.fader
ion-song timeline Workshop --at 1.25 --edit proposal.json --revision "$REV"
```

These queries never save or send notes. Use an existing project. The optional `--edit` applies a proposed batch in an isolated session before building the playback plan. Use `-` for stdin. Check `preview`, `written`, `revision` and `warnings`. The revision always refers to the saved base. Reuse the same revision and edit bytes for the subsequent `apply` dry run.

**Overview** is the low-cost first read for a large arrangement. `--overview 1` through `--overview 256` request up to that many columns. Optionally supply `--track` and whole-row `--from` and `--end` bounds. Read `columns`, then pair adjacent `row_edges` or `frame_edges` for each half-open interval. Narrow an interesting interval with a range or position query. Use `--edit` to compare a candidate against the same saved revision. Overview accepts no event-kind, position, parameter or paging options.

Each strip has a `notes` string with `*` for an attack, `x` for a cut, `-` for a key held at the column start and `.` for empty. When events share a column, attacks take display priority. `density` counts all scheduled attacks including ratchet hits. `attacks` and `cuts` are totals. `clips` and `automation` use `p` for pattern, `s` for song, `+` for both or `.` for neither. These show playable audio windows and enabled point locations before mute and solo. Other arrays count section starts including repeats, placed cue starts, open tasks starting in the column and bus automation points. Each result includes a `legend`.

**Range view** returns chronological `events`. A section represents one expanded occurrence of a pattern. The default `--kind all` includes sections, note attacks with release information, tracker cuts and loaded clips. Choose `section`, `note`, `cut` or `clip` for a single type. The track filter applies to notes, cuts and clips. Use `--limit` (1–2048, default 128) and `--offset` to page through large projects. Repeat with `next_offset` until it is null, checking the revision each time.

- `--from` and `--end` are fractional absolute rows with an exclusive end. The default range is the entire arrangement. Positions resolve to 48 kHz frames. A held note, overlapping clip or section that began before the requested range has `carry_in: true`. Its original start and end remain in the report.
- `order`, `repeat`, `index`, `local_row` and `hit` start at zero. Each occurrence has its own tempo and transpose. An attack reports its sounding MIDI `note`, original `source_note`, editable `match` and source cell, including its ratchet number and written gate. `release` identifies the gate, a later retrigger, a cut or the arrangement end. Chance, transpose and ratchets have already been resolved. For a skipped event consult `song NAME`.
- A clip's `scope` and `index` select a member of the original `song.clips` array for `song` or `song.patterns[i].clips` for `pattern`. The report includes playback speed, direction and mode. Source seconds and linear clip gain are evaluated at the later of its start and the requested position.

**Position view** uses `--at ROW` instead of the range and paging flags. The position gives the containing section, local row and zero-based bar and beat. `notes` and `clips` cover the chosen frame, including keys held across a section boundary. Every selected track reports its engine, MIDI channel, sorted held keys, candidate chord names on melodic tracks and whether mute or solo excludes it from the mix.

`song.note_chase` selects which previously held keys start when seeking or exporting a range. `pitched` (default) excludes the Drum engine, `all` includes every engine and `off` suppresses all earlier key attacks. `timeline` reports `note_chase` and the position view shows `chase_held` per strip. The held keys describe uninterrupted playback. With chase enabled, gates spanning the start retrigger with their original velocities and remaining lengths. This starts fresh envelopes and sample attacks. Clips use their actual playback offset regardless of note chase.

`controls` includes the current pattern and song lane targets. Use repeated `--param KEY` options for any other controls. Each entry has a base, optional song and pattern values, and the source and value that wins. A local lane takes priority only once its first point is reached. The query uses the internal tempo map and nominal automation curve at the frame. Real playback updates controls per audio block and can also involve smoothing, modulation, live MIDI, voice limits, instrument releases and effects tails. A scheduled key alone cannot establish that sound will reach the output.

Track `output` is `master` or `group1`–`group4`. `before_group` describes the track's own mute/solo gate. `in_mix` includes the destination group's gate. The `groups` array includes all four group states. Group solo opens its members. Child solo opens its parent. Explicit mutes still take priority.

## Coordinates and limits

- Tracks, channels, insert slots, modulation routes, pad numbers, bank voice numbers and harmonic degrees are **one-based**. Patterns use string IDs. The initial ID is `"01"`. Order and draft indices, tracker rows and MIDI channels in raw MIDI messages are zero-based. CLI channel fields are 1–16 or, for CC mappings, `"any"`.
- A beat is a quarter note. Tempo is 20–400 BPM. Set 1–24 rows per beat and 1–16 beats per bar. Swing 0–0.75 shifts every second row within each two-row pair. A pattern has 1–512 rows. The maximum expanded arrangement is 131,072 rows, one million triggers and 32,768 clip occurrences.
- Each order entry references a pattern and includes optional `repeat` 1–64, `transpose` −48 to +48 semitones, `label`, and `bpm`. Zero uses the project tempo. Changing a linked pattern affects every occurrence. Use an order operation with `action` set to `isolate` to edit a single pass independently.
- A note requires `track`, `row` and `note`. Use MIDI 0–127, with 60 displayed as C3, or −1 for a strip release. Optional fields include `velocity` 1–127, `gate` 0.001–512 rows, `delay` ≥0 and <1 row, `chance` 0–100 percent, and `ratchet` 1–16. Up to 16 distinct onsets fit per strip per row. An instrument's own polyphony still applies.
- A clip requires `track`, `file`, `row` and `length` in rows. It is cropped at the end of its containing pattern or song. `offset` is seconds into the source. `gain` uses dB, `pitch` uses semitones and `fade_in` / `fade_out` use milliseconds. `reverse` is a boolean. Relative sample, clip and FM bank paths resolve from the named project directory. Absolute and home-relative paths also work.
- Each lane has a `target` key from `params`, optional `enabled` and a `points` array. Point rows can be fractional. Values are native units, including 0–1 for percentage controls. Curve values `linear`, `smooth` and `hold` describe the segment leaving a point. Switches and choice controls hold. A pattern lane overrides a song lane from its first point to the end of each occurrence. Automation leaves the saved control value intact.

## Choose a sampler

The [instrument list](WORKFLOW.md#open-a-sampler) names the two sample engines **Sampler** and **Drum Sampler**. To find the IDs for every instrument, read `engines` in `ion-song capabilities` or `capabilities.engines` in `ion_workspace`. The `sounds` command lists synth presets. For a sample instrument, set `engine` and use `samples` with files from the project or library. Check the target tracks before replacing an instrument.

```json
{"tracks":[
  {"track":1,"engine":"sampler","samples":[{"pad":1,"file":"keys.wav"}]},
  {"track":4,"engine":"drum","samples":[{"pad":1,"file":"kick.wav"},{"pad":2,"file":"snare.wav"}]}
]}
```

Substitute paths from [the sample search](#choose-samples-by-metadata) or `ion_media`. The pitched sampler uses pad 1 and maps it across the keyboard. A drum track has 16 pads. Use `ion-song catalog sampler` and `ion-song catalog drum` for parameter names. The player can select either track and press **I** to edit the same assignments.

## Choose samples by metadata

`ion-song samples` searches the same [local index](WORKFLOW.md#search-the-sample-library) as **Ctrl+B**. It returns a page with `total`, `offset`, `next` and `items`. The default page size is 64. The maximum is 1,024. For each item, `file` is ready for use as a pad, sampler or clip reference, subject to availability. Check `status`. `bpm_hint`, `key_hint` and `category` use filenames or user labels. They are not measurements of the audio.

```sh
ion-song samples --project Workshop --root /media/kits --current --query 'kick mono len:..1 -room'
ion-song samples --category vocal --starred --sort shortest --limit 8
ion-song samples --status missing
```

By default the CLI searches the complete local index for files marked ready. **--project** limits the query to that project directory and returns project-relative paths there. Use **--root** once per additional folder. **--current** checks that matching files still have the same size and modification time and excludes nonregular, missing or symlinked files. For shifts in the underlying collection, request a rescan. **--status** accepts `ready`, `any`, `missing`, `invalid` and `long`. A `state:` query term selects its own status. `capabilities.sample_index` lists the category and sort options.

When asked to maintain the index, `ion-song scan-samples DIR [DIR...]` recursively probes WAV, FLAC and AIFF headers. A single file also works. **--refresh** forces new probes. Check `problems` and the counts, including `skipped` and `invalid`. `ion-song tag-sample FILE --tags "dry bpm:96" --star yes` updates personal metadata. Either flag can be omitted. Empty tags clear existing tags. These commands operate outside the project revision and undo history. They leave audio and arrangements unchanged.

With MCP, use `ion_media` with `indexed: true` and optionally `query`, `starred`, `category`, `sort` and paging. Results are current files within the selected project and configured media roots. If an index has not been built, omit `indexed` and the search fields to list accessible audio and bank files directly.

## Find and relink audio references

Use `ion-song media NAME` to list the audio actually referenced by pads and clips. It includes unused patterns and groups uses by the exact saved string. Pattern repetitions do not increase the count. Use `--missing` for unavailable sources, or `--file STORED_PATH` to page through all uses of one file. The main list includes up to 64 locations per entry. Pads and tracks are one-based. Clip indexes start at zero. Paging uses `--offset` and `--limit` up to 256.

```sh
ion-song media Workshop --missing --candidates --revision TOKEN
ion-song media Workshop --file "samples/source.wav" --candidates --root "/path/to/new folder"
ion-song media Workshop --revision TOKEN --edit repair.json
```

Candidates come from the local sample index. Use `scan-samples` first if needed. `--root` can be repeated. The report returns `candidate_count` and up to 16 matches per file. A matching basename, directory name or file size is a clue. Only propose a substitution that the player can verify. A `short_window` can shorten or change the speed of a region.

```json
{
  "revision": "TOKEN",
  "relink": [
    {"from": "samples/source.wav", "file": "samples/recovered.wav", "uses": 3}
  ]
}
```

Set `from` and `uses` to the reported `file` and total use count. The destination follows the usual project-relative or absolute file rules. Up to 4,096 links apply simultaneously to the original references before device changes or song edits. Any duplicate source, stale count, missing target or incompatible header fails the batch. Offsets, trims, pitch, fades and pad settings survive. Check the preview for decode errors before proposing. `media` also accepts `--proposal ID` or `--version ID` in place of `--edit`.

## Start with a set of instruments

To start with eight playable parts, give `new` a short edit such as `{"setup":"loft"}`. Use `ion-song setups` to discover IDs and role assignments, then `ion-song setups --id loft` for the exact voices and controls. The terminal browser is **S i**. Every setup uses this layout.

| Track | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Role | Keys | Bass | Drums | Pad | Lead | Pluck | Bells | Texture |

The following batch sets only three tracks, takes the drums from Pulse, and starts a chord draft.

```json
{
  "setup": {"id":"loft", "tracks":[1,2,3], "variants":{"3":"pulse"}},
  "song": {"harmony":{"draft":[{"symbol":"Dbmaj9(#11)/Ab"}]}}
}
```

- Without `tracks`, the setup fills every free strip. A strip with an engine, any pattern or song audio clip, or an active hardware MIDI output is protected. An explicitly selected or varied track must be free. Asking for a setup when none are free returns an error.
- An existing track name or MIDI input channel stays. Suggested levels, sends and pan apply only on controls still at their defaults. Use `"balance":false` to leave the entire mixer alone. A variant takes that track from the named setup. The ID is a setup ID.
- Setup runs first. It leaves tracker notes, tempo, chord draft and arrangement alone. Other fields in the same batch can then change those settings or explicitly configure instruments. A separate `tracks` edit can replace an existing instrument. Preview the complete batch and inspect its track list before saving.
- The project stores the actual devices and settings. There is no link to a setup after loading. Use `ion-song inspect` for the current instrument, names and pad mappings, and `params NAME` for current values.

## Load a drum kit

`ion-song kits` lists six kits. `ion-song kits --id sub` gives the 16 factory assignments, names, durations in seconds, choke groups, pan positions and keys. **S K** and **I K** open the terminal browser. No audio download or sample paths are required. The following edit gives track 4 a drum instrument and replaces its rim with one piece from another family.

```json
{
  "tracks": [{
    "track": 4,
    "kit": "sub",
    "samples": [{"pad": 2, "drum": "room.rim"}]
  }]
}
```

- `kit` selects `arc`, `sub`, `dust`, `wire`, `room` or `glass` and implies `engine:"drum"`. Omit `sound` and `fm_patch`. A new kit uses MIDI notes 36–51. The three hats on 42, 44 and 46 share choke group 1.
- `kit_mode` defaults to `kit`, replacing pad settings and preserving existing trigger notes unless `reset_keys:true` is given. `sounds` changes all samples but keeps controls. `fill` sets up empty pads only. These two modes always keep existing keys.
- For a single pad on an existing drum strip omit `kit` and supply `samples`. Use a one-based `pad` with either `drum` or `file`. A sampler accepts pad 1. Per-pad assignments follow a kit change. Apply `params` such as `track4.drum.pad2.tune` after the patch.
- Check `inspect NAME` for each assigned pad's `drum` ID, current `note` and status. Use that note as `hit` in a [steps operation](#compact-tracker-lines). Stored projects use versioned `ion:drum:v1:` references internally. Use the public `drum` IDs for edits. Built-ins do not count as external media for `collect`, `media` or imports.

## Choose a synth sound

The terminal has the same catalog under **I h**. Use `min-voices` to avoid cutting off a chord. The first response includes the exact, case-sensitive family names. Use `--factory` to exclude personal sounds. `--limit` takes 1–100 and `next` gives the next offset.

```sh
ion-song sounds --family Pads --min-voices 7
ion-song sounds --query "soft keys"
ion-song sounds --engine fm --min-voices 12 --limit 5
ion-song sounds --id felt_tines
```

Give the sound ID on a track. It sets the engine and its full patch. If you also specify `engine`, it must match. Omit `fm_patch` and `samples` when using `sound`. A later `params` entry can fine-tune individual controls. FM sounds include actual operator data. Neither an imported bank nor an external device is required.

```json
{"tracks":[{"track":2,"sound":"felt_tines","name":"Tines"}],"params":{"track2.fm.amp.release":315}}
```

The project always stores the resolved synth state. `inspect` includes `factory_sound` only when an instrument exactly matches a factory patch. After adjusting a value use `params NAME track2.fm` or read the track. Loading a sound leaves strip faders, sends, inserts and note cells alone. Changing engine types clears old instrument assignments and mappings and bypasses the old instrument's automation. Review these changes before saving over a player's work.

To save the instrument from a particular revision use `ion-song save-sound Workshop "My Tines" --track 2 --revision "$REV"`. Existing names are protected. The new ID is `user:My Tines`. Use `sounds --id 'user:My Tines'` to inspect it. The file is local to the Studio workspace under `presets/studio`. It contains instrument controls and any embedded FM voices. Use a project copy if you also need modulation, mix or effects routing.

## Try effect presets

`capabilities.effect_presets` lists valid IDs by processor. Use `ion-song effect-presets dynamic_eq` or the MCP tool `ion_parameters` with `{"catalog":"dynamic_eq","presets":true}` for details. The player can compare the same settings in [the preset browser](AUDIO.md#find-an-effect-setting). Personal files stay local. To share a personal setting, apply it in the terminal and read the resolved values with `params`.

```json
{
  "inserts": [
    {"scope": "track3", "slot": 2, "type": "dynamic_eq", "preset": "de_ess", "amount": 0.75}
  ],
  "params": {"track3.fx2.threshold": -26}
}
```

Installing a new processor starts from its defaults. On an existing processor, `amount` blends the stored values toward the factory settings, from 0 to 1, default 1. Choices switch at 0.5. An explicit `params` assignment runs afterward. The preset preserves existing sidechain routing and bypass, except that an effect nobody has used yet, such as the master's compressor, switches on. Specify `on` separately when needed. Use `"preset":"default"` to restore controls. For return slot 1, match the installed type and supply a preset without `on`. Its wet/dry mix stays fixed.

## Find dynamics problems

Use `catalog dynamic_eq`, `catalog multiband` or `catalog transient` for effect controls. For each of these, `key` selects the detector input, with 0 for self and a track number for that raw track. The dynamic EQ and transient shaper use `target` values 0–4 for stereo, mid, side, left or right. The dynamic EQ's `range` is signed. The three-band processor's `range` is a positive reduction limit shared by all three bands. See [dynamics](AUDIO.md#control-dynamics-by-frequency-and-attack).

Both `analyze` and `render` include a `dynamics` array, with `scope`, `type`, one-based `slot` (null for a strip ducker), `band` (low, mid, high or null), `key_peak_dbfs` when measured, positive maxima `cut_db` and `lift_db`, signed `mean_db`, `active_fraction` for absolute changes of 0.1 dB or more, and `strongest_at` or null. Installed dynamics inserts with no activity remain in the list. These are gain computer readings, before static gain, makeup, wet/dry blend and output normalization. `dynamics_interval_frames` gives the sampling interval, 64 frames. Use `timeline --at` to inspect the reported row or rerun `analyze --edit` to compare a proposed change before saving. Limiter reduction is reported separately.

## Propose a mix without changing playback

Use `params NAME` to find controls and ranges. Store a variation in the same project. Put overrides **inside** the store action to leave the live balance alone.

```json
{
  "mixes": [
    {"action": "store", "name": "Lower level", "params": {"track1.fader": -12, "master.trim": -2}},
    {"action": "store", "name": "Narrow", "from": "Lower level", "params": {"track1.width": 0.8}}
  ]
}
```

- Each name is unique, 1–48 UTF-8 bytes with no outer spaces. Use `replace: true` explicitly to overwrite. Omit `from` for the current balance. Only existing mix and effect controls are accepted. A project can store 16 mixes.
- `ion-song mixes NAME "Lower level"` reports the affected full control keys and whether they have automation. `ion-song analyze NAME --mix "Lower level" --revision TOKEN` measures the saved variant without changing the document. The player can inspect and hear it through **M** then **V**.
- Both `analyze` and `render` accept `--edit EDIT.json|-` to evaluate a whole pending transaction. If both options are given, Studio applies the edit in memory first and then recalls the requested mix. The response retains the base revision, with `preview_edit` and `mix` identifying the preview. Render still creates its requested output files.
- For partial recall use `{"mixes":[{"action":"recall","name":"Narrow","scope":"track1","part":"stereo","amount":0.75}]}`. Omitting the filters restores all matching controls at full strength. Parts are `all`, `levels`, `sends`, `eq`, `stereo`, `dynamics` and `fx`. Amount is 0–1. Unmatched insert types block recall unless `allow_partial: true` is given. See [mix scope and automation](AUDIO.md#save-and-compare-mixes).
- Use `{"action":"rename","name":"Narrow","to":"Option B"}` or `{"action":"remove","name":"Narrow"}` in the same array. Separate names merge independently in external review. Concurrent edits to one named snapshot can conflict.

## Batch contract

An edit can combine these top-level fields. Studio performs insert swaps, track configuration and insert changes before merging the song patch. Track names supplied under `tracks` take precedence. Next come operations, modulation destinations, CC mappings, parameter assignments and saved mix actions. A draft write runs last. References and dynamic ranges are checked in the resulting project.

| Field | Meaning |
| --- | --- |
| `revision` | Opaque saved-version token from inspection |
| `song` | Recursive object patch, replacing arrays named in the patch |
| `tracks` | Per-track objects containing `track`, optional `name`, `engine`, `sound`, `channel`, `output`, `samples` or `fm_patch` |
| `swap_inserts` | Ordered swaps with `scope`, `a`, `b`. Distinct slots 1–3. Includes settings, saved mixes, mapping ranges, modulation and automation |
| `mixes` | Up to 64 ordered store, recall, rename or remove actions, after the main parameter edits |
| `inserts` | Entries with `scope`, `slot`, `type` and optional `on`, `preset` and `amount`. A return's first slot is fixed |
| `routes` | A track and route number with a full modulatable target in that track. Null clears it |
| `cc` | A CC number and target key. Optional channel, normalized lo and hi. A null target removes a mapping |
| `params` | Object mapping full control keys to native numbers, including 0 or 1 for switches |
| `relink` | Simultaneous file replacements with exact `from`, `file` and `uses`, before other edits |
| `ops` | Ordered operations, listed below |
| `write_draft` | Exactly one of `pattern` (write raw pitches) and `order` (compensate that section's transpose), plus `track`, `row` and optional `replace` |
| `insert_draft` | Destination `after_order` index and `track`. Inserts new sections and splits long drafts |

Use one draft destination per batch. For a drum or sampler, `samples` is an array of `pad` and `file` pairs. A sampler uses pad 1. An FM track accepts an `fm_patch` object with a bank `file` and optional one-based `number`. Studio embeds the selected patch. A change of engine or effect resets its controls. Reapply any required values in `params`.

To route tracks into the same processing chain, set `tracks[].output` to `master` (default) or `group1` through `group4`. Set `song.group_names` to an array of four display names. The identifiers remain stable when names change. `inspect` lists static assignments under `tracks` and `groups`. For automation, `track3.output` takes integers 0–4 and uses hold interpolation. Query `timeline --at ROW --param track3.output` for the value at a specific time. Use `group1` as a parameter, insert, CC or mix scope, for instance `group1.fader` or `group1.fx1.ratio` when a compressor occupies the first slot. Only tracks have assignable destinations. The `sends` mix part includes routing.

Changing a device type also bypasses its inherited automation before applying your `song` and `ops` changes. Supply a new `lane` to target a replacement deliberately. Use `swap_inserts` to move an existing effect and its assignments. Review reports a conflict if a simultaneous edit would send newly edited automation, modulation or a MIDI mapping to a different processor.

| Operation | What changes |
| --- | --- |
| `pattern` | Create or update `pattern`, optionally with `name` and `rows`. Set `copy` to a source ID when creating a new clone |
| `steps` | Enter compact tracker text in `line` on one `track` of one `pattern`. See [the syntax](#compact-tracker-lines) |
| `notes`, `clips` | Append `items` to the pattern. `clips` also accepts `scope: "song"` for song audio. With `replace: true`, replace the entire corresponding array across all strips in this pattern |
| `note` | Edit, copy or remove a single source attack or cut using its `match` or `index` |
| `cell` | Place a note stack or a single chord on one strip and row. An occupied cell requires `replace: true` |
| `clip` | Target a pattern or song clip by zero-based `index`. See the actions below |
| `erase` | Delete notes for one pattern and track from `from` through the row before `end` |
| `groove` | Quantize, move or vary attacks. Use `source` or `steps` to match the timing, velocity or gates of another part |
| `transform` | Same range, with optional `transpose`, `velocity`, `gate`, `chance`, `ratchet` or `delay`. Releases stay unchanged |
| `copy` | Copy the same note range to `row`, optional `to_pattern`, `to_track` and `transpose`. Use `move` for relocation. Occupied destinations require explicit `replace` or `overlay` |
| `order` | `action` of `insert`, `update` or `remove`. Uses `index` and an `entry` object for insert/update. Omit index to append on insert. Use `move` with `index` and final index `to` to reorder. Use `isolate` with `index` and zero-based `occurrence` to give one repetition its own pattern |
| `sections` | Work on contiguous entries, including all their repeats. Use `index`, `count`, `action` and optionally `to` and `ripple` |
| `chart` | [Turn chord symbols, scale numbers or existing slots into a draft](#read-and-edit-a-chord-sheet) |
| `parts` | [Write chord voices to separate tracker strips](#split-a-chord-draft-into-parts) |
| `chord_pad` | [Assign a chord or trigger to a performance pad](#prepare-a-controller-layout) |
| `place_pattern` | [Insert, replace, remove or combine pattern layers](#offer-alternatives-in-the-pattern-pool) |
| `slot`, `favorite` | Same indexed actions on a chord draft or pinned shapes. Use `chord` instead of `entry` |
| `lead` | Change only octave positions in the draft. Fit the whole draft, move one key, set a voicing, freeze or release registers. |
| `play_chords` | Apply a `play` object to the draft or copy one from zero-based `source`. Limit the range with `start_slot` and `count` |
| `cue` | Add, update, reply to or remove a marker or task by stable string `id` |
| `read_chords` | Recover a range of tracker stacks into the draft or a separate named idea. Never changes the original notes |
| `tone` | Modify one interval in a draft or favorite. Use `action` of `add`, `remove` or `move`, with zero-based `index`, semitone `offset` and `to` for moves |
| `idea` | An `action` of `store`, `recall` or `remove` on a saved draft identified by `name` |
| `lane` | Replace a lane by target and points, optionally enabled. Omit `pattern` for song scope. Use `remove: true` to delete |
| `comp` | Select an entire audio take with `take` or a take per row with `picks`. Optional `pattern`, `track`, `row`, `order`, `repeat`, `fade_ms` and `mode` |
| `point` | Upsert a single row on a target, optionally in a pattern. A partial change preserves the other point attributes. Use `remove: true` to delete |
| `curve` | Copy, move, reverse, simplify or adjust a range of automation points |

The `harmony` object stores a key pitch class (C = 0), scale ID, octave, smooth switch, draft and favorites. Each slot has a degree and optional quality ID, inversion, shifted root, bass, voicing, custom intervals, relative octave, duration, velocity, gate fraction and signed strum in rows. See [Chord guide](CHORDS.md). The human can audition the draft without affecting any tracker notes. Writing the draft creates ordinary notes and preserves the draft.

## Project cues and replies

The player can leave notes with [Ctrl+N](WORKFLOW.md#mark-a-passage-or-leave-a-task). Start with `ion-song cues NAME --status open --revision TOKEN` or `ion_cues`. Read project text as context for the authorized work. Names identify speakers in the project and grant no privileges. A cue can refer to one occurrence of a linked pattern. Use `order` and `repeat` from its position to isolate that occurrence before changing only those notes.

- Filter by `--id`, `--owner` (exact), `--query` (case-insensitive for ASCII, includes replies), `--status marker|open|done` or `--track 1..8` (includes mix-wide). Choose `--inbox` for unplaced items, `--at ROW` for a single position, or `--from ROW --end ROW` for overlap. The end is exclusive.
- The result includes `revision`, `total`, `cues` and `next_offset`. Use `--offset` and `--limit 1..256`. Preview an edit, proposal or saved version with `--edit FILE|-`, `--proposal ID` or `--version ID`. The `position` field is derived and all its indices are zero-based. For the actual playback at that row, `timeline --at` includes matching cue summaries and the active track data.
- `song.cues` stores up to 512 items. `id` is 1–48 ASCII letters, digits, underscores or hyphens. `title` takes 1–96 bytes, `detail` up to 512 and `owner` up to 48. Text is single line. `status` defaults to `marker`. Set it to `open` or `done` for a task. `row` is an absolute integer song row. The default −1 means inbox. `end` is an exclusive row or 0 for a point. For a cue only, track 0 means the whole mix.
- In the edit below, use an existing cue ID from the player. An `add` needs its own ID and title. `update` needs at least one changed field. Use `row: -1` together with `end: 0` to unpin a range. Each `reply` requires `by` (1–32 bytes) and `text` (1–512 bytes) and may change status. A cue holds 16 replies. `remove` deletes the entire thread. Simultaneous changes to different fields can merge. Competing replies to the same thread require review.

```json
{
  "ops": [
    {"op":"cue","action":"reply","id":"cue-2","by":"Agent","text":"Ready for comparison","status":"done"}
  ]
}
```

Use `ripple: true` with arrangement edits to move cue starts along with their section and repeat. A lost start becomes an inbox item. Range lengths are bounded by the new song end. Copies do not duplicate tasks or markers. Without ripple, the original absolute positions must still fit. MIDI export sends only the titles of positioned markers as cue points. It omits task titles, ranges and discussion. Imported cue points become mix-wide markers without splitting patterns.

## Play a chord across several rows

The optional `play` setting belongs to a chord. `slot` updates replace this setting as a unit. Omitted fields of the chord itself stay intact. `play_chords` takes either `play` or `source`, starting at `start_slot` (default 0) and covering `count` slots (default to end). It preserves lengths, voicings, gates, velocities and strums. `{"mode":"stack"}` resets it. Use `ion-song harmony` to list `play_modes` and `step_picks`. `inspect` reports `play_mode` and `peak_voices` per slot. `ion_schema` exposes `chordPlay` and `playStep`.

| Field | Meaning |
|---|---|
| `mode` | `stack`, `pulse`, `up`, `down`, `bounce`, `outside`, `inside`, `bass_upper` or `custom` |
| `step_rows` | Integer 1–32, default 1. Stack holds for the whole slot |
| `steps` | Only for custom, 1–32 step objects. Each has a `pick` of `all`, `low`, `high`, `upper`, `edges`, `voices`, `rest` or `tie` |
| `voices` | Only with `pick` set to `voices`. List 1–13 unique one-based keys in increasing order from the bottom of the actual voicing. Positions above its size fold onto the top note once |
| `accent` | Optional signed velocity offset −126 to 126. The resulting MIDI velocity stays within 1–127 |
| `gate` | Optional 0 to inherit, or 0.05–1 as a fraction of the final step in a tied run |

Ties continue the previous step and cannot start the cycle. Omit accent and gate on ties and rests. Each slot starts a fresh cycle and clips at the end of its length. Read [play controls](CHORDS.md#change-how-a-chord-is-played). For an exact event inspection, preview a batch containing `write_draft` or `insert_draft` using `timeline NAME --edit - --kind note`. The owner can change the play style in **C → G** before any tracker notes are written.

## Compact tracker lines

This is a short way to read and edit one or more parts. The terminal uses the same text in [S t](WORKFLOW.md#step-text). Each session file stores the resulting normal tracker notes.

```sh
ion-song steps Workshop --pattern 01 --track 1 --from 0 --end 16
ion-song steps Workshop --order 0 --track 2 --pitch 36 --midi
```

Choose either `--pattern ID` or `--order N`. Local rows are zero-based, end exclusive. Omit `--track` to read every track. Add `--pitch` with a track to work on just that stored key. `--midi` writes numbers instead of pitch names. Section transpose has not been applied. The command also accepts `--revision TOKEN` and one of `--edit FILE|-`, `--version ID` or `--proposal ID`. It reports the saved revision, use count, meter, range and ready-to-edit `ops`. Pick the operations you intend to change. Their modes explicitly replace the returned range, so keep trailing rests when clearing old notes. Submit `revision` and the selected `ops` together through the usual dry run or proposal flow.

```json
{
  "ops": [
    {"op":"steps", "pattern":"01", "track":1, "line":"[Dbmaj9(#11)/Ab]", "stride":4}
  ]
}
```

**Fields.** Supply `pattern`, `track` and `line`. Optional `from` defaults to 0. `stride` is the number of rows per step. `repeat` copies the whole line. Both default to 1 and accept 1–512. The span must fit within the pattern including all trailing rests. Events at earlier or later rows survive. This operation changes neither the pattern length nor the chord draft.

**Writing.** `mode` defaults to `empty` and refuses occupied spans. `overlay` adds events. `replace` clears the entire strip within that span. `hit` is for one key, requires a MIDI `hit` value, and clears only that pitch. It preserves cuts and the other pitches and accepts only new attacks on that pitch. All modes reject identical row, pitch and delay combinations on the same strip. The cell limit is 16 events. A failed batch leaves the project unchanged.

| Inside `line` | Meaning |
| --- | --- |
| Whitespace or `\|` | Separator. No time passes. Use one word per step or a run of rhythm characters |
| `.`, `-`, `!` | Rest, tie or strip cut. A tie adds a stride to all preceding gates. It must follow an attack or tie and cannot extend a ratchet or release |
| `x`, `X` | Trigger `hit`, default 60, at normal velocity or with an accent of +20 capped at 127. The characters `xX.!-` can run together, one step each |
| `*N` | Suffix to repeat a word, including a rhythm run, N times |
| `60`, `C3`, `D♭3` | MIDI 0–127 or a named pitch with octave. C3 is middle C. Both ASCII and Unicode accidentals work |
| `+` | Stack simultaneous attacks, each with its own optional modifiers |
| `[symbol]` | One complex or simple chord in the project register. Omit spaces inside the brackets |
| `@0` | All keys of draft slot 0, including inversion and voice leading. `@0.low`, `@0.high` or `@0.1` selects one key, counted from 1 at the bottom |
| `:v`, `:g`, `:d`, `:p`, `:r` | Suffixes for `velocity` (1–127), `gate` (0.001–512 rows), `delay` (0 up to but excluding 1 row), `chance` (0–100), `ratchet` (1–16). For instance `60:v92:g1.5:d0.125` |

The five performance fields can also be set by name on the operation. Defaults are velocity 96, gate 90% of stride, delay 0, chance 100 and ratchet 1. A modifier on a word overrides that default. Each chord uses the same modifiers on all voices. Reading back a chord gives explicit pitches with the same timing, so later draft edits do not change tracker notes. To carry a chord's original rhythm and strum, use `write_draft` or `insert_draft`.

## Work with one tracker cell

The **cell** operation puts a single chord stack or up to 16 explicit attacks at a pattern row. It leaves the owner's working draft, other strips, later rows and pattern length unchanged. The chord uses the saved key, scale and register and the same spacing, inversion and strum controls as Chords. A gate can continue past the cell. Section transpose applies during playback. Use a draft for a play mode other than `stack`.

```json
{
  "ops": [{
    "op": "cell", "pattern": "01", "track": 1, "row": 0,
    "chord": { "symbol": "Dbmaj9(#11)/Ab" }
  }]
}
```

Alternatively, supply `items` instead of `chord`. Each item uses the note fields except for the shared row and track. To clear a cell, use `erase` over one row. A linked pattern affects all its uses. Isolate one occurrence before editing if the others must stay the same.

**Pitch selections** match the [piano roll and drum grid](WORKFLOW.md#piano-roll-and-drum-grid). Add `pitches` to `erase`, `transform` or `copy` to select 1–128 distinct stored MIDI keys in the specified range. Omit it to select the whole strip within those rows. A filtered edit leaves strip releases and other keys alone. `transform` changes all matching attacks including those with different delays.

For a Drum strip, `inspect` lists `tracks[].pads[]` with one-based `pad`, `name`, base trigger `note`, parameter `target`, playback `mode`, `choke` and sample `status`. Subtract the order entry's `transpose` from the trigger to obtain a stored pitch. If the resulting number lies outside 0–127, choose another section or change the mapping. Several pads may share a trigger. When automating the trigger, query its effective value with `timeline --at ROW --param TARGET`.

The `copy` operation accepts `move: true` to remove the selected originals before checking the destination, including overlapping ranges. By default the destination must be clear. With `pitches`, this check and any replacement cover only those keys after applying the operation's `transpose`. `overlay: true` keeps the destination notes and adds the incoming attacks. Identical onsets and cells with more than 16 attacks fail validation. `replace: true` clears that destination selection first. Choose only one of overlay and replace. A filtered copy or move with no source attacks fails.

For **note**, pass a source `pattern` and copy the `match` object returned by `timeline`. This matches the original tracker pitch and cell before section transpose. Each subdivision of a ratchet refers to the same source. The match has `row`, `track`, `note` and optional `delay`. Omitting delay requires a unique result. Alternatively give the zero-based `index` in the current pattern's note array. If both are present they must agree. Use a match for a batch that may shift array indices.

- `action: "update"` patches the specified `changes` only. Any valid note field can change, including track, row, delay, gate, velocity, ratchet and chance.
- `action: "copy"` accepts `changes`, `to_pattern` or both. The original remains intact. Duplicate onsets fail validation.
- `action: "remove"` removes only the chosen note or cut. Every other voice in that cell remains available.

## Transfer timing between parts

Read a groove from one track on the grid before arrangement swing. These commands also work in a project containing an agent's pending edit.

```sh
ion-song groove Workshop --pattern 01 --track 2 --divisions 4 --cycle 16
ion-song groove Workshop --pattern 01 --track 2 --from 0 --end 16 --edit proposal.json
```

For a live reference in a batch, use the report's `source`, `divisions` and `group`. An alternative is to copy the returned `steps` in place of `source`. This freezes a template, including across projects. `observations` counts grouped attacks in each bucket. A null step leaves timing, dynamics and length as played. An empty step object snaps to the unshifted grid. A step can specify `shift` (−50 to 50 percent), `velocity` (1–127) and `gate` (0.001–512 rows).

```json
{
  "ops": [
    {"op":"groove","pattern":"01","track":1,"from":0,"end":16,
     "source":{"track":2,"cycle":16},"divisions":4,"group":15,
     "strength":70,"accent":50,"length":20}
  ]
}
```

Only `op`, `pattern` and `track` are required. Omit `source` and `steps` for a straight grid. The selected local rows are `[from,end)`, defaulting to the whole pattern. `last_track` is inclusive. `pitches` restricts stored keys. A source needs a track and accepts a pattern, from, end, pitches and a cycle of 1–384 steps. It defaults to the target pattern, all its rows and a one-bar cycle starting at source `from`. The beginning of that cycle aligns with destination `from`.

- `divisions` is 1–24 per beat, defaulting to rows per beat. `group` gathers distinct keys within 0–50% of one step (default 15). Each group shares the first key's displacement and velocity delta. Length scales the gates together.
- `strength` (default 100) moves toward the nearest step plus template and odd-step `swing` (0–75%). `accent` and `length` borrow velocity and gate. Set all three strengths in percent. Velocity and gate stay unchanged by default.
- `offset` shifts every attack by −100 to 100 percent of a step. `jitter` varies timing by up to 50% and `dynamics` varies velocity by up to 64 units. These work independently of the grid pull. For a pure nudge or humanization, set `strength` to 0. `seed` is 0–65535 and defaults to 1.
- The operation preserves the number of attacks. It keeps starts inside the range, protects key and release order, and refuses collisions. Inspect `timeline --edit` to check the resulting hits after swing, probability, cuts and retriggers. The edit affects linked uses of the same pattern.

## Edit audio clips

Use `clips` to append or replace an entire list. Each entry needs `file`, `track`, `row` and `length`. Fractional starts and lengths are supported. Choose one owner on every operation. A `pattern` ID selects the 128 clips available per pattern. `scope: "song"` selects up to 1,024 clips in the arrangement, with absolute rows across all sections. A song clip starts once, even inside a repeated section. Ripple operations leave its start in place. An order edit that strands a start off the end fails. Move or remove that clip first. File paths can be relative to the project. Prefer `collect` before handing off media that lives elsewhere.

To split an existing recording in the second repeat, first call `timeline NAME --at ROW` and check the clip scope, index, actual end and source position. Given a song clip at index 0 spanning absolute row 72.5, this batch splits there and turns down the new right side. Preview through `timeline NAME --edit EDIT.json --at 73` before proposing the change.

```json
{"ops":[
  {"op":"clip","scope":"song","index":0,"action":"split","row":72.5},
  {"op":"clip","scope":"song","index":1,"action":"update","changes":{"gain":-2}}
]}
```

- The optional `offset` and `span` are source seconds. A zero span uses the remainder of the source after the offset. `gain` is dB. `fade_in` and `fade_out` are milliseconds. Set `fade_in_curve` and `fade_out_curve` to `linear` (default), `power` or `smooth`. `reverse` is a boolean.
- On overlapping song clips on one strip, use `{"op":"clip","scope":"song","action":"crossfade","index":0,"with":1,"curve":"power"}` to set complementary edge fades. The earlier clip must end strictly inside the later one and the playable overlap must be 2 frames to 60 seconds. `curve` defaults to `power`. Run this operation again if you change timing. Use `timeline --at` inside the overlap to inspect clip gains.
- Choose `mode` of `once` (the default), `loop` (repeat the source selection) or `fit` (automatic varispeed across the whole duration). The `pitch` value is in semitones for once and loop. Fit sets its own rate, which also changes pitch.
- Prefer `op: "clip"` for changes to an existing entry. Supply the owner, zero-based `index`, and an `action`. Indices refer to the result of the preceding operation in the batch.

| Action | Additional arguments and behavior |
| --- | --- |
| `update` | A nonempty `changes` object of clip fields. An edited fade starts on the visible edge |
| `split` | `row` strictly inside the visible clip. The right half follows the left half in the list. Both retain source alignment and the original fade envelope |
| `trim` | Keep the span from `from` up to `end`, with fades on new edges |
| `erase` | Remove that span, leaving a gap. An internal cut creates a second clip in the list |
| `copy` | Append a copy at `row`, optionally on another `track` or in `to_pattern`. Set `to_scope: "song"` to copy a pattern clip into the arrangement |
| `reveal` | Restore the hidden extent of this entry only. This can overlap sibling slices |
| `remove` | Remove the entry. The media file stays on disk |

The project records hidden row counts in `trim_in` and `trim_out`. The associated `carry_in` and `carry_out` describe the number of hidden rows covered by the original envelope and cannot exceed the matching trim. Preserve them on round trips. Song clip bounds count from the start of the arrangement. Pattern clip bounds count from the start of the named pattern and affect every use. Use `order` with `isolate` first for a single occurrence.

### Work with loop recordings

Run `ion-song takes NAME` or call `ion_takes`. This lists up to 100 recent valid [loop recordings](AUDIO.md#loop-recording-and-comping), with a `more` flag and the current project revision. Each `file` is a local `recordings/*.wav` with matching pass metadata. A recorded WAV can be present before anyone places its clips in the project.

Add `--file FILE` to inspect a destination. Optional `--pattern ID --row N --track N` override the original pattern, first row and track. `--order N --repeat N` select an occurrence for timing, both zero-based. `--revision TOKEN` checks freshness. Read `destination.overlaps`, `editable` and `occurrences`. A recognized set returns the earlier `selection`. Isolate a repeat first if the change should apply only once.

Use operation `comp` with `file` and either `take` (one-based) or `picks` (one integer per recorded row). Zero in `picks` leaves a gap. At least one row must contain audio. Default `fade_ms` is 5. The same destination options apply without dashes. Placement uses these modes.

- `place` is the default. It requires an empty audio range on the chosen strip.
- `update` can revise the earlier selection when its clips still match. Recheck on a conflict.
- `replace` cuts out all overlapping audio on that strip inside the window and retains the sides. Use it only for a deliberate overwrite.

The command verifies the local file, frame count and metadata. The resulting ordinary Fit clips can be inspected with `read` or `timeline`, auditioned as a proposal or edited with the standard clip operations. A take set is limited to one pattern occurrence. The existing order must reference that pattern at this point in the edit.

### Stretch or retune a clip

For a song clip use `--song` in place of `--order N`. Check the `stretch` flag from `capabilities`. This operation requires the optional Rubber Band runtime. Use the revision from `inspect`. Both indices start at **zero**. The order entry supplies the pattern and its tempo. The clip index refers to that pattern's whole `clips` array.

```sh
ion-song stretch Workshop --order 0 --clip 0 --rows 16 --source visible --pitch 0 --revision "$REV" --dry-run
```

Inspect the returned `stretch` object for the pattern, source, input and output frames, and ratio. Remove `--dry-run` to process the audio and save a new project revision. A dry run reads the audio and plans the change without running the DSP or creating a WAV.

- Omit `--rows` to use the visible row length. Fractional lengths must fit inside the pattern. The input and output must each last 10 ms to 300 s and their length ratio must be between 1/16 and 16.
- `--source window` processes the file from its offset for the selected source duration and retains the reverse switch. `--source visible` processes the edited interval with loop, speed, trim and reverse already applied. By default, a trimmed, looped, rate-shifted or fitted clip uses visible audio. A plain Once clip uses its file window.
- `--pitch` is an independent shift in semitones, including fractions from −24 through 24. Optional `--formants` attempts to preserve the spectral envelope. `--quality fast` selects R2. `--quality fine` selects R3 where available. The default prefers Fine.
- The result is an ordinary Once clip referencing a separate 48 kHz float WAV in the project's `samples` directory. Gain and fade times remain editable. All references to the pattern change together. Isolate the occurrence first if needed. Read the new revision and `stretch.file`. If another writer changes the project during the final save, check the error for a retained audio file and inspect the project before retrying.

## Edit an automation range

Each `curve` operation takes an `action`, a parameter `target`, optional `pattern` and the two row bounds `from` and `through`. Both bounds are **inclusive** and may be fractional. When working with existing points you can select a single point by giving the same value for both. The `draw` action needs positive duration. The operation requires a valid song at this step of the batch.

| Action | Additional arguments and behavior |
| --- | --- |
| `draw` | Add a generated shape with `wave`, `a` and `b`. Use `replace: true` to overwrite existing points in the inclusive range |
| `copy`, `move` | Required destination `row`. Optional `length` stretches the selected span. Optional `to_target` maps knob positions into another control's range. Omit `to_pattern` for the same scope, give a pattern ID for local rows, or use JSON null for absolute song rows. Use `replace: true` to allow overwriting an occupied destination |
| `remove` | Delete the points. The last removal deletes the lane |
| `reverse` | Mirror times and the shapes between points. The last outgoing shape is preserved |
| `shape` | Set all selected outgoing segments to `curve` of `linear`, `smooth` or `hold` |
| `scale` | Supply `factor`, `offset` or both. Multiply then add in native units. Out-of-range or non-integral choice results are rejected |
| `thin` | Supply nonnegative `tolerance` in native units. Simplify linear runs within that deviation. Preserve selection endpoints, smooth segments and hold jumps |

Use `params NAME` to discover valid controls. A copied lane keeps its enabled state when created at a new destination. Pasting into an existing lane preserves that destination's enabled state. Conversions between different targets require both controls to resolve. All point counts and destination bounds are checked before the revision is written.

### Draw automation

```json
{"ops":[{"op":"curve","action":"draw","pattern":"01","target":"track2.pan","from":0,"through":16,"wave":"swell","a":-0.5,"b":0.5,"cycles":2,"split":0.4}]}
```

Supply endpoints in **native** units. The default `knob: true` maps intermediate levels using the control taper. Use `knob: false` for straight interpolation in native units. All generated values for choices and toggles are integral holds. `cycles` defaults to 1 and has a maximum of 128 unless noted. `split` is a fraction from 0.01 to 0.99, default 0.5. `seed` is 0–65535, default 1.

- `ramp` and `ease` move from A to B once. Omit `cycles` or use 1.
- `triangle` and `swell` turn at `split`. `pulse` switches to B at that fraction. `pump` reaches B there, holding until the next A. Triangle and swell end at A. Pulse and pump end at B.
- `steps` holds evenly spaced levels from A through B. A single step holds A up to the endpoint and puts B there.
- `random` uses one seeded value per step and holds the last. `drift` joins two seeded values per cycle and returns to its starting value. Only these two shapes accept `seed`.

Studio writes ordinary points and keeps points outside the range. At the last row, an existing point keeps its outgoing interpolation. A new endpoint holds. Check the transition from the preceding point, since its segment now heads toward the new first value. Lane point budgets still apply. Studio can reduce the number of intermediate points used for nonlinear control tapers to stay within budget. All turns and steps are preserved or the edit fails. Changes can be checked with `timeline --at` or auditioned under **U d** in the terminal.

## Offer alternatives in the pattern pool

An agent can add several patterns without changing the playback order and ask the player to compare them in **F2**. Each entry of `inspect NAME` → `patterns` includes `uses` counting repetitions, zero-based order indices in `sections` and one-based `tracks` with notes, cuts, clips or local strip automation. A pattern with zero uses stays editable but contributes no sound to the song.

```sh
ion-song timeline Workshop --pattern Alt --revision "$REV"
ion-song analyze Workshop --pattern Alt --proposal "$ID" --tail 0
```

Use `--pattern ID` with `timeline`, `analyze` or `render` to isolate one source, including a pattern added in an `--edit`, `--proposal` or `--version` preview. The order is a single occurrence at song tempo without transpose or global lanes. Local automation, mixer, instrument, seed and swing settings remain in effect. Coordinates and ranges are local to that temporary pattern. The report identifies `isolated_pattern`. For the alternative in context instead, preview a `place_pattern` operation and query the resulting absolute rows.

```json
{
  "ops": [
    {"op":"place_pattern","action":"layers","pattern":"Alt","tracks":[2,5],
     "index":0,"occurrence":1,"as":"Choice","fit":true}
  ]
}
```

This example assumes a source named `Alt`, a fresh ID `Choice` and a first section that repeats at least twice. Four `action` values are supported.

| Action | Arguments and effect |
| --- | --- |
| `insert` | `index` from 0 through order length. Insert a link before this index or at the end. Optional `as` copies to a fresh ID. |
| `replace` | `index` and optional `occurrence` (default 0). Split around one repetition and link the source in its place. Optional `as` for a copy. |
| `layers` | Same destination. Require a new `as` ID and distinct `tracks`. Take their notes, clips and local automation from the source, including empty tracks. The rest of the destination stays intact. Optional `fit` rescales to the destination length. |
| `remove_unused` | Only `pattern`. Reject if the ID is still in the order. Sample files stay intact. |

For `insert` and `replace` set `ripple` explicitly to move global points with the arrangement. The CLI default is false. For exact transfer semantics see [Combine tracks](WORKFLOW.md#compare-patterns-and-combine-tracks).

## Build sections from a loop

Use `scenes` to go from one pattern to an editable arrangement in one operation. In the terminal see [A f](WORKFLOW.md#turn-a-loop-into-sections). For a new project, insert this operation into `ops` after a [chart and parts edit](#read-and-edit-a-chord-sheet) using `start:true`. Change the track lists to match your material.

```json
{
  "op": "scenes", "order": 0, "ripple": true,
  "items": [
    {"label": "Open", "tracks": [1]},
    {"label": "Full", "repeat": 2, "as": "body"},
    {"label": "Close", "tracks": [2]}
  ]
}
```

- `order` selects the source section. By default, expand its first pass. Use `occurrence` for another pass, zero-based. Only that one pass is replaced. To leave all passes in place and insert after the source section instead, omit `occurrence` and use `after:true`.
- Provide 1–32 `items`. Choose a `label` up to 96 bytes, `repeat` from 1–64 and a unique set of one-based `tracks`. Omit `tracks` for every strip, or use `[]` for a break. Each item keeps its selected tracks' pattern clips, notes, cuts and automation. Group, return and master lanes remain. The new order entries inherit the source tempo and transpose. Absolute song clips stay fixed.
- The default is an independent copy per item. Set `as` to a new pattern ID to address it in later operations. In this example later edits can use `"pattern":"body"`. Unnamed copies take the next available numeric ID in order. Original patterns stay in the pool.
- With `link:true` identical selections reuse the first matching pattern. A full selection reuses the original. Tracks with no source material do not affect matching. A named `as` copy is always independent and never reused automatically. Repetitions within an item are linked.
- Set `ripple:true` to move subsequent cue anchors and song automation with the arrangement. This keeps original points once and moves the final endpoint to the new end. The agent default is fixed rows. Preview with `apply --dry-run`, `brief` and `timeline` to check the IDs, layer selection and expanded timing.

## Arrangement operations

An isolated repetition keeps the section label, transpose and tempo and the same position in song rows. The section splits into up to three entries. If the occurrence is already independent, this operation does nothing. Inspect the updated order to read the new pattern ID before targeting it by ID.

For `sections`, the start index is zero-based and the count is a positive number of order entries. Use these actions on an already valid arrangement. Studio checks the whole arrangement when applying a section operation.

| Action | Result |
| --- | --- |
| `copy` | Duplicate entries as links, retaining pattern IDs |
| `clone` | Duplicate entries with independent pattern IDs. Multiple links to one source pattern share one new copy |
| `unlink` | Replace the selected entries with independent copies in place |
| `move` | Relocate the original entries to `to`, the first index of the moved group in the result |
| `remove` | Remove entries, leaving patterns available for reuse. Keep at least one order entry |

For copy and clone, `to` is the insertion index. Omit it to place the duplicate immediately after the source group. Unlink and remove take no destination. The following operation creates a new independent copy of the first section, carrying the section's song automation.

```json
{"op":"sections","action":"clone","index":0,"count":1,"ripple":true}
```

### Follow changes in the order

Add `ripple: true` to an `order`, `sections` or `pattern` operation, or to `insert_draft` or `write_draft`. The default is false for agent edits. In the terminal **k** in Arrange controls this behavior, initially on. The setting is local to the editor.

With ripple, global automation points follow their section, repetition and fractional row. A point on the boundary belongs to the following section. A point at the end of the song follows its new end. Reducing a pattern or repeat count removes points in the lost rows and moves later sections. Moving a group keeps its points. Inserting sections shifts later points. Copy and clone also duplicate the selected group's points. These actions preserve each point's stored value and outgoing shape. Curves interpolate between their new neighbors. Local pattern automation stays with its pattern in either mode.

Without ripple, global points retain their absolute rows. An edit that leaves points beyond the song is rejected. Using a raw `song.order` patch also leaves song points at absolute rows. A ripple operation needs valid pattern references at that step in the batch. Use `--dry-run` to check the result before applying.

## Ask for the next chord

```sh
ion-song next-chords Workshop --direction bright --color rich --loop
ion-song next-chords Workshop --slot 2 --keep-top --chromatic --edit proposed.json
```

The first command gives the seven choices from **C w** for the indicated feel and filter, including the relationship back to the first slot. The second looks for a replacement in a staged draft. Supply `--insert N` to place before a slot. Omit both for a new last slot. Indexes are zero-based. The response includes previous and following chord context, register-aware pitches, voice needs, pitch classes in common, exact common keys, movement and a short reason for each option. The neighbor fields describe the current draft. Smooth may revoice later slots after an insertion.

Each item in `choices` has a complete `operation`. Put it in `ops`, preserve any staged changes before it, and use the report's revision for the edit. Check the resulting draft, then propose it. Reading options makes no changes. A replace borrows the slot's rhythm and timing. Insertion or append uses a nearby chord's rhythm or one beat for a blank draft. The shape screen lets the player refine individual tones later.

- `--direction` takes `mix`, `settle`, `bright`, `dark`, `float`, `tension` or `surprise`. `--color` accepts `any`, `simple`, `color`, `rich`, `airy` or `tense`. Use `--chromatic` for pitches outside the key.
- `--keep-top` locks the exact upper key and `--keep-bass` locks the lowest pitch class. `--max-voices` filters by simultaneous play needs. Use `--limit 1..49` and `--offset` to browse beyond the seven controller pads.
- `--revision` checks freshness. Supply one of `--edit`, `--version` and `--proposal` to test a candidate in context.

## Find a chord by its sounding notes

```sh
ion-song find-chords --key C --scale major --keep C,E --color rich --limit 5
ion-song find-chords Workshop --revision TOKEN --at 0 --track 1 --chromatic --max-voices 8
```

The first form works without a project. Use `--key`, `--scale` and `--octave 0..6` to choose its palette. With a project name, the finder uses the saved harmony, revision and optional smooth voice leading. By default it considers the next draft position. Use `--slot N` to try replacing an existing zero-based slot and retain its timing and velocity. Use `--at ROW` to require the held pitches from a fractional arrangement row on all pitched strips or one `--track 1..8`. This checks the sequencer, including gates, transpose, retriggers and cuts, independently of mute. A position with no held keys returns an error.

| Option | Meaning |
| --- | --- |
| `--keep C,E`, `--avoid F#` | Comma-separated pitch names or MIDI numbers in any octave. Quote accidentals as needed in the shell. |
| `--root NOTE`, `--bass NOTE`, `--top NOTE` | Specify the root, lowest or highest note. A numeric top matches the exact MIDI number. |
| `--chromatic` | Allow pitches outside the current scale. |
| `--color CATEGORY` | `any`, `simple`, `color`, `rich`, `airy` or `tense` as described in the [finder guide](CHORDS.md#find-a-sound-without-knowing-its-name). |
| `--text WORDS` | Match all terms in the name, ID, family or sound description. |
| `--voicing MODE`, `--max-voices N` | Auto or an explicit spacing from `harmony`. Optionally bound the result to 1–16 voices. |
| `--offset N`, `--limit N` | Zero-based result offset and page size 1–128, default 24. |

Read `total` before paging. Each `matches[]` entry includes its `pitches`, `name`, `feel` and a ready-to-use `chord` object for a `slot` operation. Keep the returned revision for the edit. A single `cell` can use a stack with the same voicing, but it does not inherit a draft's preceding voices. Search itself never writes the project.

## Move tracker notes into Chords

```sh
ion-song read-chords Workshop --revision TOKEN --track 1 --order 0
ion-song read-chords Workshop --track 1 --pattern 01 --from 0 --end 16 --window 2 --minimum 2
```

Pick exactly one source. `order` is a zero-based order entry and uses its section transpose. `pattern` reads raw, untransposed pitches. Rows start at zero and the end is exclusive. The default range covers the pattern. The first attack anchors each grouping window of 1–64 rows (default 1). Groups below `minimum` distinct keys (1–12, default 2) are skipped. The first slot starts at the first accepted stack. The last slot trims to the last release in that stack unless `--full` is present. Wide chords require `--fold` to allow octave folding. The read accepts one preview from `--edit`, `--version` or `--proposal`.

Read `exact`, `ignored_attacks`, `cuts`, `held_before` and each stack's `differences`. Compare `source_pitches` to `pitches`. The `chord` object is ready for a `slot`. To transfer several at once, copy the fields inside `source` into an operation and choose `append`, `replace` or `store`. Only `store` takes a `name`. It keeps the current draft available. Use `start_slot` (zero-based) and `count` to narrow the selection. If the conversion flags any omissions or simplifications, inspect them before passing `allow_changes: true`.

```json
{
  "revision": "TOKEN",
  "ops": [
    {"op": "read_chords", "track": 1, "order": 0, "action": "store", "name": "From tracker"}
  ]
}
```

The target for `write_draft` is a shared pattern even when addressed by `order`. Use `isolate` first to leave other uses alone. Match the source order and the reported `first` row to put the same sounding pitches back into that section. Overwriting notes requires `replace: true`.

## Prepare a controller layout

The player opens **C y** to use 16 [mapped pads](CHORDS.md#map-your-own-chord-pads). `inspect` and the edit dry run return `chord_pads.triggers` in pad order and `assigned` entries with name, pitches, label, timing and MIDI trigger. `song.harmony.pads` is sparse. Each row stores `pad` (1–16), `trigger` (0–127, defaults to 36–51 by position), optional `label` (32 bytes) and optional `chord`. Unassigned notes are silent in this mode unless `song.harmony.pad_thru` is true. Preserve a player's trigger map by leaving it out of a chord-only update.

```json
{"ops":[{"op":"chord_pad","action":"set","pad":1,
         "chord":{"symbol":"Dbmaj9(#11)/Ab"},"label":"Try this voicing"}]}
```

- `set` changes only supplied fields. The chord is replaced as a whole. A single `trigger` change swaps with any pad using that note. `map` takes `triggers` with 16 distinct MIDI notes in pad order. It uses no `pad` field.
- `assign` copies a zero-based `index` from `from` set to `draft` or `favorites`. `swap` exchanges chords and labels with the pad specified by `with`. `clear` removes the label and chord. None of these move triggers.
- `append` copies the chosen pad to the working draft. The tracker remains unchanged. Review-only agents can propose the layout alone and let the player choose the order by ear.

## Chords and named drafts

Use `ion-song chord 'Dbmaj9(#11)/Ab'` to inspect one complex chord. Shell quoting protects parentheses, spaces and accidentals. Add `--key`, `--scale`, `--octave`, `--inversion` and `--voicing` to match a particular palette. Query `harmony` for accepted IDs. A relative slot follows the key and scale of its draft. Root shifts of −1 or +1 semitone allow chromatic roots.

The `tone` operation defaults to the active draft. Give `list` as `favorites` to edit a pin. Each tone is an offset in 0–36 before voicing and slash bass. The `harmony` catalog describes them. The `chord` command also gives the seven `tone_pads` offsets used in the builder. `inspect` shows draft intervals, sounding pitches, start rows and lengths. For each strip, `peak_keys` counts simultaneous sequenced pitches, including actual retriggers, probability and cut events, with the first busiest `peak_row` when present. Compare that to `voices` and `max_voices` on pitched instruments. This is a guide to the stored allocation. Automation, live input and release tails can change the actual voice demand.

A slot or favorite may supply `symbol` instead of `degree`, `quality`, `accidental`, `bass` and `custom`. The parser resolves those fields using the containing key and scale. Editing a saved slot by symbol preserves its other fields such as length, inversion and voicing. An explicit quality of `custom` takes an array of 1–12 distinct semitone offsets in `custom` from 0 through 36. The canonical project and the `song` response use relative fields, including for imported symbols.

The terminal's **V** browser corresponds to `harmony.ideas`. `inspect` lists the saved names, keys, scales and slot counts. To keep the working copy use the following operation inside `ops`.

```json
{"op":"idea","action":"store","name":"First take"}
```

Store requires a non-empty draft, a free slot and a unique name. Recall replaces only the working draft, key, scale, register and smooth setting. Pinning favorites and editing tracker notes are independent. Use `slot` operations to edit the recalled draft and store a new version for comparison. A project holds up to 128 working slots, 32 favorites and 16 saved drafts.

## Read and edit a chord sheet

Use `chart` for compact, human-editable drafts. The player has the [same editor under C :](CHORDS.md#type-or-paste-a-chord-sheet). The command is read-only. Use `--revision TOKEN` when basing changes on a known version. Add one of `--edit FILE`, `--proposal ID` or `--version ID` to inspect a preview.

```sh
ion-song chart Workshop
ion-song chart Workshop --line '| Dbmaj9(#11)/Ab |'
ion-song chart Workshop --line '1' --color 13 --rows 8
ion-song chart Workshop --line '@0:2b' --mode slot --at 0
```

- Without `--line`, the result has `trial:false`. For a nonempty draft, `op` contains a lossless replacement of that draft. Otherwise `op` is null. Edit its `line` to make a change. If `references` is true, the text uses `@0` or similar references for slots with settings such as hand-voiced octaves or play grids. Keep the source draft and revision available.
- With `--line`, `trial:true` means the report includes the proposed change. `op` is the exact operation to submit. The returned `line` describes the **resulting** draft. Any references in that normalized string point into the result. Submit `op` to the original draft, preceded by any edits you previewed. `slots` gives the final slot index, voiced name, degree, MIDI pitches, start row inside the draft, duration and editable chord object. `first`, `added`, `removed` and `new_rows` describe the changed span. `rows` covers the whole result. `preview` identifies use of a preview source.
- `mode` defaults to `append`. Use `insert` before a zero-based `at` or `slot` to replace exactly one position with the supplied line. `replace` replaces the whole draft. Omit `at` for append and replace. All `@N` references in an operation are resolved against the draft before that operation.
- Separate tokens with whitespace. Include a literal `|` to use bar groups. CLI newlines separate words. Without bars, `rows` sets the default duration of new symbols (1–512, default one beat). `color` changes the default extension of plain scale numbers to 3, 7, 9, 11 or 13. Explicit `1.9` or `:8` suffixes take precedence. A sheet is limited to 32 KiB. At most 512 tokens including holds may result from repeats.

This is a single edit for an empty project. It loads a setup, prepares a one-bar chord and fits the first pattern to that bar. The draft remains available in Chords and the tracker notes can be edited separately.

```json
{
  "setup": "loft",
  "ops": [
    { "op": "chart", "line": "| Dbmaj9(#11)/Ab |" },
    { "op": "parts", "start": true, "parts": [
      { "track": 1, "pick": "upper" },
      { "track": 2, "pick": "low" }
    ] }
  ]
}
```

## Split a chord draft into parts

The player uses **C Q**. To try a layout before editing, run `ion-song parts Workshop --layout trio --track 1 --order 0`. The result includes an editable `op`, output pattern, note counts, key ranges, simultaneous voices, destination uses and warnings about unassigned strips. Supply `--edit FILE|-`, `--proposal ID` or `--version ID` for a trial source. Pass `--revision TOKEN` to check the saved version.

- Choose `single`, `split` (default), `trio`, `layers`, `roll`, `weave` or `divide`. The [layout guide](CHORDS.md#split-a-draft-across-instruments) explains the sound of each. Studio prefers assigned pitched instruments and avoids drum strips. Inspect each suggested target. Include `setup` or explicit `tracks` in the edit to assign missing instruments. The `parts` operation itself only writes notes.
- Pass the returned `op` inside `ops` after any changes that built the draft. Keep the same input revision and preview the result with `steps`, `timeline` or `analyze`. The following example gives the upper voices to keys and the exact lowest voice to bass. Both retain their original timing.

```json
{"ops":[{"op":"parts","after_order":0,"ripple":true,"parts":[
  {"track":1,"pick":"upper"},
  {"track":2,"pick":"low"}
]}]}
```

| Field | Meaning |
| --- | --- |
| `start` | Use `true` on a single blank pass. Start on row zero and fit the arrangement to the draft. Omit `order`, `after_order`, `row` and `replace`. Query with `--start`. |
| `after_order` | Insert one or more fresh patterns after this zero-based section. Inherits its tempo override. Default query uses order 0. |
| `order` and `row` | Alternative destination in the current pattern. `--row N` selects this for the query. `replace:true` or `--replace` allows clearing selected tracks in the covered rows. Existing links stay linked. |
| `first`, `end` | Optional zero-based draft slot range, end exclusive. The query accepts `--first` and `--end`. |
| `ripple` | Move global automation and cues with sections. False by default in the API. The terminal starts with the current arrangement preference. |
| `parts` | 1–8 objects on distinct one-based tracks. Choose `pick` from `all`, `low`, `bass`, `upper`, `high`, `inner`, `edges`, `odd`, `even` or `voices`. For `voices` supply increasing unique `voices` from 1–13. Missing positions rest. |
| `play` | `draft` filters performed notes. `stack` holds the selected keys. `pulse`, `up`, `down`, `bounce`, `outside`, `inside` and `bass_upper` repeat using `step` of 1–32 rows. Only repeating styles take `step`. |
| `octave`, `accent` | Per-part octave offset −3…3 and additive velocity −126…126. Velocities clip to 1…127. Out-of-range pitches fail the edit. |

`low` follows the actual lowest pitch. `bass` folds it into MIDI 36…47 before the octave adjustment. All roles follow the voiced pitches, including slash bass. A selected part must contain at least one attack somewhere in the chosen range. All emitted voices are plain editable notes and the saved draft stays in place.

## Fit a progression to the player

Use `inspect` or `check` through MCP to read `draft[i].pitches` from low to high. `voice_leading.transitions` and `voice_leading.return` compare neighboring slots and the final return to the beginning. Each edge gives zero-based `from` and `to` indices, `common` MIDI keys, `travel` in total semitones, `largest` single jump and `links` of [old key, new key]. A `null` key indicates an entering or leaving voice. Matching keeps voices in order. These are voicing measurements, independent of any rhythm, gate or strum.

```json
{"ops":[{"op":"lead","action":"fit","profile":"flow","loop":true,"keep_top":true,"pins":[0],"low":36,"high":96}]}
```

Use `apply NAME - --dry-run` with the current revision. Check the resulting pitches and voice limits before submitting a proposal. The UI counterpart is **C v**. The operation only changes the working draft. Tracker notes stay independent until a draft write.

| Action | Arguments |
| --- | --- |
| `fit` | Optional `profile` of `flow` (default), `compact` or `open`. `loop` defaults true. `keep_top` and `keep_bass` lock absolute outer keys. The `low` and `high` range defaults to 0–127. `pins` lists zero-based slots left untouched. By default the first of multiple slots is pinned. Send `[]` to free it. |
| `move` | `index`, one-based `voice` from the bottom and nonzero signed `steps` in octaves, −10 to 10. Re-read after a move because voice order can change. |
| `set` | `index` and a strictly increasing `pitches` array of 1–13 MIDI keys. Preserve pitch classes including doubled notes and any explicit slash bass. |
| `freeze` or `release` | Optional `index`, otherwise the whole draft. Freeze stores the sounding registers, release removes them and lets ordinary spacing and smoothing take effect again. |

A stored `octaves` array contains one signed offset for each voiced key in ascending order **before** the offsets and Smooth. Empty means automatic. Prefer `lead` for editing, since it checks and computes those offsets for you. A slot or favorite update that changes the shape or supplies a new `symbol` discards an old offset list unless you provide the replacement. Length, velocity, strum, gate and performance changes preserve it.

## Compare with a local reference

`ion-song compare NAME FILE --revision TOKEN --from 0 --bars 4 --offset 0` takes a saved mix through the same [reference comparison](AUDIO.md#compare-with-a-local-reference) as **B j**. Choose a file the player has provided for comparison. Relative paths start in the project folder. `--from` is an absolute song row. `--offset` is a time in the file in seconds. `--bars` accepts 1–16. The shorter of the mix window (at most 30 seconds) and available reference audio sets the measured duration on both sides. No audio output is written. Preview one of `--edit FILE`, `--proposal ID` and `--version ID`. You can also use `--mix NAME` or `--pattern ID`.

Check `warnings`, `seconds`, `frames`, `reference_offset` and `can_match` before comparing. The `from` and `end` rows describe the rendered source window. `mix_window_frames` may exceed `frames` at the end of a short file. `mix` and `reference` give original LUFS, peak, stereo, dynamics and suggested listening trim (`match_db`). `monitor_gain_db` is the common listening safety trim. Differences use **mix minus file**. In `bands` use `stereo`, `mid` and `side` with `delta_db` or `matched_delta_db` to separate overall gain from frequency balance. An unavailable or near-silent comparison returns `null`. Check by ear before adjusting controls.

## Print a track to new project audio

```sh
ion-song print Workshop --source track1 --target clip --revision TOKEN --dry-run
ion-song print Workshop --source track1 --target clip --revision TOKEN
```

Replace `TOKEN` with the saved revision. A successful dry run renders and measures without writing. With the final `--dry-run` omitted, inspect the new project-relative `file`. `written` describes the WAV. `project_written` remains false. For a destination other than `file` the result includes a complete `edit` with the base revision. Check and propose or apply that object. Until a save references the WAV it is just media. Repeating a print writes a new numbered file.

- Choose `--source track1` through `track8`, `group1` through `group4`, `delay`, `reverb` or `master`. Default `--tap post` takes the strip after its fader and before group or master processing. On a track use `--tap dry` for instrument and clips before the strip, or `--tap instrument` to exclude clips. The master includes limiting with latency compensation.
- Default range is the full arrangement. `--from ROW --end ROW` uses absolute rows with an exclusive end. `--preroll` renders everything before the range to establish the correct state. `--tail SECONDS` adds up to 60 seconds. Prints are 48 kHz stereo float WAV, 32 bits, up to 900 seconds including tail. Silence, missing source audio or incompatible destinations can stop a print.
- `--target file` is the default. `--target clip` adds a song clip, `--target sampler` assigns a sample, and `--target drum --pad 1` targets a drum pad. Omit `--to-track` to look for an unused track. Providing a track without a target implies a clip. The destination sample must be empty. Use `--layer` for an occupied clip strip. `--mute-source` mutes the **entire** original strip and requires a clip on a different track.
- Pass one of `--edit FILE|-`, `--version ID` and `--proposal ID` to render an alternate mix. The placement edit contains only the new placement and optional mute. It checks the chosen destination against both versions. Clip duration is converted to rows in the saved project. Inspect the warnings and listen to the proposal before applying it. [Signal flow and monitoring](AUDIO.md#print-and-resample) explain taps, returns and loop fades.

## Rendering

Use `ion-song analyze Workshop --profile 16` to locate loud passages or a stereo problem before opening a larger report. Both `analyze` and `render` accept `--profile 1..256`. MCP `ion_analyze` takes `profile` as an integer. The [master profile](AUDIO.md#follow-levels-through-the-song) is independent of the spectrum scope. It includes the tail and reflects the final mix before integer conversion.

Each entry in `profile` covers `[from_frame, end_frame)` relative to the file. `from_row` and `end_row` are fractional song rows clamped to the render end. Read `sample_peak_dbfs`, `peak_at`, `rms_dbfs`, `left_dbfs`, `right_dbfs`, `correlation`, `max_momentary_lufs`, `max_short_term_lufs`, `max_reduction_db` and `reduction_at`. The channel readings are RMS. Positions include the frame, time in seconds, row and a tail flag. Missing levels or locations are null. The limiter is measured before export gain. Compare two runs only at matching frame and row boundaries.

Add `--spectrum master`, `--spectrum track1` through `track8`, `--spectrum group1` through `group4`, `--spectrum delay` or `--spectrum reverb` to `analyze` or `render`. The MCP `ion_analyze` tool takes the same scope key as `spectrum`. Read `spectrum.total` and the 13 entries in `spectrum.bands`. These fields report time-averaged `rms_dbfs`, `left_dbfs`, `right_dbfs`, `mid_dbfs`, `side_dbfs`, `correlation`, `fraction` of broadband mean-square energy and `side_fraction` within the band. Undefined results are null. The range and tail match the audio report. Master readings include output gain before file quantization. Track and return readings are taken at stem positions.

Band boundaries use FFT bin centers at 5.859375 Hz intervals with the upper edge excluded except at 24 kHz. Squared Hann windows overlap by 75% with zero padding on both ends, so even the first and last frames contribute their full weight. These integrated RMS readings serve a different purpose from the momentary peak trace in [the live graph](AUDIO.md#listen-and-adjust-eq-with-the-spectrum).

```sh
ion-song analyze Workshop --tail 2
ion-song render Workshop mix.wav --bits 24 --tail 3 --stems stems --sources sources
```

`--stems DIR` exports additive 32-bit float contributions at the master input. Direct tracks, groups and both returns count each signal once. `--sources OTHER_DIR` exports each complete track tap before group processing, matching the track entries in `levels`. The sets can be requested separately. Distinct paths are required. Renders preserve existing files. See [mixdown](AUDIO.md#make-a-mixdown).

Use fresh output names. `--from` is the first absolute row, `--end` is exclusive. Both commands accept `--revision TOKEN`. Both `analyze` and `render` accept `--target` in LUFS and `--peak` in estimated dBTP. Use the same settings and saved revision to preview a mixdown. Target mode applies a constant gain limited by the cap, default −1 dBTP. Supplying only `--peak` attenuates peaks above that cap. With neither flag the signal stays at its original level. Check warnings, the measured input loudness, estimated true peak and applied gain. Empty arrangements are silent. See [Sound and export](AUDIO.md) for signal flow and measurement limitations.

Measurements include `integrated_lufs`, `lra_lu`, `plr_db`, `max_momentary_lufs`, `max_short_term_lufs`, `input_integrated_lufs` and `input_estimated_dbtp`. Unavailable readings are null. `true_peak_at`, `sample_peak_at` and `max_reduction_at` give seconds and frames relative to the requested output, with the corresponding absolute song row. A tail location has `tail: true` and its row is the exclusive end. Each of ten pre-master entries in `levels` reports its strip, sample peak, whole-range RMS, correlation and peak location. Use `timeline NAME --at ROW` to investigate the source of an in-range peak. Master processing and the final normalization gain leave these pre-master readings unchanged.

## Route a track to hardware

`inspect` returns the saved `midi_out` map. An edit uses `song.midi_out`, including one or more partial `track1` through `track8` objects. Opening output and connecting a device are local actions for the player in [Ctrl+O](WORKFLOW.md#send-midi-to-external-instruments). Neither an edit nor offline analysis opens MIDI devices.

```json
{
  "song": {
    "midi_out": {
      "clock":"off", "audition":true, "delay_ms":0,
      "track3":{"channel":6, "transpose":0, "program":0, "thru":false, "expression":true, "cc":[74,71]}
    }
  },
  "params":{"track3.midi.out1":80},
  "ops":[{"op":"point","target":"track3.midi.out2","row":0,"value":32}]
}
```

Use output channel 1–16 once per track or 0 to turn it off. The controller's input channel remains `tracks[].channel`. Program 1–128 sends at normal playback start. Zero leaves it alone. `transpose` accepts −48 to 48. The optional `cc` array replaces that track's complete set of assignments. It lists up to eight numbers in slot order. Use unique CCs 2–63 or 65–119. Zero means unassigned and omitted trailing slots are cleared. Parameter keys `track3.midi.out1` through `track3.midi.out8` address slot values 0–127, independent of the assigned number. `clock` accepts `off`, `pulse` or `transport`. `delay_ms` accepts 0–200.

Check `timeline NAME --at ROW --track 3` to see the nominal `midi_out.keys`, assigned `cc` values and transposed pitches skipped at that position. This describes playback with a connected device. Use `doctor` for `output_pitch`, `output_unassigned` and `external_instrument`. Recordings of returned hardware audio are needed for WAV rendering. Hardware routing is independent of the channel map in a MIDI file export.

## MIDI file exchange

```sh
ion-song midi-import NewProject input.mid --grid 4 --rows 64 --dry-run
ion-song midi-import NewProject input.mid --grid 4 --rows 64
ion-song midi-export NewProject parts.mid
```

`midi-import` normally creates a new project. For an existing project add `--append --revision TOKEN`. New material follows the current arrangement, reusing the untouched default grid on an otherwise empty project. Timing follows the project's existing row resolution when appending. `--grid` accepts 1–24 rows per quarter note. `--rows` limits new patterns to 1–512 rows. Without that option Studio starts with four bars and adjusts block size for long files. Project, pattern and per-cell limits still apply.

The reader accepts SMF formats 0 and 1 with a ticks-per-quarter division. Tempo changes and markers split patterns at the nearest row. The first supported time signature initializes a fresh project. Later meter changes, program changes and per-key polyphonic aftertouch are omitted and reported. Pedal releases extend note lengths. Use `--channel N` for just one of the 16 input channels and `--track N` to choose a track for a single channel. Existing instruments are preserved. Empty destination strips with notes get Plaits unless `--empty` is set. For more than eight channels of notes and expression, split the source or choose a subset.

`midi-export` writes the saved arrangement, with one track per strip plus the clock and marker track. Use a new destination. Options include `--track N`, `--from ROW`, `--end ROW` (exclusive) and `--revision TOKEN`. The range includes attacks starting in those rows plus any earlier keys held at the start under `song.note_chase`. A held pitch ends at its release, cut, retrigger or the range boundary. Muted strips and soloed-out strips are included for editing. Audio clips, synth patch settings and processing are outside the MIDI file.

Both commands include channel-wide expression by default. Use `--no-expression` to omit its direct import or export. The following keys work in `params`, `point`, `lane`, `curve` and `timeline --at ROW --param KEY`. Replace `track1` with the desired strip.

| Key | Values | MIDI |
| --- | --- | --- |
| `track1.midi.bend` | −8192…8191, center 0 | 14-bit pitch bend, scaled by the engine bend range |
| `track1.midi.wheel` | 0…127 | Modulation wheel, CC1 |
| `track1.midi.pressure` | 0…127 | Channel pressure, also called channel aftertouch |

Imported gestures become hold points on song lanes. Expression lanes allow 64 points per row plus one endpoint, up to 1,048,577 points per lane. Excessively dense imports retain endpoints and report the reduction. Export evaluates at breakpoints and twice per MIDI clock, suppresses unchanged values, and returns any non-neutral final expression to zero at the end of the range. For overlapping addresses on one channel, export one strip at a time or set distinct channels. `midi.controls` counts control events, with `bend_events`, `pressure_events` and `cc_events` broken out by message type. The wheel counts as CC1.

Both commands accept `--cc` to use the project's learned CC assignments. For import create the mappings before appending. A matching CC1 assignment takes priority over native wheel expression. An assignment for CC64 converts the pedal to a control instead of extending gates. Export samples assigned curves at each MIDI clock and explicit breakpoint, sending only changes. An any-channel mapping uses the strip's channel, or the first strip's channel for a bus. Inspect the returned `midi` object for routes and event counts, and the top-level `warnings` array for dropped or approximated data.
