# Build a song with ion

For an agent asked to make a track. One edit builds a whole song. Then you listen, correct it and hand it over. [`examples/song.json`](../examples/song.json) is a complete one: read it before writing your own.

`ion` below means `./run song --compact` from the repository, or `ion-song --compact` once installed. The MCP tools do the same under `ion_*` names. Everything the user can hear, they can edit in the program: nothing you make here is a rendered file.

## 1. Agree on the idea

Get from the user's description to: tempo, swing, key, the four to eight parts that carry it, and how it moves from start to end. Ask only when the answer would change the song (a genre you can't place, whether to use their vocal). Otherwise choose, say what you chose in a sentence, and build. It's quicker to change a song than to discuss one.

## 2. Choose sounds

```sh
ion sounds --short                 # every instrument sound, by family: tracks[].sound
ion kits                           # drum kits: tracks[].kit
ion effects                        # every effect and its presets
ion samples --roots                # the user's sample folders
ion samples --lines --query "kick is:one-shot is:dark genre:garage" --limit 15
ion samples --lines --query "vocal is:loop fits:Am bpm:125-138" --limit 15
ion multisamples                   # instruments recorded note by note: tracks[].multisample
ion patches --query "warm pad" --limit 10     # DX7 voices: tracks[].sound = "dx7:N"
```

Prefer the user's own samples for drums, vocals and texture: they chose them. Use the instruments for what plays notes, so the user can change the notes.

- Sample words are plain (`kick`, `closed hat`, a folder's name). `is:` takes dark, bright, short, long, punchy, soft, noisy, tonal, sub, busy, sparse, loop, one-shot. `fits:Am` finds what sits in a key, `bpm:125-138` loops near a tempo, `--like FILE` what sounds alike. When a search finds nothing it says which word ruled everything out.
- Each line shows kind, length, loudness and brightness. You can't hear the file, so choose from these, and pick files from one pack for a kit that belongs together.
- `folder` plus the name on the line is the full path. Give full paths in edits.
- `ion phrases FILE` shows what's inside a recording: where each phrase starts, how long it lasts and its strongest pitches. Look before you build harmony around a vocal, or chop one.
- `genre:` reads the library's own genres. A plain word looks in names, folders, packs and tags too.

## 3. Write one edit

```sh
ion schema edit --short            # every operation and field, one line each
ion new "After Rain" song.json --dry-run
ion new "After Rain" song.json
```

A dry run names every mistake at once. The parts of an edit: `song` (bpm, swing), `tracks` (sound, name, `params`, `inserts`), `inserts` for the master and groups, and `ops`, which run in order.

**Tracks.** Use as many as you need, up to 256. Name each for its part: the name decides how it's balanced (kick, bass, keys, pad, lead, vox, perc, fx). Put the kick on its own track, so the bass can duck from it: `"duck.source": 1, "duck.depth": 7`. Everything on a channel is in `params`: `ion catalog mixer --short`. Turn on a high-pass for chords and pads (`eq.hp.on`, `eq.hp.freq` around 160). Send B is the reverb, send A the delay.

**Drums** are lines, one per pad, by name. `x` is a hit, `X` an accent, `o` a ghost note, `.` a rest:

```json
{"op": "steps", "pattern": "drop", "track": 2, "repeat": 4, "lines": {
  "snare": "....x..o.o..x...", "closed": "..x..xo...x..x.x"}}
```

Pads take their file's name, a piece (kick, snare, clap, rim, closed, open, perc) or `pad 3`. One character is a row, 16 rows a bar.

**Notes** are lines too, one word a row: `A0 . . C1:v80 - .`. `-` holds the note. `[Am9]` is a chord, `stride` the rows per word, `:v` velocity, `:p` chance, `:d` a late start (0 to 1 row). **C3 is middle C (60)**, so a bass lives between E0 and G1, chords around C3, a lead above.

**Key.** `"song": {"harmony": {"key": 9, "scale": "minor"}}` is A minor (C is 0). Set it: the user's chord tools and scale colours follow it.

**Loops** follow the song's tempo, and `key` shifts them into yours: `{"op": "loop", "pattern": "drop", "track": 5, "file": "…/130_Amin_vox.wav", "key": "Am"}`. Single hits and risers go in with `clips`, giving `file`, `track`, `row` and `length`.

**Chopping a vocal.** Take phrases from `ion phrases`, and place each with its `offset` and `seconds`. It stays in time and plays once, as long as it lasts:

```json
{"op": "loop", "pattern": "voice", "track": 8, "file": "…/120_Fmin_vox.wav", "key": "Fm", "row": 8, "offset": 4.99, "seconds": 1.79},
{"op": "loop", "pattern": "voice", "track": 8, "file": "…/120_Fmin_vox.wav", "key": "Fm", "row": 40, "offset": 3.90, "seconds": 0.87}
```

Leave gaps between phrases, answer them with another part, and keep the whole line for one place in the song. For stutters, repeat a short piece with a smaller `length`.

**Space.** The reverb and delay are returns that tracks send to. `reverb.fx1.decay` sets how long the room rings, `delay.fx1.division` the echo's time (`ion params NAME reverb --short` lists them). They only return the effect, whatever `mix` says. Duck them from the kick like a track, and high-pass them (`reverb.eq.hp.on`).

**Movement.** `{"op": "curve", "action": "draw", "target": "track4.eq.lp.freq", "wave": "ease", "from": 0, "through": 256, "a": 1200, "b": 14000}` opens a filter over the first 16 bars. Give a `pattern` to draw inside one pattern.

**Arrangement.** Patterns of 64 rows (four bars) keep every section easy to edit. Copy one, change what differs, and set the order once at the end:

```json
{"op": "order", "action": "set", "items": [
  {"pattern": "intro", "label": "Intro", "repeat": 2}, {"pattern": "drop", "label": "Drop"}, "drop_b", "drop", "drop_b"]}
```

A label starts a section. Entries without one belong to it.

What separates a song from a loop:

- Every eighth bar does something: a fill, a missing kick, an open hat, a turned bass note. That's what `drop_b` is for.
- Sections differ in which tracks play, not just in volume. Bring the drop in by taking the low end away first.
- Something enters or changes at every section, and the last drop has a part the first didn't.
- Velocities vary. Ghost notes and accents, softer second chords.
- Bass and kick leave each other room in time, not just in EQ.
- Leave space. Five parts that answer each other beat ten that play at once.

## 4. Balance, then listen

```sh
ion balance "After Rain" --loud -14
ion listen "After Rain" --picture mix.png
```

`balance` sets every fader for its part, evens out the pads in a kit of the user's samples, and `--loud` brings the mix up to a loudness (−14 LUFS is about what streaming plays; leave it out to keep headroom). It hears the song a few times, so a four-minute one takes a minute or two. Say `--role 6=pad` when a name doesn't tell. Running it again replaces faders you set by hand, so balance first and adjust after. To ride a level inside the song, automate `trackN.trim`: the fader stays free for the mix.

`listen` is your ear. Look at the picture, then read:

- `notes`: what's wrong, in words. Deal with these first.
- `sections`: the level and brightness of each, and which tracks carry it. A drop should stand 4 dB or more over what comes before.
- `mix.bands` beside what records usually have. More than about 7 dB away is worth a reason.
- `tracks[].clear`: how much of a track isn't covered by others, and by what. Under 60% it's hard to hear: raise it, move it to another octave, or thin what covers it.
- `low_end_clashes`: two parts sharing the bottom. Duck one, or move its notes.
- `energy` and `clear` are measured after the track's own EQ and effects.
- `limiter_db` over 6: too loud for its mix. Balance to −16, or turn the drums down.

Correct it with small edits and listen again. Two or three rounds are usually enough. `--from ROW --end ROW` hears one section, quicker. `ion doctor NAME --level warning` finds silence, missing files and clashing voices.

You don't hear it: you measure it. Tell the user so when you hand over, and take their ears over the numbers.

## 5. Hand it over

Tell the user the project's name, the idea in a sentence, the sections, and one or two things worth trying. They open it with `./run --project "After Rain"`. **Space** plays, **Shift+A** is the arrangement, **Shift+T** the tracks, and **Ctrl+K** finds everything else.

If they have it open, your edits appear in it as one undo step, while it plays:

```sh
ion live "After Rain" show --row 256 --track 3     # move their cursor to it
ion live "After Rain" play --row 256 --end 512 --loop
```

## Changing it together

`ion brief NAME --at ROW --track N` gives the lines at a row, ready to edit: change one and send it back in `ops` with the `revision` from the same reply. `apply` changes only what you send:

```sh
echo '{"params": {"track6.fader": -4}}' | ion apply "After Rain" -
```

| They say | Try |
| --- | --- |
| warmer | less at 2–5 kHz (`eq.b2`), drive `touch`, a lower low-pass, slower attack |
| muddy | high-pass chords and pads higher, less reverb on them, bass in fewer notes |
| more energy | more hats and a busier second half, not more volume; shorten the break |
| boring | change the turn at bar 8, swap a sound in the second drop, take something out |
| more human | swing, `groove`, velocities, ghost notes, a few `:d0.1` late notes |
| the bass isn't there | an octave up or a sound with harmonics (`organ_bass`), drive; small speakers lose everything under 80 Hz |
| airier | a brighter sound to begin with: `ion sounds --short`, or `patches --query "is:bright"`. EQ can't lift what isn't there. Then a high shelf (`eq.hs.gain` 3), an octave up on every other chord |
| dusty, lo-fi | tape wobble: a `chorus` insert with `mix` 1, `width` 0, `rate` 0.6, `depth` 0.2. Drive `touch`, a low-pass near 6 kHz, vinyl or room noise from their samples, quietly |
| dreamier | longer reverb send, wider pad, delay on the lead, fewer drums |

Before a large change, `ion fork "After Rain" "After Rain B"` keeps both. `ion history` and `restore` bring back any earlier version. `ion render NAME out.wav --stems folder` makes files. A set of heavy tracks can be frozen with `ion freeze NAME 4 7`: they thaw by themselves when edited.

Every field and rule is in [the full contract](AGENTS.md).
