"""A song clip heard once across linked repeats, a tempo change and a terminal edit."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    name = "Overdub"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args], env=env,
                           capture_output=True, text=True, timeout=45,
                           input=None if edit is None else json.dumps(edit))
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    file = root / "probe.wav"
    with wave.open(str(file), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", ""))
        probe = bytearray(192000)
        for at in (0, 5309, 31000, 61257, 83956):
            struct.pack_into("<h", probe, 2 * at, 10000)
        stream.writeframes(probe)
    clip = {"track": 1, "file": str(file), "row": 1.5, "length": 10, "fade_in": 0, "fade_out": 0}
    pattern = {**clip, "track": 2, "row": 1, "length": 1.5}
    song = {"swing": .2, "patterns": [{"id": "01", "rows": 4, "clips": [pattern]}],
            "order": [{"pattern": "01", "repeat": 2}, {"pattern": "01", "bpm": 60}]}
    draft = {"song": song, "ops": [{"op": "clips", "scope": "song", "items": [clip]}]}
    created = cli("new", "-", edit=draft)
    assert created["song_clips"] == 1
    token = created["revision"]
    path = Path(created["path"])
    before = path.read_bytes()
    events = cli("timeline", "--kind", "clip")["events"]
    assert [x["scope"] for x in events] == ["pattern", "song", "pattern", "pattern"]
    assert events[1]["frame"] == 9600 and events[1]["end_frame"] == 91200, events[1]
    held = cli("timeline", "--at", "8", "--track", "1")["clips"]
    assert len(held) == 1 and held[0]["source_seconds"] == .8 and held[0]["carry_in"]
    asset = cli("media", "--file", str(file))
    assert asset["total"] == 2 and asset["asset"]["locations"][0]["scope"] == "song"
    assert "omitted" in str(cli("midi-export", str(root / "timing.mid"))["warnings"])
    caps = json.loads(subprocess.check_output([str(build / "ion-song"), "capabilities"], env=env, timeout=30))
    if caps["stretch"]:
        test = cli("stretch", "--song", "--clip", "0", "--rows", "10", "--dry-run")
        assert test["stretch"]["scope"] == "song" and test["stretch"]["output_frames"] == 81600
        cli("stretch", "--song", "--order", "0", "--clip", "0", "--dry-run", reject=True)
    copy_to_song = {"op": "clip", "pattern": "01", "action": "copy", "index": 0, "row": 9, "to_scope": "song"}
    copy_to_pattern = {"op": "clip", "scope": "song", "index": 1, "action": "copy", "row": 0, "to_pattern": "01"}
    planned = cli("timeline", "--edit", "-", "--kind", "clip", edit={"ops": [copy_to_song, copy_to_pattern]})
    assert planned["total"] == 8
    base = {"op": "clip", "scope": "song", "index": 0}
    for bad in [
        {**base, "action": "update", "changes": {"row": 12}},
        {**base, "pattern": "01", "action": "remove"},
        {"op": "clips", "items": [clip]}, {**base, "action": "split", "row": 11.5},
        {**copy_to_song, "to_pattern": "01"},
    ]:
        cli("apply", "-", edit={"revision": token, "ops": [bad]}, reject=True)
    assert before == path.read_bytes()

    def render(label):
        output = root / (label + ".wav")
        cli("render", str(output), "--bits", "32", "--tail", "0")
        return output.read_bytes()

    mix = render("before")
    term = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 103, 30)

    def send(key, label=None):
        term.send(key, .14)
        if label:
            term.expect(label, 6)

    try:
        term.expect("TRACKER")
        send("D", "AUDIO CLIPS")
        send("G", "SONG AUDIO")
        send("g", "Clip cursor")
        send(b"\x15")
        send("8.375")
        send(b"\r")
        send("c", "Split clip")
        send(b"\x13", "saved Overdub")
        edited = cli("song")
        first, second = edited["clips"]
        assert first["length"] == second["trim_in"] == 6.875
        assert second["row"] == 8.375 and second["length"] == 3.125
        assert len(edited["patterns"][0]["clips"]) == 1
        assert render("after") == mix
        send("a")
        send("G", "AUDIO CLIPS")
        send("S", "TRACKER")
        send("q")
        assert term.process.wait(6) == 0
    finally:
        term.close()
    changed = cli("inspect")
    assert token != changed["revision"] and changed["song_clips"] == 2
    cli("apply", "-", edit={"revision": token, "ops": [{**base, "action": "remove"}]}, reject=True)
    replacement = root / "renamed.wav"
    file.rename(replacement)
    missing = cli("doctor", "--code", "clip_unavailable")
    assert len(missing["findings"]) == 3 and "clip_scope" in str(missing)
    fixed = cli("apply", "-", edit={"revision": changed["revision"], "relink": [
        {"from": str(file), "file": str(replacement), "uses": 3}]})
    cli("collect", "--revision", fixed["revision"])
    collected = cli("song")
    assert all(c["file"].startswith("samples/") for c in collected["clips"])
    assert collected["clips"][0]["file"] == collected["patterns"][0]["clips"][0]["file"]
    assert render("collected") == mix
    print("Song timing, splits, terminal edits, media repair and lossless rendering passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
