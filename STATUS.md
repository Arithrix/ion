# Status

**Phase:** 11 · ion 2.0 (D-65 to D-76): Studio became ion; approved by Michael on 2026-12-25 to be done in one go.
**Release:** v2.0.0, merged to `main` and installed on Michael's laptop. Nothing is pushed to GitHub until Michael says so.
**Updated:** 2026-12-25

## Done
- **1 · Bugs** found by the audit: data loss, automation timing, clicks as keystrokes, lost chords, clip clicks, 3/4 LFOs and more.
- **2 · Samples and song tools:** the library is listened to and searchable by sound; loops follow the tempo; DX7 voices by sound; `listen`, `balance`, `live`; short schemas and lists; drums by name.
- **3 · Tracks:** up to 256, on several processors; freeze.
- **4 · Interface:** five workspaces, Ctrl+K for everything, letters as a piano, lists that scroll, merged panels, section names in the Song view.
- **5 · Sampler and sounds:** instruments recorded note by note; 24 more factory sounds.
- **Guides:** docs/SONGS.md with examples/song.json (both run as a test), a one-page AGENTS.md, a new README and tour.
- **Tests:** 50 in CTest, the C++ suite with 667 cases among them. Both sanitizer builds ran without a report.

## Next
- Michael tries it (TESTING.md), then the first real song together.

## Known gaps
- Multisamples have one velocity layer and 16 zones.
- A frozen track cuts its ring-out after the song's last row while you listen; exports don't.
- Global default CC mappings (D-26). Near-duplicate FM patches aren't folded together (D-30).
- arm64 (the Comet) hasn't been built since 1.0; the helper threads and X11 key state need checking there.
- MIDI import and export and offline stretch are on the command line, not in the MCP server.

Earlier phases are described in CHANGELOG.md and in this file at tag `v1.0.0`.
