# Testing ion 2.0

2.0 is a big step: try it in this order and stop wherever you like. About 40 minutes for all of it.

Your 1.0 projects open in 2.0, but once saved there 1.0 can't read them. To keep one for 1.0, copy its folder first.

## 1. Open the demo (5 min)
1. `ion --version` prints `ion 2.0.0`.
2. `ion --project "demo v2.0.0"` opens a garage track Claude's guide builds. **F5** plays it from the start, **F8** stops.
3. **Shift+A**, then **Shift+H**: the whole song from above, with its section names. Arrows move, Enter opens the tracker there.
4. **Shift+T**: the seven tracks. **←→** on one moves its fader while it plays.
5. **Ctrl+K**, type `reverb`: does it find what you'd expect?

## 2. Play from the computer keyboard (5 min)
1. **Shift+S** (tracker), arrow to track 4 (Keys). `z s x d c v g b h n j m` plays an octave, `q 2 w 3 e r…` the next. Hold a key: does the note last until you let go?
2. **[** and **]** change the octave.
3. Press **Enter** (Edit on) and type a few notes: they're written at the cursor. While the song plays (**Space**), they're written where it is.
4. **Alt+e** opens the instruments. `` ` `` then `e` does too. `` ` `` twice makes letters shortcuts again on this page.
5. **Tell me:** does Alt get in the way of anything in your terminal or window manager?

## 3. The OXI (5 min)
1. Open an older project, `ion --project "demo v1.0.0"`. All eight tracks should play from the OXI as before.
2. Start the OXI's clock with a 2.0 song open: **F10** makes ion follow it.

## 4. Your samples (10 min)
1. **Ctrl+B**. If your folder isn't there yet, add it in Browse → Settings and scan with **r**. The first scan listens to every file and takes a minute or two.
2. **/** and try: `kick is:dark is:short` · `vocal fits:Am` · `genre:garage bpm:128-136 is:loop`. Moving plays the file.
3. **y** on a file lists what sounds most like it. Is it right often enough to be useful?
4. Pick a loop, choose a track with **1–8**, **c** puts it in the pattern. Change the tempo: it should follow without changing pitch.

## 5. More tracks (5 min)
1. **Shift+T**, **a** a few times, then **d** on a busy track to copy it. Watch the CPU figure at the top.
2. **f** freezes a track (❄). Change its sound: it should thaw by itself.

## 6. A song with Claude
Start Claude Code in `~/projects/ion` and describe what you want: mood, tempo or a reference, what must be in it, how long. For example: *"A slow, dusty house track around 118, warm keys, a vocal from my samples, five minutes, quiet ending."*

Open the project it names, let it play, and ask for changes while it's open.
**Tell me:** what did you have to fix by hand that Claude should have got right? That's what the guide needs next.

## What to look out for
- Clicks or dropouts, and how many tracks were playing.
- Any key that did something you didn't expect, and on which page.
- Text that's cut off at your terminal's size.

## Known gaps
- No recording of notes from several computer keys with different velocities: they share one, set with `\` on the instrument page.
- Multisampled instruments have one velocity layer.
- Claude measures the mix, it doesn't hear it. Trust your ears over its numbers.

## Rolling back
```
~/projects/ion/scripts/use-version.sh 1.0.0
```
