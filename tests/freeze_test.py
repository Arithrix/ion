"""Freezing tracks from the command line and in the program."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def ion(*args, edit=None, fails=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", *args], input=json.dumps(edit) if edit is not None else None,
                           env=env, text=True, capture_output=True, timeout=60)
        assert (p.returncode == 2) == fails, p
        return json.loads(p.stderr if fails else p.stdout)

    # Effects and settings travel with the track they're for.
    ion("new", "Cold", "-", edit={
        "tracks": [{"track": 1, "name": "Keys", "sound": "felt_tines", "params": {"fader": -4},
                    "inserts": [{"type": "delay", "params": {"mix": 0.3}}, {"type": "drive"}]},
                   {"track": 2, "name": "Bass", "sound": "rubber"}, {"track": 3, "name": "Spare", "engine": "plaits"}],
        "ops": [{"op": "pattern", "pattern": "01", "rows": 16},
                {"op": "steps", "pattern": "01", "track": 1, "line": "C4 - E4 -"},
                {"op": "steps", "pattern": "01", "track": 2, "line": "C2 . C2 ."}]})
    shown = ion("params", "Cold", "track1", "--short")
    assert "0.3" in str(shown["track1.fx1.mix"]) and "-4" in str(shown["track1.fader"]) and "track1.fx2.mix" in shown, shown
    assert "room for 3" in ion("apply", "Cold", "-", fails=True, edit={
        "tracks": [{"track": 1, "inserts": [{"type": "delay"}] * 4}]})["error"]
    assert "twice" in ion("apply", "Cold", "-", fails=True, edit={
        "params": {"track1.fader": 0}, "tracks": [{"track": 1, "params": {"fader": 0}}]})["error"]

    done = ion("freeze", "Cold", "--all")
    assert done["frozen"] == [1, 2] and done["skipped"][0]["track"] == 3, done
    files = list((root / "projects" / "Cold" / "frozen").glob("*.wav"))
    assert len(files) == 2, files
    state = lambda: [t.get("frozen") for t in ion("inspect", "Cold")["tracks"]][:3]
    assert state() == [True, True, None]
    ion("apply", "Cold", "-", edit={"params": {"track2.acid.cutoff": 900, "track1.fader": -6}})
    assert state() == [True, False, None]
    assert ion("unfreeze", "Cold", "2")["unfrozen"] == [2]
    assert "no notes" in ion("freeze", "Cold", "3", fails=True)["error"]
    print("freeze: from the command line, and thawed by a change")

    t = Terminal([str(build / "ion"), "--project", "Cold", "--silent", "--no-midi"], env, 110, 30)
    try:
        t.expect("TRACKER")
        t.send("T")
        t.expect("1 frozen")
        t.send("2", .2)
        t.send("f")
        t.expect("Track 2 frozen", 20)
        t.expect("2 frozen")
        t.send("1", .2)
        t.send("f")
        t.expect("Track 1 plays live again")
        t.send("3", .2)
        t.send("f")
        t.expect("no notes or clips")
        t.send(b"\x13")
        t.expect("saved Cold")
        t.send("q")
        assert t.process.wait(timeout=8) == 0
    finally:
        t.close()
    assert state() == [None, True, None]
    print("freeze: f on the Tracks page")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(sys.argv[1]).resolve(), Path(tmp))
