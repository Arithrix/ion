# From one chord to a shared project

This tour uses **Glass**, a one-bar sketch. It gives you a sound to play with, a strip to automate and an agent edit to try. The pictures are captures of Studio running in a truecolor terminal. They show **no audio** because the captures used the silent clock. For listening, start normally with PipeWire running.

## Open the sketch

From the top of the Ion repository, run these commands. The first creates a new project. If Glass already exists, choose another name throughout the tour.

```sh
./studio/run song new Glass studio/examples/first-loop.json
./studio/run --project Glass
```

If you unpacked the Linux bundle, use these equivalents from its root.

```sh
./bin/ion-song new Glass source/studio/examples/first-loop.json
./bin/ion-studio --project Glass
```

**F7** loops the pattern. **F8** stops. On a 112-column terminal, press **F4** to show the inspector. The first cell has five notes. **a** selects a voice, and **z** plays the stack. Move down to a line under the attack. Press **'** to jump back to the note that owns the gate. Try a change with **+** or **−**, then **Ctrl+Z** to undo it.

![Tracker with the upper chord tones, separate bass and high part, and note durations](screens/tracker.svg)

## Find a progression by ear

Press **C w**. Audition the choices with **1–7**. **← →** asks for a different feeling. **t** changes the size and color of the choices. Try **Rich 5+**. Listen for the change you like. **Enter** keeps it and suggests the next one. **F9** puts the choices under your controller's white keys. **Esc** returns to the draft.

![Seven chord suggestions with a keyboard showing the notes that stay, move or disappear](screens/choices.svg)

The example starts with `Dbmaj9(#11)/Ab`. Try a name in **C J** or type a whole [chord sheet](CHORDS.md#type-or-paste-a-chord-sheet) in **C :**. **C u** lets you add or subtract individual tones. **C v** helps when the jumps between chords sound too large.

**C Q** opens Parts. Press **3** to try a bass, inner notes and top line. **Space** hears them. **Tab** moves between controls. On a fresh, empty song, **!** sets the loop length to your draft. Glass already has tracker notes, so use **N** for new patterns or **Esc** to leave it as it is.

![Parts dividing the bass, inner voices and highest note of an extended chord](screens/parts.svg)

## Let an agent build out the loop

Return to the tracker and save with **Ctrl+S**. For the exact example below, keep the first section unchanged. Leave Studio open. In another terminal run the example from the repository root. This script uses Python 3 and the local CLI. It needs no account or model API.

```sh
python3 studio/examples/offer_sections.py Glass
python3 studio/examples/offer_sections.py Glass --propose
```

In the bundle, the script is `source/studio/examples/offer_sections.py`. The first command prints the proposed edit and mix checks. The second adds it to your local inbox. The script reads the saved project, chooses layers from the first pattern, tests the exact revision, checks playback and measures the changed range. It leaves the saved arrangement untouched.

Press **Ctrl+P**. **d** shows the details. **Space** starts playback, **m** matches levels, **a** selects the current version and **b** selects the proposal. **Enter** accepts it as one undoable edit. **Ctrl+S** saves. **Esc** keeps the proposal for later.

![Local inbox showing an agent proposal to expand the loop into sections](screens/inbox.svg)

To work with a real agent, give it [the short guide](../AGENTS.md) or [connect the local MCP server](MCP.md). Try this request.

> Open Glass in Ion Studio. Keep the first chord's voicing. Develop the draft and offer two versions of the next section as unused patterns. Show me which strips and rows would change. Check playback and send a proposal so I can choose by ear.

## Shape sections yourself

**A f** lets you try the same idea on any populated pattern. For the picture below, start with the original Glass loop before accepting the proposal. Press **1–8** to change the instruments on a row, **+ −** to adjust repeats and **o** to hear all the sections. **Enter** once to review pattern links and again to write. The result opens in Arrange. **S** returns to the tracker.

![Scenes with opening, lift, full and closing layers mapped across four sections](screens/scenes.svg)

## Listen to a moving control

In the original loop, **U** opens the pan lane on the Keys track. The curve moves the inner notes while the bass stays centered. Select a point and press **Enter** for an exact value. Try **d** for a new shape or record a [learned knob](WORKFLOW.md#program-automation-with-u) with **F9**.

![Pan automation with two smooth swells and editable points](screens/curve.svg)

## Mix and check the export

**M** opens the mixer. **← →** chooses a channel and **↑ ↓** changes its fader. **F** opens its processing. **B** opens the bus and master tools. To compare balances before committing, save a mix with **M V n** and try different settings.

![Eight instrument channels, delay and reverb returns, master and the EQ for Felt Tines](screens/mixer.svg)

Press **E a** to save and analyze. When the measurement finishes, press **h**. Here the note releases near two seconds. The rest of the graph includes the export tail. Use **↑ ↓** to select a different measurement. **g** finds an extreme and **Enter** brings you to the row. Pin with **n**, change the mix and analyze again. **G** finds the biggest measured difference between matching passes.

![Master profile comparing sample peak with RMS through a sustained chord and its release](screens/profile.svg)

Return to **E**. Choose your depth, tail and destination. **b** renders. See [mixdown and stems](AUDIO.md#make-a-mixdown) for output formats, loudness targets and peak protection.

## What stays editable

The [example JSON](../examples/first-loop.json) is an edit request. Both the player and the agent work in the resulting `project.json`. The draft, tracker voices, automation and instrument settings remain separate editable parts of that project. Changing the draft leaves your tracker edits in place until you write it again. The [example agent script](../examples/offer_sections.py) shows how to make a small revision-checked edit without replacing an entire song.
