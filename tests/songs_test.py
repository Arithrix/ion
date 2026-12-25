"""A song from nothing, the way docs/SONGS.md does it: brief lists, one edit, balance, listen."""
from __future__ import annotations

import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import wave


def exercise(build, root):
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), ION_LIVE="0")

    def ion(*args, edit=None, fails=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", *args], input=json.dumps(edit) if edit is not None else None,
                           env=env, text=True, capture_output=True, timeout=120)
        assert (p.returncode == 2) == fails, p
        return json.loads(p.stderr if fails else p.stdout)

    def sample(name, seconds, sound):
        file = root / "samples" / name
        file.parent.mkdir(exist_ok=True)
        n = int(seconds * 48000)
        with wave.open(str(file), "wb") as f:
            f.setparams((1, 2, 48000, 0, "NONE", ""))
            f.writeframes(b"".join(struct.pack("<h", int(32000 * max(-1, min(1, sound(i / 48000))))) for i in range(n)))
        return str(file)

    rng = random.Random(1)
    kick = sample("kick_round.wav", .4, lambda t: math.sin(2 * math.pi * 55 * t) * math.exp(-6 * t))
    chat = sample("chat_loud.wav", .3, lambda t: rng.uniform(-1, 1) * math.exp(-8 * t))
    ohat = sample("ohat_loud.wav", .4, lambda t: rng.uniform(-1, 1) * math.exp(-4 * t))

    # What there is to choose from, small enough to read whole.
    brief = ion("schema", "edit", "--short")
    assert len(json.dumps(brief)) < 25000 and "trackN" in brief["shapes"]["midiRouting"]
    assert "pattern: text" in brief["ops"]["loop"][0] or "pattern?: text" in brief["ops"]["loop"][0]
    full = ion("schema", "edit")["definitions"]["op"]["oneOf"]
    assert {o["properties"]["op"]["const"] for o in full} == set(brief["ops"])
    assert "gentle_glue" in ion("effects")["compressor"]
    assert "organ_bass" in json.dumps(ion("sounds", "--short"))

    song = {
        "song": {"bpm": 124},
        "tracks": [
            {"track": 1, "name": "Kit", "engine": "drum",
             "samples": [{"pad": 1, "file": kick}, {"pad": 2, "file": chat}, {"pad": 3, "file": ohat}]},
            {"track": 2, "name": "Organ bass", "sound": "organ_bass",
             "params": {"bass.mono": True, "output": "Group 1", "duck.source": 1}},
            {"track": 3, "name": "Mallet", "sound": "hollow_mallet", "inserts": [{"type": "delay", "preset": "slap"}]}],
        "inserts": [{"scope": "master", "slot": 1, "type": "compressor", "preset": "gentle_glue"}],
        "ops": [
            {"op": "pattern", "pattern": "main", "name": "Main", "rows": 32},
            {"op": "steps", "pattern": "main", "track": 1, "repeat": 2,
             "lines": {"kick": "x...x...x...x...", "closed": "o.X.o.X.o.X.o.X.", "open": "..x...x...x...x."}},
            {"op": "steps", "pattern": "main", "track": 2, "line": "A0 . . A0", "repeat": 8},
            {"op": "pattern", "pattern": "main_b", "copy": "main", "name": "Main, turn"},
            {"op": "steps", "pattern": "main_b", "track": 3, "line": "A3 C4 E4 A4", "stride": 4, "repeat": 2},
            {"op": "curve", "action": "draw", "target": "track3.pan", "wave": "ramp", "from": 0, "through": 64, "a": -0.5, "b": 0.5},
            {"op": "order", "action": "set", "items": [{"pattern": "main", "label": "Start"}, "main_b", "main",
                                                       {"pattern": "main_b", "label": "End"}]}]}
    # Everything wrong is said at once, with what would be right.
    bad = json.loads(json.dumps(song))
    bad["tracks"][1]["params"] = {"pan": 25, "output": "Group 9", "mute": 3}
    error = ion("new", "Idea", "-", edit=bad, fails=True)["error"]
    assert all(x in error for x in ("track2.pan can't be 25", "-1 to 1", "1=Group 1", "0 or 1")), error
    bad = json.loads(json.dumps(song))
    bad["ops"][-1]["items"].append("nowhere")
    assert "unknown pattern: nowhere" in ion("new", "Idea", "-", edit=bad, fails=True)["error"]

    ion("new", "Idea", "-", edit=song)
    seen = ion("show", "Idea")
    assert [p["id"] for p in seen["song"]["patterns"]] == ["main", "main_b"], "the starting pattern goes"
    assert [o["pattern"] for o in seen["song"]["order"]] == ["main", "main_b", "main", "main_b"]
    params = ion("params", "Idea")
    assert params["track2.output"]["value"] == 1 and params["track2.bass.mono"]["value"] == 1
    assert params["master.fx1.on"]["value"] == 1, "a preset asked for is heard"
    line = ion("steps", "Idea", "--pattern", "main", "--track", "1", "--pitch", "36")["ops"][0]["line"]
    assert "x" in line
    pads = {p["name"]: p["note"] for t in ion("inspect", "Idea")["tracks"] if t["track"] == 1 for p in t["pads"]}
    closed = ion("steps", "Idea", "--pattern", "main", "--track", "1", "--pitch", str(pads["chat_loud"]))["ops"][0]["line"]
    assert closed.startswith("o.X.") and str(pads["ohat_loud"]) != str(pads["chat_loud"]), closed

    done = ion("balance", "Idea", "--loud", "-16")
    levels = {p["pad"]: p["to"] for p in done["pads"]}
    assert levels["ohat_loud"] < -6 and levels["chat_loud"] < -6, done["pads"]
    assert abs(done["lufs"] + 16) < 1.5 and -2 <= done["params"]["master.limit.ceiling"] <= -1 and done["true_peak_db"] <= -0.8, done
    again = ion("balance", "Idea", "--loud", "-16")
    assert "pads" not in again, "levels stay put once they're right"
    faders = lambda d: {f["name"]: f["to"] for f in d["faders"]}
    assert all(abs(faders(done)[k] - v) <= 1.5 for k, v in faders(again).items()), (done, again)

    report = ion("listen", "Idea")
    assert [(s["name"], s["bars"]) for s in report["sections"]] == [("Start", 6), ("End", 2)], report["sections"]
    assert {t["name"]: t["role"] for t in report["tracks"]}["Organ bass"] == "bass"
    assert "--loud" in ion("balance", "Idea", "--loud", "3", fails=True)["error"]

    # The guide's own song.
    example = Path(__file__).resolve().parents[1] / "examples" / "song.json"
    made = ion("new", "Example", str(example))
    assert not made["warnings"] and made["rows"] == 1280 and 135 < made["seconds"] < 150, made
    assert abs(ion("balance", "Example", "--loud", "-14")["lufs"] + 14) < 1.5
    report = ion("listen", "Example")
    loud = {s["name"]: s["lufs"] for s in report["sections"]}
    assert loud["Intro"] < loud["Build"] < loud["Drop"] and loud["Break"] < loud["Drop 2"] - 4, loud
    assert not any("silent" in t or "makes no sound" in str(report["notes"]) for t in report["tracks"]), report["notes"]
    print("songs: choices, one edit, errors, order, kit levels, loudness and sections")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-songs-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
