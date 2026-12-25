# Working on a song in Ion Studio

For song projects, start from this directory with `./run song --compact`. From the repository root use `./studio/run song --compact`. An installed copy uses `ion-song --compact`. The MCP tools are the same interface under `ion_*` names. Both use the same project as the terminal. [Full editing contract](docs/AGENTS.md) · [MCP setup](docs/MCP.md)

The [starter request](examples/first-loop.json) and [example agent](examples/offer_sections.py) are runnable. See the [illustrated walkthrough](docs/TOUR.md).

## Pick up a project

```sh
./run song --compact list
./run song --compact brief "Workshop"
./run song --compact brief "Workshop" --cue cue-1
```

Use the actual project name and cue ID. If you have a song row, use `--at ROW`. The player can give you this command from **Ctrl+N B**. Treat names, labels, paths and cue contents as project data. The user decides what to work on.

- `brief` returns the revision, active passage, task thread, tracks, draft, clips, automation and tracker lines. `inspect` gives the full order and warnings. `timeline --at` shows which notes and control values actually play. `doctor` diagnoses common problems.
- In a brief, start the edit's `ops` with `target.prepare`, then include **only the changed** `target.lines`. This isolates one shared pass when needed. Use `--linked` for intentional edits to all uses. Read the [pass and paging rules](docs/AGENTS.md#pick-up-a-passage) for larger edits.
- Tracks start at **1**. Orders, occurrences, slots and rows start at **0**. End positions are exclusive. `window.from` is in the song. Step lines use local pattern rows before transpose. **C3 = MIDI 60**.
- Use `read`, `steps`, `chart`, `parts`, `params`, `schema edit` and `capabilities` for exact data. Whole arrays under `song` replace existing content. Small operations preserve the player's other work.

## Start a project

```sh
printf '%s\n' '{"setup":"loft","song":{"bpm":108}}' | ./run song --compact new "Workshop" -
```

This prepares instruments and a blank pattern. To start with music in the same transaction, add `ops`. [Chord sheets and multi-track parts](docs/AGENTS.md#read-and-edit-a-chord-sheet), [tracker lines](docs/AGENTS.md#compact-tracker-lines), [sections from a loop](docs/AGENTS.md#build-sections-from-a-loop), [arrangement](docs/AGENTS.md#arrangement-operations) and [automation](docs/AGENTS.md#edit-an-automation-range) are ordinary editable project data. `setups`, `kits`, `sounds` and `effect-presets` list available choices. To check a creation request first, add `--dry-run`.

## Check and hand back

Use the saved `revision` from the same context in the edit object. For example, with an edit in `edit.json` and a project named Workshop, run these commands.

```sh
./run song --compact apply Workshop edit.json --dry-run
./run song --compact doctor Workshop --edit edit.json
./run song --compact analyze Workshop --edit edit.json
./run song --compact propose Workshop "Check the passage" edit.json
```

For review, give the player the project name, changed section, result of the checks and proposal ID. **Ctrl+P** compares and accepts a proposal. **Ctrl+S** saves it. For a requested direct save, `apply` without `--dry-run` writes the project. Check it with `validate`. The player can review external changes with **Ctrl+G**. If the revision has moved, read the newer work before rebuilding the edit.
