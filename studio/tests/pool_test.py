"""Silent agent-to-terminal pattern auditions and one-occurrence edits."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def cli(action, *args, edit=None, reject=False):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, "Bank", *args], env=env,
                                input=json.dumps(edit) if edit is not None else None, text=True,
                                capture_output=True, timeout=30)
        assert result.returncode == (2 if reject else 0), result
        return json.loads(result.stderr if reject else result.stdout)

    setup = {"song": {"bpm": 120, "patterns": [
        {"id": "01", "name": "Active", "rows": 12, "notes": [
            {"row": 1, "track": 3, "note": -1}, {"row": 2, "track": 1, "note": -1}]},
        {"id": "Alt", "name": "Alternate", "rows": 6, "notes": [{"row": 3, "track": 3, "note": -1}]}],
        "order": [{"pattern": "01", "repeat": 3, "bpm": 100, "label": "Here"}]},
        "ops": [{"op": "point", "target": "track3.pan", "row": 0, "value": .3},
                {"op": "point", "pattern": "Alt", "target": "track3.pan", "row": 2, "value": -.5}]}
    first = cli("new", "-", edit=setup)
    path = Path(first["path"])
    revision = first["revision"]
    state = path.read_bytes()
    assert first["patterns"][1]["uses"] == 0 and first["patterns"][0]["uses"] == 3
    solo = ("--pattern", "Alt", "--revision", revision)
    timeline = cli("timeline", *solo, "--at", "0")
    assert timeline["isolated_pattern"] == "Alt" and timeline["preview"] and timeline["revision"] == revision
    assert timeline["position"]["bpm"] == 120 and timeline["controls"]["track3.pan"]["source"] == "base"
    assert cli("timeline", *solo, "--at", "4")["controls"]["track3.pan"]["source"] == "pattern"
    analysis = cli("analyze", *solo, "--tail", "0")
    assert analysis["frames"] == 36000 and analysis["isolated_pattern"] == "Alt"
    assert analysis["sample_peak_dbfs"] is None and analysis["revision"] == revision
    audio = root / "calibration.wav"
    silent = cli("render", str(audio), *solo, "--tail", "0")
    assert silent["frames"] == analysis["frames"] and audio.is_file()
    cli("timeline", *solo, "--pattern", "01", reject=True)
    cli("analyze", "--pattern", "missing", reject=True)
    assert path.read_bytes() == state
    print("Isolated pattern timeline, base mix, analysis, silent render and revision checks passed")

    transfer = {"ops": [{"op": "place_pattern", "action": "layers", "pattern": "Alt", "index": 0,
                         "occurrence": 1, "tracks": [3], "fit": True, "as": "02"}]}
    check = cli("timeline", "--edit", "-", "--at", "17", edit=transfer)
    assert check["position"]["pattern"] == "02" and check["position"]["bpm"] == 100
    assert check["controls"]["track3.pan"]["source"] == "pattern"
    pending = cli("propose", "Compare layers", "-", edit={**transfer, "revision": revision})
    proposal = pending["proposal"]["id"]
    assert cli("timeline", "--proposal", proposal, "--pattern", "02", "--kind", "cut")["total"] == 2
    assert path.read_bytes() == state
    print("Agent layer preview in context and as an isolated proposed pattern passed")

    t = Terminal([str(build / "ion"), "--project", "Bank", "--silent", "--no-midi"], env, 80, 24)

    def send(data, expected=None):
        t.send(data, .15)
        if expected:
            t.expect(expected, 8)

    try:
        t.expect("TRACKER")
        send(b"\x04", "PROJECT DOCTOR")
        send("/unlinked")
        send(b"\r")
        send(b"\r", "Outside the arrangement")
        send(b"\x1b", "TRACKER")
        send("A")
        send("]")
        send(b"\x1bOQ", "PATTERN POOL")
        send(b"\t", "Unused")
        send("o")
        send(" ", "F8 stops")
        t.resize(60, 24)
        t.pump(.2)
        send("3", "Combine")
        send("f", "f  Fit")
        send("c", "F8 stops")
        t.resize(110, 28)
        t.pump(.2)
        send("b", "F8 stops")
        send("r", "Confirm")
        send(b"\x1b", "Combine")
        send("r", "Confirm")
        assert path.read_bytes() == state
        send(b"\r", "TRACKER")
        send(b"\x1a", "undid")
        send(b"\x19", "redid")
        send(b"\x13", "saved Bank")
        after = cli("song")
        assert [o["pattern"] for o in after["order"]] == ["01", "02", "01"]
        combined = after["patterns"][2]
        assert [(event["track"], event["row"]) for event in combined["notes"]] == [(1, 2), (3, 6)]
        assert combined["automation"][0]["points"][0]["row"] == 4
        assert cli("timeline", "--at", "17")["position"] == check["position"]
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    print("Terminal unlinked jump, loop compare, marked tracks, confirm, cancel, undo, save and agent parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-pool-") as directory:
        exercise(Path(sys.argv[1]).resolve(), Path(directory))
