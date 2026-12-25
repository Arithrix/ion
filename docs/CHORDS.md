# Chords

Use **C** to open Chords. You can start with the seven pads across the top even if you do not read music. The screen shows the name of the chord, a description of its sound, the pitches you will hear and a list of the changes you have kept.

## Find the next chord by ear

Press **C w**. Start with **1–7**. Each key plays a possible change. **Enter** keeps the one you like and brings up a new set. Repeat until the progression works. Press **Esc** to return to Chords with all the choices you kept. **Space** there plays the entire draft. **!** turns it into a first loop on an empty arrangement. **N** adds new patterns after a section.

- **← →** changes the kind of sound. Mix offers a range. Settle favors the root of your key, Bright and Dark favor major and minor colors, Float favors shapes that leave the third open, Tension looks for a pull toward the next chord or key, and Surprise favors less familiar colors. These are listening suggestions. Follow your ears.
- **t** cycles through Any size, Simple, 4 notes, Rich 5+, Airy and Tense. **T** goes back. Try Rich 5+ and **k** for extensions, altered chords and notes outside the scale. **[ ]** changes pages. **↑ ↓** tries the choices in order.
- **Space** hears the selected change with the chords on either side. **z** isolates it. Use **,** and **.** to pick out one tone, **n** to hear it again or click a note. With enough height a keyboard shows shared keys, added keys and releases. The next line pairs individual voices when there is room. A note shared in a different octave counts as a shared tone.
- **o** loops the draft including the highlighted choice. **O** loops just what you have kept. **b** switches accompaniment on or off. **l** considers the return to the first slot. To check this transition across the end without playing over the wrong part of the backing, change auditions across the boundary play solo. **o** still plays the whole loop with accompaniment. **F8** stops playback.
- **F9** assigns the seven choices to the controller's white keys from C to B in every octave. Your hands control velocity, hold and sustain. Enter keeps the selected shape with the draft timing. **F4** raises the voice count if this synth can support the chord. **e** takes the choice back to the regular controls for more editing.
- **u** keeps the exact top note, **d** keeps the bass pitch class. They use the slot being replaced, otherwise the preceding chord or the first one at the beginning. **0** clears the filters and loop setting. If a lock leaves no matches, try **k** or **0**.
- Open **w** from the shape pane to append. From a selected draft slot it starts in Replace. Use **Tab** to change between Replace and Insert, **< >** for position and **a** to go back to appending. The highlighted TRY row shows what Enter will do. Each kept choice is one ordinary undo step. **Ctrl+Z** and **Ctrl+Y** work while browsing.

The suggestions come from Studio's chord catalog, the active scale and neighboring notes. Each page favors different roots and skips duplicate pitch sets. A new first chord is a beat long. Later choices take the timing and play style of the slot they replace or the nearby chord. Use **G** to change those. No suggestion writes tracker notes until you choose a write command.

## Type or paste a chord sheet

Press **C :** or **C ;**. If you already know the chords, type their names with spaces between them. For a progression in the project key, try numbers **1** through **7**. Press **Tab**, then **Space** to hear the whole draft. Press **Enter** to keep it or **Q** to keep it and [split the notes across instruments](#split-a-draft-across-instruments). **Esc** cancels. You can still refine each chord before writing any tracker notes.

### What to type

| Type | Meaning |
| --- | --- |
| `1` | First chord in your key. **Tab**, **t** cycles the color of every plain number from a three-note chord up to a thirteenth. **T** goes back. |
| `1.9` | Give just this degree a ninth. Use `.3`, `.7`, `.9`, `.11` or `.13`. |
| `Dbmaj9(#11)/Ab` | An absolute name. `D♭maj9(♯11)/A♭` works too. Use [complex symbols](#more-complex-symbols) including alterations and slash bass. |
| `1.9:8:v90:i1:o-1` | Eight rows, velocity 90, first inversion and one octave down. Each suffix is optional. `:2b` sets two beats. |
| `1.9*2` | Repeat twice. A separate `-` extends the preceding slot on this sheet. |
| `@0` | Copy slot one from the draft you opened. This preserves custom voicings, play grids, strum and other details. **Ctrl+L** inserts the reference for you. |

Normally each new chord lasts a beat. **Tab**, **+** or **−** changes this default one row at a time. **0** resets it. A copied slot keeps its old duration unless you give it a new one or use bars. An explicit inversion or octave replaces any manual tone-by-tone octave map.

A **|** anywhere switches to bars. For example, `| 1.9 |` is one full bar. Several chords inside a bar divide it evenly. Give a chord a length to reserve those rows first. Any spare rows from division go to the earlier slots. Empty groups are skipped. If you set every length in a bar, the total must fit exactly. **Enter** adds a barline while typing. Use spaces for separation and **Tab** only when you are ready to review.

### Hear the result

- **F7** plays just the chord at the caret. **F6** loops everything and switches to review. Where space allows, a keyboard shows the selected or playing chord and the change from the preceding keys. **F8** stops. On a vacant strip the sheet borrows Felt Tines for listening. **F4** can raise an assigned instrument's voice count immediately. This is a separate track edit.
- During review, **↑ ↓** selects a chord and **z** plays it. **e** loops only the new slots, **o** plays the original and **b** switches the backing in or out. **Tab** goes back to typing. Move by character with **← →**, by word with **↑ ↓** or click to place the caret. Use **Ctrl+W** to erase a word, **Ctrl+U** to clear and **Ctrl+Z** or **Ctrl+Y** for local undo or redo.
- Opening from the shape controls starts in Append. Opening from a draft slot starts in Replace for that slot. In review use **m** to cycle through appending, inserting before a position, replacing a slot or replacing everything. **[ ]** selects a position. **Ctrl+R** loads all existing slots for editing and sets Replace all. Slot references start at zero even though the display starts at one. Replacement asks you to repeat the keep command. Once accepted, the sheet is a single undo step.
- A draft holds up to 128 slots of 1–512 rows each. Editing it leaves previously written patterns alone. An agent can use [the same syntax](AGENTS.md#read-and-edit-a-chord-sheet).

## From audition to tracker

1. Choose a strip with **[** or **]**. An empty strip without MIDI output gets an eight-voice Plaits instrument on the first audition or write. An existing strip keeps its instrument, voice limit, effects and mix settings. Use **e** to choose another synth. For large shapes, an FM instrument with sufficient polyphony can play more voices than Plaits. A monophonic instrument is useful for checking the top or bottom of a shape but cannot play all of it.
2. Start with **1–7**. Each key plays one of the seven pads, without writing anything into a pattern. On the left, move up to **Key** and **Scale** and change them with the left and right arrows. The labels across the top follow your selections.
3. When one sounds close, press **t** to cycle through in-key triads, sevenths, ninths, elevenths and thirteenths. **f** opens the family browser. Try leafing through Suspended, Added tones, Altered and Textures. **z** hears the current choice again.
4. Press **Enter** to keep the choice. The working draft on the right can hold 128 slots. Keep trying other pads and adding the ones you like. **Space** plays the whole draft once, **o** loops it and **F8** stops. Starting a preview uses the local transport and disengages external MIDI sync.
5. Try **h** for smoother changes between slots. Use **Tab** to select an existing slot and the up and down arrows to hear its neighbors. **Shift+Up** and **Shift+Down** move a slot. **x** removes it and **d** duplicates it. Tab returns to the shape controls. The draft remains editable until and after you write it.
6. **n** stores a named version. **V** compares versions in the same project. **c** clears the working draft. **Ctrl+Z** reverses an edit and **Ctrl+S** saves the whole project.
7. **!** fits the first loop to a blank project. **N** inserts fresh tracker patterns after the selected section. This is a good default when the current grid already contains material. **i** writes from the cursor instead. **S** opens the tracker without writing.

### Compare with other parts

An empty strip with an assigned MIDI output stays external. Use **Ctrl+O** then **d** to connect and **a** to include chord previews and white-key pads. **Thru** on that panel is for live controller keys. A device may have its own voice limit. Check [external instrument routing](WORKFLOW.md#send-midi-to-external-instruments) before increasing internal polyphony.

Press **b** to switch between **Solo** and **+Song** in Chords, Explore or Saved Drafts. This is a temporary audition setting. It stops the current preview and leaves the mixer's solo buttons alone.

- Solo hears the chosen instrument on its own at the current section's tempo, song grid and swing.
- +Song starts from the tracker cursor. Use **S** to put the cursor where you want to try a part, then **C**, **b**, **Space** or **o**. The preview retains the arrangement's tempo changes, clips and automation. It substitutes the audition for tracker notes on the selected strip. Existing audio clips on the same strip remain audible.
- When you hear an individual slot in the draft pane, its earlier slots offset the start within the backing. A single audition past the end of the song plays by itself. A draft extending beyond the song finishes at the last tempo.
- The preview plays a temporary copy. Stop and replay it to hear changes to the working draft. Neither mode modifies tracker events.

Press **Y** to try the note stack at the tracker cursor as a chord. Choose the strip using **[** and **]** first. Studio uses the section transpose, preserves distinct pitches, uses the highest velocity and keeps the palette's length and gate. Individual delays, probabilities and ratchets are left on the original notes. **Enter** keeps the captured shape. **K** finds compatible scales.

A muted strip, a different soloed strip or an unloaded sample can make preview silent. In silent mode the editor, tracker positions and offline export still work.

## Split a draft across instruments

Start with **S i** if you want a set of sounds. Press **C**, keep at least one chord, then press **Q**. The draft stays editable. This screen lets one player take the bass note while another plays the remaining pitches, or lets you give each voice its own rhythm.

| Key | Layout | What you hear |
| --- | --- | --- |
| 1 | Single | The draft as played on one strip |
| 2 | Split | Lowest note on one strip, upper voices on another. Rejoining the notes gives exactly the draft, including any strum, rests, accents and ties. |
| 3 | Trio | Low note moved to the bass register and held for the slot, inner notes on keys and highest voice on a third strip |
| 4 | Layers | Original performance over a softer sustained version |
| 5 | Roll | Upper voices, a bass part and a softer rising arpeggio |
| 6 | Weave | Like Roll with the arpeggio starting in the middle |
| 7 | Divide | Voices 1, 3, 5… on one strip and 2, 4, 6… on another |

**Space** loops the parts. Press **s** to hear the selected strip, **o** for the original draft, **z** to hear the selected slot or **b** to hear the parts at the tracker cursor with the other strips. Press the same key again or **F8** to stop. Backing temporarily replaces the onsets in those rows of the selected tracks on a copy. It needs enough room in one pattern. This also works when planning to write fresh patterns.

- **↑ ↓** selects a track and **Tab** selects a column. **← →** changes it. **x** switches off a part or enables all its voices. **Ctrl+Z** and **Ctrl+Y** undo and redo changes inside this panel.
- **Voices** counts from the lowest sounding note, after inversions, slash bass and voice leading. Lowest uses that exact pitch. Bass C1 moves the low pitch class to the range C1–B1. Upper omits only the low key. Inner omits both outer keys. Edges uses only those two. **v** opens a picker. **1–9** and **a–d** toggle positions 1–13. A position absent in a smaller chord is silent. **0** clears the picker. **Enter** keeps the selection.
- **Play** starts at Draft, which filters the actual performance. Other styles play the chosen voices independently, with the slot's gate and strum. Stack holds them, Repeat pulses and the arpeggio styles take turns. **Oct** shifts a part by up to three octaves. **Vel** offsets velocity. **Rows** sets the step for a repeating style. Changing it on a held part selects Repeat.
- **[ ]** selects a slot. **f** marks the first and **e** the last to include. **a** returns to the full draft. Each slot keeps its original voice leading even when the range starts partway through.
- A **+** beside a sound means Studio can supply it on a vacant strip. One temporary instrument can be heard alongside the assigned ones. Solo works on each missing instrument. With several missing, **F4** loads the suggested sounds and tries to fit voice counts immediately. This instrument edit remains if you cancel the note transfer. Leave the panel to undo it. Hardware MIDI outputs and strips containing only recorded clips keep their routing.
- Choose **!** for a first loop in a blank arrangement, **N** for new patterns after the current order entry, **i** for empty rows at the cursor or **X** to replace onsets on the selected strips. **r** switches whether global automation and cues follow changed sections. **Enter** writes. Studio asks before adding sounds, replacing notes or editing a linked pattern. **Esc** dismisses a confirmation or leaves. **Ctrl+Z** on the tracker undoes the transfer.

Long drafts split between chords. Cursor writes compensate for the selected order's transpose. Repeated and linked patterns share the edit. To change only one repetition, isolate it with **S u** before opening Chords. The [agent operation](AGENTS.md#split-a-chord-draft-into-parts) uses the same voice and timing calculations.

## Read a tracker part back into Chords

Press **Z** in Chords to bring notes from your controller recording, a MIDI import or an agent's tracker edit into the chord editor. The original notes stay in place.

1. Start at the desired tracker row or press **0** for the whole pattern. **[ / ]** switches strip. **j** and **k** set the first row and the first row to leave out. The reader uses the selected section's transpose.
2. Each row with at least two different keys becomes a slot. If a chord was rolled slowly, press **→** to group attacks across several rows, counted from the first attack. **←** narrows that window. Use **− / +** to change the minimum key count. A minimum of one includes isolated notes.
3. **↑ / ↓** inspects a slot. **z** starts a selection, then move to the other end. Press **z** again to return to the entire reading. **a** plays the original passage, **Space** plays the draft, **o** loops it and **s** plays just the highlighted chord. **b** switches the draft between Solo and +Song. **F4** can increase the strip's polyphony.
4. **n** stores the selection as a separate named idea for **V**. **Enter** appends it to your draft. **Tab** switches to replacing the draft. Review any changes and confirm with **Enter** when prompted. **Esc** backs out. Use **Ctrl+Z** to undo a transfer.

The name is a possible interpretation. Studio matches exact voicings, including altered extensions over a separate bass. If the named chord would change the notes, a custom shape stores the exact pitches. **f** explicitly allows an oversized voicing to lose octave doublings and fit into three octaves. A slot lasts to the next accepted attack. By default the last ends on the first row boundary after release. **t** uses the full range instead.

Look for **≈** before keeping a reading. One slot has a single velocity, gate and strum. For uneven performances Studio uses the highest velocity, fits the gate to the middle of the measured values and flags changes. It also flags ignored attacks, cut commands, notes held from before the selection, probability, repeated keys and ratchets. The source remains available even after a simplified draft is saved.

## Editing a slot

**Tab** changes between choosing shapes and working on the draft. In the draft, **Enter** replaces the selected slot. In the shape pane, **Enter** adds to the end. To change several settings for an existing slot, select it, press Tab to move to the controls, make adjustments and press **r** to replace that slot. **a** adds a copy of the current choice after the selected slot while in draft mode. In shape mode it adds at the end.

| Setting | What to listen for |
| --- | --- |
| Key, Scale | All seven pads and the current draft follow the new center and scale. Saved copies keep their own settings. |
| Quality | The intervals in the chord. The first five choices use the scale. A named shape keeps its intervals even on a different degree. |
| Inversion | Raises lower notes so another voice can sit in the bass. The slash in the displayed name follows the actual lowest pitch. |
| Spacing | Moves individual voices or reduces the number of notes. Compare close, open, wide, drop 2, drop 3, drop 2+4, shell and rootless. |
| Bass | Adds an explicit pitch class below the lowest voice. Auto leaves the voicing alone. |
| Register, Octave | Register moves the palette. Octave moves only this slot. Ion calls MIDI number 60 C3. |
| Length | Time until the next slot, in tracker rows. A newly opened palette starts at one beat. |
| Velocity | How hard the notes strike, from 1 to 127. |
| Gate | Percentage of the time from each note's onset to the slot boundary. Shorter settings leave space before the next slot. |
| Strum | Spread of the attacks, up to 95% of a row. Positive rolls from low to high. Negative rolls from high to low. |
| Smooth | Tries inversions and octave shifts to reduce movement between neighboring voices. Explicit inversions, octave shifts and custom shapes take priority. |
| Shift root | Moves the selected degree a semitone down or up for a chromatic chord. |

Use Shift with the adjustment arrows for larger changes where supported. Moving a chord to fit within MIDI's range can shift its register. The pitch list above the controls is the resulting voicing.

## Shape the movement between chords

Press **C v** with a draft. For a quick start press **g**, compare **A** (before) with **a** (after), then **Enter** to keep the result or **Esc** to leave the voicings alone. The draft stays separate from the tracker. **N** writes the result into fresh patterns.

Each column is a chord. A line follows one key to its match in the next chord. Flat lines show repeated pitches, steep slopes are jumps, and unpaired notes enter or leave. The lines describe voicing. Repeated notes still trigger on each new chord. The **Travel** readout sums semitones moved between matched keys. You can hear a large change in the color of a chord by moving just one note, without changing the written harmony.

| Goal | Controls |
| --- | --- |
| Keep a melody or a bass exactly where it is | **h** holds the highest key. **d** holds the lowest. Set both before trying another fit. |
| Change how it feels | **Tab** selects Flow, Compact or Open. Flow favors small movements, Compact brings voices together and Open leaves more space above the bass. **g** fits the draft. **v** fits just the selected slot. |
| Keep a favorite shape | **l** pins or unpins this slot for **g**. The first chord starts pinned in a multi-slot draft. **w** includes the transition back to the start, useful when looping. |
| Stay in reach | **n** and **t** set lower and upper MIDI limits for new voicings. If a fit is impossible, enlarge the range or release a lock. Pinned chords can remain outside the range. |
| Move a single note | **← →** change slot and follow the nearest pitch. **↑ ↓** select a voice, or click a note. **+ −** move it by an octave. **[ ]** rotate an outer note. **Page Up / Down** move the whole chord. |
| Hear the difference | **z** auditions one note, **Space** one slot, **a** the change into that slot and **o** the whole loop. **A** and **O** play the originals. **b** includes the arrangement. **m** toggles hearing each change automatically. **F8** stops. |
| Keep exact octave choices | **f** fixes the current slot. A dot marks a stored voicing. **x** releases this one, **X** releases all. Released slots follow the normal settings, including Smooth. |
| Try again | **r** resets one slot to the original sound. **R** resets all. **Ctrl+Z / Ctrl+Y** step through local edits. **Enter** commits the draft as one undoable project change. |

The fitter searches up to 36 alternatives per unlocked chord and weighs the whole route, including the return when enabled. It keeps the tones, any doubled pitch classes and an explicit slash bass. Positions like “voice 3” in the performance grid always refer to the third lowest key **after** voicing. Changing the chord's quality, bass, inversion or spacing starts a new shape. Timing edits keep the octave choices.

Locks and pins are for trying fits in this panel. Stored octave choices travel with a saved idea, pad or draft and take priority over **Smooth**. The panel only stages draft edits. **F4** adjusts the actual instrument's voice count, and the first audition on an empty strip can load Plaits. Those instrument changes have their own undo.

## Change how a chord is played

Press **G** in Chords. Start with **1–8** or **Tab** and listen for a style you like. **Space** hears the current edit, **o** loops it, **c** compares with the original and **v** tries your pending change in the working draft. **b** switches backing, **F8** stops. For a selected slot the preview takes its place. From the shape controls the preview tries the new shape after the other slots.

| Key | Style | What to listen for |
|---|---|---|
| **1** | Stack | One attack spread by the existing strum over the length of the slot |
| **2** | Pulse | Repeat all voices on every step |
| **3 / 4** | Up / Down | Move through the actual keys from one end to the other |
| **5** | Bounce | Go up and back without doubling either turning point |
| **6 / 7** | Outside in / Inside out | Alternate the outer voices toward the center, or reverse that order |
| **8** | Bass + upper | Alternate the lowest voice and the rest |
| **9** | Custom | Return to your last grid edit in this panel |

Use **[ ]** to set rows per step. **− +** change the slot length by a row, **Page Up / Down** by a beat. **f** fits one displayed cycle up to 512 rows. Each slot starts at step one. The cycle repeats to fill a long slot. A short slot cuts off the last step at its end. Dimmed columns show what lies beyond it. The tracker grid, swing and tempo still determine actual time. A seven-note chord can take more than one beat to finish playing.

### Edit the grid by ear

Click a note or use the **arrows** and **a**. This copies the current style to Custom. Voice 1 is always the lowest sounding key, even with an inversion, a slash bass or smooth voice leading. If a copied position is higher than a new chord's last voice, it plays the top key once. **k** cycles all, lowest, highest, upper and outer voices. These groups follow the changing size of the chord.

- **h** plays all voices. **x** rests. **t** extends the preceding step, including a rest. The first step needs a new attack or a rest. A tie holds through to the gate of the last tied step.
- **d** duplicates a step. **Delete** removes it. Custom holds 1–32 steps. **e** copies the displayed style again if you want a new starting point. A held stack becomes a first step and ties, up to 32 steps.
- **j / J** lower or raise emphasis in velocity units. **g / G** shorten or lengthen the gate. Shift with vertical or horizontal arrows does the same. **0** clears both overrides. A multi-note step uses the slot's strum.
- **Backspace** or **Ctrl+Z** undoes a grid change. **Ctrl+Y** redoes it. **Esc** leaves the style unchanged. **F4** fits the largest attack to the strip when the engine allows it. Physical held pads still play the complete shape. Timed pads, take review and the tracker follow the play style.

**Enter** updates the selected slot. On the shape controls, **Enter** keeps the style in the palette and a second **Enter** adds the chord. **y** switches to the whole draft. Listen, then press **Enter** to apply the rhythm alone to every slot as one undoable edit. Each slot keeps its pitches, length, strum and dynamics. Save a named draft with **n** before comparing two treatments. The tracker only changes when you write.

## Find a sound without knowing its name

Press **/** on Chords. Start with **Tab** to change the size or character, then use **↑ / ↓** or click a result to hear it. **Space** replays the choice. **o** compares it with the chord you started with. **b** toggles the arrangement behind the preview. Use **Enter** to bring the choice back to the palette, then **Enter** again to add or replace a slot. **Esc** closes the finder without choosing. You can also pin a result with **\***.

| Goal | Action |
| --- | --- |
| A fuller sound | **Tab** cycles Any, Simple (up to three notes), Color (four), Rich (five or more), Airy (suspended or stacked fourths or fifths) and Tense (altered, diminished, augmented or cluster). **Shift+Tab** goes back. |
| A wider choice | **k** switches between in-key and chromatic results. **/** searches names, family and sound descriptions such as `velvet` or `maj9`. |
| Keep some notes or avoid others | Click a pitch, or select it with **← / →** and press **x** to cycle through keep, avoid and clear. **+** and **−** toggle either filter directly. **y** takes the pitches from the original chord. |
| Fit what is already in the tracker | **Y** takes pitches held at the start of the current tracker row across pitched strips. This uses scheduled notes including transpose, probability, gates and cuts. It ignores mix mutes and does not analyze audio clips. |
| Preserve a melody or bass | With the desired pitch selected, **t** chooses the top, **s** the bass and **r** the root. **T** asks for an exact top MIDI note, including the octave. **1–7** select a scale degree as root. **0** removes the root restriction. |
| Change spacing or fit the instrument | **v** or **[ / ]** changes voicing. Auto tries full shapes in several spacings and inversions. **l** limits results to the current instrument's voice count. **F4** can raise that count for a larger chord. |
| Start over | **c** or **Backspace** clears the filters. If no results match, first try **k** or remove one restriction. |

### Search with a controller

Press **g** in the finder to cycle **Off → Keep → Top → Bass → Off**. Use the selected strip's MIDI channel. In Keep mode, play one or more overlapping notes, then release. The group stays in the filter until you play a new one. Top takes the highest note including its octave. Bass takes the lowest note in any octave. You can browse with the arrow keys while the notes are up.

The finder checks what the chord will actually play after inversion, voicing and optional smooth movement from the preceding slot. When searching from an existing slot it keeps the timing and touch of that slot. In a wide terminal the detail panel shows the keyboard, the role of each tone and which notes changed.

## Choosing complex chords

- In **f**, Left and Right choose a family. Up and Down audition shapes. Use **1–7** to try a different degree and **Enter** to take that shape back to the main screen. Esc cancels the selection. A second Enter on the main screen keeps it in the draft.
- **\*** pins or unpins a shape. Press **P** for up to 32 project favorites. A favorite stores the degree and settings relative to the current palette. Use a named draft when the original key also matters.
- **J** accepts a chord name. For example, `Dbmaj9(#11)/Ab` selects the altered major ninth and adds a low A-flat. ASCII and Unicode sharps and flats are accepted. A slash followed by a number belongs to the quality, as in `6/9`. A slash followed by a letter chooses a bass. Accepting the prompt auditions, then Enter keeps the choice.
- **j** takes an exact quality ID from `ion-song harmony`. This keeps the current root. **k** accepts 1–12 distinct semitone offsets from 0 to 36, separated by spaces. Include zero to hear the root. Omitting zero is useful when another instrument supplies the root.
- The catalog has 110 choices including scale-dependent stacks, altered and extended shapes, suspended chords, added tones, quartal and quintal shapes and custom intervals. The 14 scales and eight spacing choices are available to agents and the terminal alike.

## Build a complex chord by ear

Open a shape in **C** and press **u**. Changes in the builder are a scratch copy. You can experiment without replacing any draft slot. Press **o** to hear the original, **Space** for the edit and **b** to compare with the arrangement. **Backspace** reverses the last builder change. **r** returns to the starting shape.

- In this view **1–7** add or remove tones on a single root. The cards show the notes for a root, third, fifth, seventh, ninth, eleventh and thirteenth built from the selected scale. A shifted root shifts these pads by the same amount. Start with the fourth or fifth card to try a richer version. Press the same number again to take that tone out.
- Click any cell, or move with the arrows and press **a**. Filled cells belong to the chord. The description underneath tells you what to listen for and whether that note is in the selected scale. Three rows cover 0–36 semitones above the root. The sounding pitches at the top include octave shifts, inversion, spacing and bass.
- **Tab** or **Shift+Tab** moves between included tones. **Shift+Left / Right** moves a tone by one semitone, **Shift+Up / Down** moves it between octave rows. The lower row has the higher pitches. **+** doubles a tone an octave above and **-** an octave below. **x** removes the selected tone.
- **i** tries another inversion. **v** cycles spacing. Shell and rootless spacing can leave out some selected tones. **s** chooses the highlighted pitch as an extra low bass. Press it on the same pitch again to clear the bass.
- In a terminal at least 31 rows high, the keyboard compares the original and edited pitches. Circles are common notes. Plus and minus signs are changes from the original.
- **Enter** takes the edited shape back to the palette. Another Enter adds or replaces a slot. Esc cancels. Use **\*** on the main screen to keep a favorite.

### Make sure the whole chord sounds

When the selected strip has fewer voices than the chord, **F4** raises its polyphony to fit and switches off FM mono if necessary. This changes the strip and is undoable with Ctrl+Z. The builder's Esc discards its scratch copy only. FM and Sampler have up to 16 voices, Plaits and Chip have eight, and Acid is monophonic. If the requested count exceeds the engine's maximum, Studio leaves the strip alone. Changing a playing passage can need extra voices for release tails.

### More complex symbols

**J** also accepts a group of modifiers after a known chord. For example, `D♭maj9(♯11,13,no5)/A♭` combines several changes with a slash bass. Studio may display a shorter equivalent name. Alterations such as `b9` replace the natural extension when present. A prefix of `add` keeps the existing extension and adds the new tone. `no5` or `omit5` removes the fifth. The resulting pitches are visible in the builder. If there is no short name, brackets show exact semitone offsets.

## Using a controller

Choose the instrument's input channel on **T** first. **~** opens the MIDI monitor. If multiple strips share the same channel they can sound together in normal live play. The tracker itself addresses strips directly.

| Mode | How to use it |
| --- | --- |
| Normal | The synth responds to the controller as in Ion. The draft stays untouched. |
| **F9** on Chords | In the default Held mode, white keys in any octave play degrees 1–7 directly from the controller. Velocity and duration follow your hardware. Black keys are silent on the pad channel. Press F9 again to exit. |
| **F3** on Chords | Capture a series of full voicings or white-key pads. Pause, review and append to the draft in one edit. |
| **H** | Switch between Held and Timed pads. Timed mode auditions through the local transport with the slot's gate, length, strum and optional backing. Releasing the last trigger can shorten the preview. |
| **g** | Listen to a chord you play. Hold the first note while adding others. The group remains available when you release all keys. The next group starts on the next attack. Enter keeps the captured shape. Up to 12 distinct notes spanning three octaves are supported. Press g to leave. |
| **K** | Compare keys and scales against the last captured group, or against the working draft when no group is available. Up and Down select a match. Enter applies it to the draft. Esc leaves the key alone. |
| **F9** on Tracker | Record the actual incoming notes, either step by step or during playback. This is separate from the Chords pad mode. |

Held pads work over local playback or an externally clocked song. Press **F5** or start your clock source, then play the white keys. Each pad starts the whole voicing together. A pitch shared by overlapping keys stays down until the last one is released. Changes to key and shape apply on the next key press. An unmapped sustain pedal holds released pads. Changing mode or leaving Chords releases them. The instrument's voice limit still applies. Enter stores the current choice for the draft, which stays separate from live performance.

Chord recognition checks pitch classes, bass, omissions of the fifth and the actual register. A name is a possible reading of the notes. When a named shape cannot reproduce your exact voicing, Studio uses custom intervals to preserve what you played. Leaving the Chords screen releases its capture mode.

## Map your own chord pads

Use **C y** for a page of 16 independent chords. This is useful when you want a different complex shape under each finger, or when your controller sends drum pad notes. Choose the strip with **[ ]** on the main Chords screen first. The upper right of each pad shows the hardware note. At 80 columns and above it also shows the MIDI number. The smaller number at the left is the pad number.

1. Find a sound you like in Chords. Press **y**, select a pad with the arrows and press **r** to assign the current shape. **J** lets you assign a chord symbol directly. **i** fills My pads with the current shape on all seven scale degrees. It asks before replacing an existing page.
2. Press **l** on a pad and touch its hardware key. For a whole set, press **k** and play the triggers in order starting at pad 1. **Enter** keeps a partial mapping, the sixteenth key completes the mapping automatically and **Esc** cancels. Duplicate presses in that pass are ignored. The entire pass undoes together.
3. Press **F9** to play on the selected input channel. Mapped keys hold chords while pressed. **t** allows unassigned keys to play ordinary notes on that same strip. It starts off. You can play over an externally clocked arrangement. For hardware output enable preview on **Ctrl+O**. An unmapped sustain pedal works with both kinds of keys. A held pitch shared by several keys releases when its last owner lets go.
4. **Enter** adds the highlighted chord to the draft. Or press **F3** to [record a take](#record-a-chord-take) with the displayed page. The recorder takes the chord trigger velocity and ignores single through notes. Each pad carries its own length, gate, strum and play style. **F3** pauses, Enter keeps a take and Esc discards it. You return to the same page.
5. **Esc** or **y** returns to Chords. Hear the working draft with Space. Use **N** for fresh patterns when ready. Save with **Ctrl+S**. The map belongs to the project. F9 monitoring and learning switch off when you leave the page.

| Goal | How |
| --- | --- |
| Hear the programmed rhythm | Press **1–8** for pads 1–8 or `! @ # $ % ^ & *` for 9–16. Click a pad or press Space to play the selected pad. These use the local preview transport, unlike a held MIDI key. **b** includes the arrangement and **F8** stops. |
| Use other collections | **Tab** cycles My pads, Draft, Favorites and Scale. **[ ]** change pages of a longer draft or favorites list. All share your learned triggers. Press **i** to copy a whole page into My pads. |
| Copy one shape | **c** on a chord goes to My pads with a copy. Choose the destination and press **V**. **Shift+arrows** swap shapes and labels on My pads. The hardware mapping stays in place. |
| Refine a sound | **e** returns a chord to the main palette. Use **u**, **/** or **G**, then return with **y** and update the selected pad with **r**. **n** labels a pad. **x** clears the sound and label while retaining its learned note. |
| Set exact triggers | **g** enters one MIDI number. If another pad has it, the two swap triggers. **j** sets the first of 16 consecutive notes. The default is 36–51. |
| Avoid dropped voices | **F4** tries to raise the instrument's voice count for the largest chord on the page. Simultaneous pads and release tails can require additional voices. |

Pad shapes follow the working key, scale and register. With Smooth on, live pads use the end of the working draft as their common starting point. A take uses that point when armed. The ordered draft can then choose a different inversion for each transition. Use explicit voicings or turn Smooth off to keep the same register. Personal assignments are independent of later changes to the source slots and favorites.

### Record a chord take

You can build the draft without reaching for the terminal after each chord.

1. Choose a strip, set **Length** and **Gate** and press **F3** in Chords. Arming an empty strip without MIDI output sets up Plaits. Play a chord, lift your fingers, then play another. The take uses the selected strip's MIDI channel. The notes can roll in as long as some keys overlap. Studio remembers the highest velocity and all distinct pitches in each group, up to 12 across three octaves. An unmapped pedal sustains a group until pedal up or the next group.
2. For one-finger input, start in **F9** pad mode or press **Tab** inside the take. Each new white key captures one degree with the current shape, spacing, bass and strum. Legato presses still count as separate slots. Black keys are silent. Tab switches back to ordinary keys. You can mix both sources in one take. Pad monitoring plays all pitches together. The preview uses your strum and the draft's Smooth setting in sequence.
3. Play at your own pace for even steps, or run **F5**, **F6**, **F7** or an external clock while capturing. **t** switches between even steps and played timing. You can decide after playing. The timed option measures from the first attack of each group to the next, rounds boundaries to tracker rows, and uses release time to set the gate. It includes repeated passes through a loop. The final slot uses its own release. Lengths stay between one and 512 rows. Groups played with the transport stopped keep the palette settings.
4. **F3** pauses for review or resumes a take. **Space** hears only the captured slots and **o** loops them. **b** toggles the arrangement from the cursor. The audition accounts for voice leading from the existing draft. **Up / Down** picks a slot, **z** hears it and **x** removes it. **F4** fits available voices to the largest captured chord.
5. **Enter** appends the take to the end of the working draft. **Ctrl+Z** reverses the whole append. **Esc** discards the temporary slots. Instrument changes remain separate edits. The take only becomes part of the project when appended. Save the draft with **Ctrl+S** and use **i** or **N** when you want tracker notes.

## Comparing versions

**V** lists the working draft and up to 16 named copies. The right-hand pane shows the selected copy's key, scale and slots. Up and Down choose a version. **Space** hears it once and **o** loops it. Press the same key again or use F8 to stop. **Enter** recalls a selected copy into the working draft. **Esc** returns without recalling. In this browser **n** stores the current working draft, **r** renames a saved copy and **x** deletes a saved copy. Remove or recall can be undone.

Each copy includes its key, scale, register, Smooth switch and slot settings. Instrument, tempo, meter, swing and mix are shared with the project so you can compare drafts through the same sound. Write a draft to a separate strip or pattern when you want a permanent arrangement part.

## Writing safely

- **!** starts at row zero and makes the pattern exactly as long as the selected draft. It uses the existing pattern's ID and name. A long draft splits at slot boundaries. It requires one untransposed section, one pass, and no placed notes, cuts, audio, automation or pinned cues. Unused patterns and inbox tasks are safe. Use **Q**, **!**, **Enter** for a first loop across instruments.
- **i** checks the destination and refuses to replace any note or cut on the selected strip in the target rows. It extends a short pattern when possible. It accounts for the selected section's transpose. Every linked occurrence of that pattern uses the new notes.
- **X** requires typing `YES` before replacing note onsets inside that range. Other strips, clips and automation are retained. For one use of a linked pattern, select the repetition with **[** or **]** and press **e** on Arrange before writing. The same operation is **u** in Tracker command mode.
- **N** inserts fresh patterns after the current order item, inheriting its tempo setting. Long drafts split at slot boundaries into patterns of at most 512 rows.
- The result is regular polyphonic tracker data with velocity, gate and delay. Later changes to the draft leave previously written notes alone. Editing the tracker also leaves the draft intact.

## Agent interchange

`ion-song chord 'Dbmaj9(#11)/Ab'` resolves one symbol to relative settings, intervals and pitches. Supply `--key`, `--scale`, `--octave`, `--inversion` or `--voicing` to inspect it in context. Use `ion-song identify` with a single group of held MIDI pitches to check names and possible scales. See the [agent reference](AGENTS.md) for draft edits and project handoff.
