"""Starting instruments without touching the arrangement or other occupied strips."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, name="Console", edit=None, reject=False):
        cmd = [str(build / "ion-song"), "--compact", action]
        if action != "setups":
            cmd.append(name)
        result = subprocess.run([*cmd, *args], input=json.dumps(edit) if edit is not None else None,
                                env=env, text=True, capture_output=True, timeout=45)
        assert result.returncode == (2 if reject else 0), (edit, result.args, result.stderr[:500])
        return json.loads(result.stderr if reject else result.stdout)

    index = cli("setups")
    assert index["count"] == 6 and index["screen"] == "S i"
    for entry in index["setups"]:
        setup = cli("setups", "--id", entry["id"])["setups"][0]
        parts = setup["parts"]
        assert parts[0]["voices"] >= 8 and parts[2]["engine"] == "drum"
        loaded = cli("new", "-", name=entry["id"], edit=entry["edit"])
        assert not loaded["warnings"]
        assert [t["engine"] for t in loaded["tracks"]] == [p["engine"] for p in parts]
        assert loaded["tracks"][2]["pads"][0]["drum"] == parts[2]["kit"] + ".kick"
        assert all(not pattern["notes"] for pattern in loaded["patterns"])
        assert cli("media", name=entry["id"])["files"] == 0
    cli("setups", "--id", "fake", reject=True)

    shape = {"symbol": "Dbmaj9(#11)/Ab"}
    existing = {"tracks": [{"track": 7, "engine": "chip", "name": "My synth"}],
                "song": {"bpm": 124, "harmony": {"draft": [shape]}}, "params": {"track1.fader": -4}}
    start = cli("new", "-", edit=existing)
    path = Path(start["path"])
    token = start["revision"]
    original = path.read_bytes()
    for bad in [None, 1, "unknown", {}, {"id": False}, {"id": "organ", "action": "other"},
                {"id": "loft", "tracks": [1, 7]}, {"id": "loft", "tracks": []}, {"id": "tape", "tracks": [2, 2]},
                {"id": "loft", "tracks": [True]}, {"id": "loft", "tracks": [0]}, {"id": "tape", "balance": 1},
                {"id": "pulse", "variants": {"9": "loft"}}, {"id": "loft", "variants": {"7": "organ"}},
                {"id": "prism", "tracks": [1], "variants": {"4": "organ"}}, {"id": "pixel", "variants": []}]:
        cli("apply", "-", edit={"revision": token, "setup": bad}, reject=True)
        assert path.read_bytes() == original
    option = {"id": "tape", "variants": {"1": "prism"}, "tracks": [1, 2, 3, 4, 6, 8]}
    draft = {"revision": token, "setup": option}
    summary = cli("apply", "-", "--dry-run", edit=draft)
    assert not summary["written"] and summary["tracks"][0]["engine"] == "plaits"
    assert summary["tracks"][6] == start["tracks"][6]
    assert path.read_bytes() == original
    cli("new", "-", edit=existing, name="Agent")
    other = cli("inspect", name="Agent")
    cli("apply", "-", name="Agent", edit={**draft, "revision": other["revision"]})
    expected = cli("show", name="Agent")
    print("Setup catalog, factory assignments, occupied tracks, validation and agent dry runs passed", flush=True)

    t = Terminal([str(build / "ion"), "--project", "Console", "--silent", "--no-midi"], env, 80, 24)

    def send(k, caption=None):
        t.send(k, .15)
        if caption:
            t.expect(caption)

    try:
        t.expect("e Instrument")
        send("i", "STUDIO SETUPS")
        t.expect("S Sampler")
        t.expect("D Drum Sampler")
        send("c", "Listening")
        send("l", "MIDI 1")
        send("3")
        send("]", "Rim")
        t.expect("Listening")
        send("o", "Instruments")
        send("7", "Keeping track 7")
        send("x", "keeps tracks")
        send("1")
        send("s", "1 selected")
        send("b", "Keep mix")
        send("a", "7 selected")
        send(b"\x1b", "TRACKER")
        assert path.read_bytes() == original
        t.resize(126, 35)
        t.pump(.25)
        send("i")
        send(b"\x1b[C", "Reed Room")
        send(".", "Night Glass")
        send("5")
        send("x", "6 selected")
        send("1")
        send("c", "Listening")
        send(b"\r", "Loaded Tape")
        send(b"\x13", "saved Console")
        actual = cli("show")
        assert actual["tracks"] == expected["tracks"]
        assert actual["song"] == expected["song"]
        send(b"\x1a", "undid Studio setup")
        send(b"\x13", "saved Console")
        assert cli("inspect")["tracks"] == start["tracks"]
        send(b"\x19", "Studio setup")
        send(b"\x13", "saved Console")
        send("i", "1 selected")
        send("C", "CHORDS")
        send(b"\x1a", "Studio setup")
        send(b"\x13", "saved Console")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    current = cli("show")
    assert current["song"] == expected["song"] and current["tracks"] == expected["tracks"]
    print("Draft and pad audition, pin, cancel, load, chord shortcut, undo and agent parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
