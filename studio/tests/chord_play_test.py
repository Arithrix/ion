"""Compare the terminal and CLI on one isolated complex chord. No audio or MIDI devices."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), LANG="C.UTF-8", TERM="xterm-256color")
    name = "VoiceGrid"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=35, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    first = cli("new", "-", edit={
        "tracks": [{"track": 1, "name": "Silent", "engine": "sampler"}],
        "song": {"swing": .46, "order": [{"pattern": "01", "transpose": 2}],
                 "harmony": {"draft": [{"symbol": "Dbmaj9(#11,13,no5)/Ab", "rows": 17, "strum": -.6}]}}})
    file = Path(first["path"])
    prior = file.read_bytes()
    pitches = first["draft"][0]["pitches"]
    count = len(pitches)
    assert count >= 6
    steps = [{"pick": "voices", "voices": [i+1]} for i in range(count)]
    steps[0].update(accent=5, gate=.90)
    steps[1] = {"pick": "tie"}
    steps[2] = {"pick": "rest"}
    play = {"mode": "custom", "step_rows": 2, "steps": steps}
    edit = {"revision": first["revision"], "ops": [{"op": "play_chords", "play": play}],
            "write_draft": {"order": 0, "track": 1, "row": 0}}
    planned = cli("timeline", "--kind", "note", "--edit", "-", edit=edit)
    assert planned["preview"] and not planned["written"]
    assert planned["events"][0]["note"] == pitches[0] and planned["events"][0]["velocity"] == 101
    assert abs(planned["events"][0]["end_row"] - 3.8) < .001
    for rejected in ({"mode":"bounce","steps":[]}, {"mode":"pulse","step_rows":1.5},
                     {"mode":"custom","steps":[{"pick":"tie"}]}):
        cli("apply","-",edit={"revision": first["revision"],
                              "ops":[{"op":"play_chords","play":rejected}]},reject=True)
    assert file.read_bytes() == prior
    t = Terminal([str(build / "ion"), "--project", name, "--no-midi", "--silent"], env, 80, 24)

    def send(key, label=None):
        t.send(key, .13)
        if label:
            t.expect(label, 7)

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send(b"\t")
        send("G", "CHORD PLAY")
        send("3", "Up")
        send("]", "2 r/step")
        send("J", "Custom")
        send("g", "90%")
        send(b"\x1b[C")
        send("t", "Tie")
        send(b"\x1b[C")
        send("x", "Rest")
        send("d")
        send(b"\x1a", "Rest")
        send("4", "Down")
        send("9", "Custom")
        send("o", "Stop")
        t.resize(118, 34)
        t.pump(.15)
        send("c", "Before")
        send("v", "Draft preview")
        send(b"\x1b[19~")  # F8
        send(b"\r", "Updated slot")
        send("i", "Wrote editable")
        assert file.read_bytes() == prior
        send(b"\x13", "saved VoiceGrid")
        saved = cli("song")
        assert saved["harmony"]["draft"][0]["play"] == play, saved["harmony"]
        info = cli("inspect")["draft"][0]
        assert info["peak_voices"] == 1 and info["play_mode"] == "custom"
        actual = cli("timeline", "--kind", "note")
        assert actual["events"] == planned["events"], actual
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    print("Chord grid kept the custom pattern across styles, undo, loop, resize and review")
    print("Every event matched the independent agent preview including swing, gate, accent and section transpose")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
