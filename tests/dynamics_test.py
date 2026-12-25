"""Calibrate an externally keyed insert and inspect it over the terminal and CLI."""
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def call(command, *args, edit=None, reject=False):
        args = [str(build / "ion-song"), "--compact", command, "Levels", *args]
        r = subprocess.run(args, input=json.dumps(edit) if edit is not None else None, env=env,
                           capture_output=True, text=True, timeout=35)
        assert r.returncode == (2 if reject else 0), r
        return json.loads(r.stderr if reject else r.stdout)

    # 1 kHz full-cycle RMS calibration. No device I/O.
    def probe(name, amplitude):
        path = root / name
        with wave.open(str(path), "wb") as handle:
            handle.setparams((2, 2, 48000, 0, "NONE", ""))
            period = b"".join(struct.pack("<hh", *[round(amplitude*math.sin(i*math.pi/24))]*2) for i in range(48))
            handle.writeframes(period*750)
        return str(path)

    key = probe("key.wav", 16384)
    test = probe("input.wav", 2048)
    doc = {"params": {"track1.mute": 1, "track1.fader": -20},
           "ops": [{"op": "pattern", "pattern": "01", "rows": 8},
                   {"op": "clips", "pattern": "01", "items": [
                       {"track": 1, "file": key, "row": 2, "length": 3, "fade_in": 0, "fade_out": 0},
                       {"track": 3, "file": test, "row": 0, "length": 6, "fade_in": 0, "fade_out": 0}]}]}
    base = call("new", "-", edit=doc)
    path = Path(base["path"])
    prior = path.read_bytes()
    selection = ["--tail", "0", "--revision", base["revision"]]
    original = call("analyze", *selection)
    change = {"revision": base["revision"], "inserts": [
                 {"scope": "track3", "slot": 2, "type": "dynamic_eq"},
                 {"scope": "master", "slot": 2, "type": "multiband"},
                 {"scope": "group4", "slot": 3, "type": "transient"}],
              "params": {"track3.fx2.threshold": -30, "track3.fx2.range": -6, "track3.fx2.key": 1,
                         "track3.fx2.frequency": 1000, "track3.fx2.attack": 1, "track3.fx2.release": 30,
                         "track3.fx2.ratio": 10, "master.fx2.range": 0},
              "ops": [{"op": "point", "target": "track3.fx2.q", "row": 0, "value": 1.5}]}
    result = call("analyze", *selection, "--edit", "-", edit=change)
    assert result["dynamics_interval_frames"] == 64, result
    assert len(original["dynamics"]) == 1
    assert original["dynamics"][0]["type"] == "compressor" and original["dynamics"][0]["cut_db"] == 0
    assert len(result["dynamics"]) == 6
    stage, *rest = result["dynamics"]
    assert (stage["scope"], stage["slot"], stage["type"]) == ("track3", 2, "dynamic_eq")
    assert abs(stage["cut_db"] - 6) < .01 and stage["lift_db"] == 0, stage
    assert -6.10 < stage["key_peak_dbfs"] < -5.95
    assert .33 < stage["active_fraction"] < .6 and -4 < stage["mean_db"] < -2
    assert 2 <= stage["strongest_at"]["row"] < 5
    assert [x["band"] for x in rest] == [None, "low", "mid", "high", None]
    assert all(x["strongest_at"] is None for x in rest)
    silent = call("analyze", *selection, "--from", "6", "--edit", "-", edit=change)
    # The section is entered as the song plays it, so the last notes may still be dying away.
    assert all(x["active_fraction"] < .5 for x in silent["dynamics"]), silent["dynamics"]
    # Check the waveform separately. Track 3 is the only signal heard,
    # so the RMS difference in the centre of the key should be 6 dB.
    def level(name, data):
        out = root / name
        rendered = call("render", str(out), *selection, "--bits", "32", "--edit", "-", edit=data)
        b = out.read_bytes()
        start = b.index(b"data")+8+18000*8
        samples = [x for x, _ in struct.iter_unpack("<ff", b[start:start+4800*8])]
        return 10*math.log10(sum(x*x for x in samples)/len(samples)), rendered["dynamics"]

    clean_db, _ = level("clean.wav", {"params": {"track1.mute": 1}})
    wet_db, measured = level("processed.wav", change)
    assert abs(wet_db-clean_db+6)<.01, (clean_db, wet_db)
    assert measured == result["dynamics"] and path.read_bytes() == prior
    print("Independent render matched the requested 6 dB cut, sidechain, silent ranges and project isolation")

    saved = call("apply", "-", edit=change)
    t = Terminal([str(build / "ion"), "--project", "Levels", "--silent", "--no-midi", "--screen", "export"],
                 env, cols=80, rows=24)
    try:
        t.expect("EXPORT")
        t.send("a")
        t.expect("Analysis complete", 15)
        t.send("d")
        t.expect("DYNAMICS")
        t.expect("track3 #2 DYN EQ")
        t.expect("3-BAND high")
        t.send("F")
        t.expect("DYN EQ")
        t.expect("Track 3 slot 2")
        t.send("t")
        t.expect("Monitor · Detector")
        t.send("t")
        t.expect("Monitor · Difference")
        t.send("E")
        t.expect("DYNAMICS")
        t.resize(120, 32)
        t.expect("Seconds")
        t.send(b"\r")
        t.expect("Dynamics · row 2")
        t.expect("TRACKER")
        t.send("q")
        assert t.process.wait(timeout=5) == 0
    finally:
        t.close()
    assert call("inspect")["revision"] == saved["revision"]
    print("Report navigation, exact slot handoff, temporary listening and time jump passed")

    preset = {"inserts": [{"scope":"track3", "slot":2, "type":"dynamic_eq", "preset":"de_ess"}],
              "revision":saved["revision"]}
    expected = call("analyze","--tail","0","--edit","-",edit=preset)
    assert expected["dynamics"][0]["key_peak_dbfs"] < -24
    t = Terminal([str(build / "ion"), "--project", "Levels", "--silent", "--no-midi", "--screen", "export"],
                 env, cols=80, rows=24)
    try:
        def send(keys, match):
            t.send(keys)
            t.expect(match, 15)

        t.expect("EXPORT")
        send("a", "Analysis complete")
        send("d", "DYNAMICS")
        send("F","Track 3 slot 2")
        send("n","Store current DYN EQ")
        t.send("Calibration")
        send(b"\r","Stored Calibration")
        send("h","FX PRESETS")
        send(b"\t","Your saved settings")
        send("/", "Find preset")
        t.send("de-ess")
        send(b"\r", "Tame sharp highs")
        send(" ", "● B PREVIEW")
        t.resize(60,22)
        t.expect("DYN EQ")
        send("a", "● A CURRENT")
        send("b", "● B PREVIEW")
        assert call("inspect")["revision"] == saved["revision"]
        send(b"\r", "De-ess")
        send(b"\x1a","undid")
        send(b"\x19","redid")
        send(b"\x13","saved Levels")
        t.send("q")
        assert t.process.wait(timeout=5) == 0
    finally:
        t.close()
    result = call("analyze","--tail","0")
    assert result["dynamics"] == expected["dynamics"]
    params = call("params", "track3.fx2.")
    assert params["track3.fx2.frequency"]["value"] == 6200
    assert params["track3.fx2.key"]["value"] == 1
    print("Local save, factory search, A/B, recall and undo matched a separate agent preview")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-dynamics-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
