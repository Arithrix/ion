"""The listening report, its picture and balancing by role."""
from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def exercise(build, root):
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), ION_LIVE="0")

    def ion(*args, edit=None, fails=False):
        p = subprocess.run([str(build / "ion-song"), *args], input=json.dumps(edit) if edit is not None else None,
                           env=env, text=True, capture_output=True, timeout=60)
        assert (p.returncode == 2) == fails, p
        return json.loads(p.stderr if fails else p.stdout)

    steps = lambda track, line, **more: {"op": "steps", "pattern": "A", "track": track, "line": line, **more}
    ion("new", "Mix", "-", edit={
        "song": {"bpm": 120},
        "tracks": [{"track": 1, "name": "Kick", "kit": "sub"}, {"track": 2, "name": "Bass", "engine": "acid"},
                   {"track": 3, "name": "Pad", "sound": "felt_tines"}, {"track": 4, "name": "Quiet", "engine": "plaits"}],
        "params": {"track2.fader": -3, "track3.fader": -50, "track4.mute": 1},
        "ops": [
                {"op": "pattern", "pattern": "A", "rows": 64}, {"op": "pattern", "pattern": "B", "rows": 64},
                steps(1, "x...*16", hit=36), steps(2, "C1:g1 .*3 C1:g1 .*3 " * 8), steps(3, "[Cm7] - - -", stride=16),
                steps(4, "C4", stride=64), {**steps(3, "[Cm7] - - -", stride=16), "pattern": "B"},
                {"op": "order", "action": "update", "index": 0, "entry": {"pattern": "B", "label": "Start"}},
                {"op": "order", "action": "insert", "entry": {"pattern": "A", "label": "Full", "repeat": 2}}]})
    picture = root / "mix.png"
    report = ion("listen", "Mix", "--picture", str(picture))
    names = [s["name"] for s in report["sections"]]
    assert names == ["Start", "Full"], report["sections"]
    assert report["sections"][1]["lufs"] > report["sections"][0]["lufs"] + 6
    tracks = {t["name"]: t for t in report["tracks"]}
    assert tracks["Quiet"]["silent"] and any("Quiet has 1 notes" in n for n in report["notes"]), report["notes"]
    assert tracks["Kick"]["role"] == "kick" and tracks["Pad"]["role"] == "pad"
    assert int(tracks["Pad"]["clear"][:-1]) < 60, tracks["Pad"]  # 47 dB down
    data = picture.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    width, height = struct.unpack(">II", data[16:24])
    assert width > 1000 and height > 500
    # A role given by hand wins, and unknown ones are explained.
    assert ion("listen", "Mix", "--role", "3=lead")["tracks"][2]["role"] == "lead"
    assert "texture" in ion("listen", "Mix", "--role", "3=nonsense", fails=True)["error"]

    dry = ion("balance", "Mix", "--dry-run")
    assert not dry["written"] and "track4.fader" not in dry["params"]
    done = ion("balance", "Mix")
    assert done["written"] and done["params"] == dry["params"]
    after = {t["name"]: t for t in ion("listen", "Mix")["tracks"]}
    gap = after["Kick"]["lufs"] - after["Pad"]["lufs"]
    assert 11 < gap < 15, after
    assert -4 < after["Bass"]["lufs"] - after["Kick"]["lufs"] < 0, after
    ion("new", "Empty", "-", edit={"song": {"bpm": 90}})
    assert ion("listen", "Empty")["notes"] == ["Nothing sounds"]
    assert "balance" in ion("balance", "Empty", fails=True)["error"]
    print("listen: sections, roles, covering, picture and balance")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-listen-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
