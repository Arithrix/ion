# ion

**Make music in a terminal: synths, samples, a tracker and a mixer, on as many tracks as your computer can play.**

ion is a complete program for writing songs on Linux. Play its instruments from a MIDI keyboard, a hardware sequencer or the computer's own keys; write notes in a tracker or a piano roll; drop in loops that follow the tempo; arrange, mix and export. An AI agent such as Claude can work on the same song: describe what you want, let it build a first version, then change anything in it yourself.

![A song in the tracker: drums by name, a bass, chords and a lead](docs/screens/drop.svg)

![The same song from above: its sections and what every track plays](docs/screens/song.svg)

## What's in it

**Seven kinds of instrument**, any of them on any track:

| Instrument | What it is |
|---|---|
| **FM** | Six operators, loads DX7 patches (`.syx`), on [Synth_Dexed](https://codeberg.org/dcoredump/Synth_Dexed), with a simple front panel |
| **Plaits** | The Mutable Instruments Plaits oscillator, polyphonic: all 24 models |
| **ACID** | A 303-style bass on [Open303](https://github.com/RobinSchmidt/Open303). Ties slide, high velocities accent |
| **CHIP** | A lo-fi wave synth: a small wavetable you shape while it plays |
| **Drum Sampler** | 16 pads with tuning, envelopes, filters and choke groups, and six synthesized kits |
| **Sampler** | One sample across the keys, or up to 16 recorded note by note, with loop, envelope and filter |
| **Audio** | Loops and recordings as clips. Loops stretch to the song's tempo and key |

- **72 ready sounds and six drum kits**, all made by the synths, so there's something to play from the start.
- **A tracker** with chords in a cell, delays, chance, ratchets and written note lengths, a piano roll and drum grid, groove, and automation of any control.
- **Chords:** scales, voicings, a sheet you type (`| Am9 | Fmaj9 |`), suggestions for what comes next, and ways to split a progression over tracks.
- **Arranging:** patterns, sections, tempo changes, song-length audio, takes and punch-in recording.
- **Mixing:** EQ, ducking and three effects on every track, groups, delay and reverb, a master with a limiter, loudness and spectrum. Compressor, multiband, dynamic EQ, transient shaper, drive, chorus, delay and reverb.
- **Your sample library, searchable by sound.** ion listens to every file once. `kick is:dark is:short`, `vocal fits:Am bpm:120-130`, or "more like this one".
- **Up to 256 tracks**, over several processors. Freeze the heavy ones.
- **Undo for everything**, autosave, versions you can go back to, projects as readable JSON.

## Making songs with an AI agent

Start Claude Code (or any agent that can run commands) in this folder and describe a song:

> Build me a late-night two-step garage track, warm electric piano, chopped vocal from my samples, about three minutes.

It reads [AGENTS.md](AGENTS.md), chooses sounds and samples, writes the parts, balances and measures the mix, and tells you the project's name. Open it with `./run --project "the name"` and change what you like. While it's open, the agent's further edits appear as you listen, and each is one undo.

For clients that speak MCP, see [Connect an agent](docs/MCP.md). Everything runs on your computer. What your agent reads (song data, file names) goes wherever that agent sends its messages.

## Getting it running

You need Linux with **PipeWire**, a 64-bit x86 CPU from 2013 or later (use the `portable` preset for older ones), and a terminal with truecolor and a mouse, 80 × 24 or larger. 110 columns or more shows more at once. ion is developed on MX Linux (Debian 13).

To build it: CMake 3.25+, Ninja, a C++20 compiler (GCC 14), and the PipeWire and ALSA headers. Everything else is in `third_party/`. Python 3 is used by the tests and the MCP server.

```sh
sudo apt install build-essential cmake ninja-build pkg-config libpipewire-0.3-dev libasound2-dev python3
sudo apt install librubberband2          # optional: loops keep their pitch when the tempo changes

git clone https://github.com/Arithrix/ion.git
cd ion
./run                                    # builds it the first time, then starts it
```

For glitch-free audio your user should be allowed real-time priority, usually by being in the `audio` group. Run the tests with `ctest --preset release`.

```sh
./run                                    # the last project
./run --project "my song"                # open or create one
./run --syx rom1a.syx                    # add a DX7 bank and play it on track 1
./run --list-midi                        # MIDI inputs; --midi OXI connects those with OXI in the name
./run song --help                        # the command line for songs
```

ion comes without samples or DX7 patches. Add your sample folders under Browse → Settings, then scan them under Browse → Samples.

## Finding your way

The top line has five workspaces, and the pages of the open one:

| | |
|---|---|
| **Song** | the order of sections, chords, the pattern pool, cues |
| **Edit** | the tracker and piano roll, audio clips, automation, recording |
| **Sound** | tracks, the instrument, modulation, effects, MIDI out |
| **Mix** | mixer, the master bus, a checker, export |
| **Browse** | sounds, samples, projects |

- **Ctrl+K** finds any page, track or command. It's the only key you need to remember.
- **Letters play notes** on the tracker and instrument pages, in the layout trackers use (`z s x d c` … `q 2 w 3 e`). Shortcuts on those letters take **Alt** there.
- **Space** plays, **F8** stops. **Enter** on the tracker switches writing on and off. **Ctrl+S** saves, **Ctrl+Z** undoes. **?** shows the keys of the page you're on.
- The mouse works everywhere: click, drag, wheel.

| Path | What |
|---|---|
| `~/ion/projects/` | songs, a folder each |
| `~/ion/kits/`, `~/ion/presets/`, `~/ion/exports/` | drum kits, presets, rendered audio |
| `~/.config/ion/config.toml` | settings, also on the Settings page |
| `~/.local/share/ion/` | the library's indexes |

`ION_HOME` puts all of it under one folder instead.

## Documentation

- [A tour with pictures](docs/TOUR.md) · [Editing and transport](docs/WORKFLOW.md) · [Chords](docs/CHORDS.md) · [Mixing and recording](docs/AUDIO.md)
- For agents: [Build a song](docs/SONGS.md) · [The full editing contract](docs/AGENTS.md) · [MCP](docs/MCP.md)
- [CHANGELOG](CHANGELOG.md): what changed, for the person playing it. [DECISIONS](DECISIONS.md): what was chosen and why. [STATUS](STATUS.md): where it stands and what's known to be missing.
- [HANDOFF](HANDOFF.md) and [PLAN](PLAN.md): the design brief and plan of 1.0, which was a sound module for a hardware sequencer. [Building and testing](docs/TESTING.md).

## License

ion is free software, licensed under the **GNU General Public License v3.0**. See [`LICENSE`](LICENSE).

It includes the work of others, each under its own license, kept in `third_party/`:

| Project | Used for | License |
|---|---|---|
| [Synth_Dexed](https://codeberg.org/dcoredump/Synth_Dexed) (from Dexed and Google's MSFA) | FM engine | GPL-3.0 (MSFA parts Apache-2.0) |
| [Plaits](https://github.com/pichenettes/eurorack) and stmlib by Émilie Gillet / Mutable Instruments | Plaits engine | MIT |
| [Open303](https://github.com/RobinSchmidt/Open303) by Robin Schmidt | ACID engine | MIT |
| [FTXUI](https://github.com/ArthurSonzogni/FTXUI) | terminal interface | MIT |
| [libsamplerate](https://github.com/libsndfile/libsamplerate) | sample-rate conversion | BSD-2-Clause |
| [dr_libs](https://github.com/mackron/dr_libs), [miniaudio](https://github.com/mackron/miniaudio) | WAV/FLAC/AIFF files, audio | Public domain / MIT-0 |
| [SQLite](https://sqlite.org/) | library index | Public domain |
| [nlohmann/json](https://github.com/nlohmann/json), [toml++](https://github.com/marzer/tomlplusplus), [doctest](https://github.com/doctest/doctest) | projects, settings, tests | MIT |

Rubber Band is loaded if it's installed on your system and isn't included.

ion is an independent project. It isn't affiliated with or endorsed by OXI Instruments, Mutable Instruments, Yamaha, Roland or Anthropic. Product names are used only to describe compatibility and inspiration.
