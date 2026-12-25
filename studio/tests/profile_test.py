"""Measure each slice of a 32-bit mix independently and inspect it in the TUI."""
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


def check_samples(report, path):
    wave_data = path.read_bytes()
    offset = wave_data.index(b"data") + 8
    assert wave_data[:4] == b"RIFF" and len(wave_data) - offset == report["frames"] * 8
    profile = report["profile"]
    frames = report["frames"]
    assert profile[0]["from_row"] == report["from"] and profile[-1]["end_row"] == report["end"]
    for index, cell in enumerate(profile):
        a, b = cell["from_frame"], cell["end_frame"]
        assert a == frames * index // len(profile) and b == frames * (index + 1) // len(profile)
        for edge, frame in (("from", a), ("end", b)):
            assert abs(cell[edge + "_row"] - min(report["end"], report["from"] + frame / 6000)) < 1e-8
        left, right = zip(*struct.iter_unpack("<ff", wave_data[offset + 8 * a:offset + 8 * b]))
        ll, rr = sum(x*x for x in left), sum(x*x for x in right)
        peak = [max(abs(x), abs(y)) for x, y in zip(left, right)]
        level = max(peak)
        for key, power in (("left", ll), ("right", rr), ("rms", (ll+rr)/2)):
            db = cell[key + "_dbfs"]
            if power > 0:
                assert abs(db - 10 * math.log10(power / (b-a))) < 1e-4, (key, cell)
            else:
                assert db is None
        if ll * rr > 1e-20:
            correlation = sum(x*y for x, y in zip(left, right)) / math.sqrt(ll * rr)
            assert abs(cell["correlation"] - correlation) < 1e-6
        else:
            assert cell["correlation"] is None
        if level:
            assert abs(cell["sample_peak_dbfs"] - 20 * math.log10(level)) < 1e-6
            assert cell["peak_at"]["frame"] == a + peak.index(level)
        else:
            assert cell["sample_peak_dbfs"] is None and cell["peak_at"] is None
        if cell["max_reduction_db"]:
            assert a <= cell["reduction_at"]["frame"] < b
        else:
            assert cell["reduction_at"] is None
    for key in ("max_momentary_lufs", "max_short_term_lufs", "sample_peak_dbfs", "max_reduction_db"):
        assert max((x[key] for x in profile if x[key] is not None), default=None) == report[key]
    assert report["sample_peak_at"] in [x["peak_at"] for x in profile]
    assert report["max_reduction_at"] in [x["reduction_at"] for x in profile]


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def call(action, *args, edit=None, error=False):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, "Profile", *args], env=env,
                                input=json.dumps(edit) if edit is not None else None,
                                text=True, capture_output=True, timeout=25)
        assert result.returncode == (2 if error else 0), result
        return json.loads(result.stderr if error else result.stdout)

    path = root / "impulses.wav"
    with wave.open(str(path), "wb") as wav:
        wav.setparams((2, 2, 48000, 0, "NONE", ""))
        wav.writeframes(bytes(404) + struct.pack("<hh", 30000, -21420) * 7 +
                        bytes(133312) + struct.pack("<hh", 10030, 4020) * 25 +
                        bytes(139012) + struct.pack("<hh", 0, 7040) * 15 + bytes(128))
    clip = {"track": 3, "row": 6, "length": 21, "file": str(path), "fade_in": 0, "fade_out": 0}
    project = call("new", "-", edit={"params": {"track3.fader": 5}, "ops": [
        {"op": "pattern", "pattern": "01", "rows": 32},
        {"op": "clips", "pattern": "01", "items": [clip]}]})
    initial = Path(project["path"]).read_bytes()
    args = ["--from", "3", "--end", "31", "--tail", ".19731", "--revision", project["revision"]]
    original = call("analyze", *args)
    assert "profile" not in original
    assert original["max_reduction_db"] > 0 and original["max_short_term_lufs"] is not None, original
    single = call("analyze", *args, "--profile", "1")
    assert len(single.pop("profile")) == 1 and single == original
    for n, adjust in ((79, []), (256, ["--target", "-21", "--peak", "-7"])):
        out = root / f"float-{n}.wav"
        result = call("render", out, "--bits", "32", *args, "--profile", str(n), *adjust)
        assert len(result["profile"]) == n
        assert bool(result["gain_db"]) == bool(adjust)
        assert result["max_reduction_db"] == original["max_reduction_db"]
        assert {**result, "files": []} == call("analyze", *args, "--profile", str(n), *adjust)
        check_samples(result, out)
    for n in ("0", "257", "-1", "1.2"):
        assert call("analyze", "--profile", n, error=True)["error"]
    silent = call("analyze", "--end", "1", "--tail", "0", "--profile", "256")
    assert all(x["peak_at"] is None and x["max_momentary_lufs"] is None for x in silent["profile"])
    assert Path(project["path"]).read_bytes() == initial
    print("Verified master profile slices, peak positions, held loudness, limiter activity and post-gain stereo levels")

    t = Terminal([str(build / "ion"), "--project", "Profile", "--screen", "export", "--silent", "--no-midi"],
                 env, cols=80, rows=24)
    try:
        t.expect("EXPORT")
        t.send("a")
        t.expect("Analysis complete", 20)
        t.send("h")
        t.expect("PROFILE")
        t.expect("Sample peak")
        t.expect("Row 6")
        t.send("n")
        t.expect("Pinned master profile")
        t.send("+")
        t.expect("×2")
        t.send(" ")
        t.expect("before export gain")
        t.send(b"\x1b[19~")
        t.send(b"\x1b[A")
        t.expect("Right RMS")
        t.resize(116, 34)
        t.send(b"\x1b[B")
        t.expect("Sample peak")
        t.send("a")
        t.expect("Analysis complete", 20)
        t.expect("/ pinned")
        t.send("G")
        t.expect("Largest absolute change")
        t.send("3")
        t.send("m")
        t.expect("Earlier mix")
        t.send(b"\r")
        t.expect("Mix changed")
        t.send(b"\x1a")
        t.send("h")
        t.expect("EXPORT")
        for _ in range(3):
            t.send(b"\x1b[B", .04)
        t.send(b"\x1b[D")
        t.expect("1.9 s")
        t.send("a")
        t.expect("Analysis complete", 20)
        t.send("h")
        t.expect("Pin has different timing")
        t.send("G")
        t.expect("Pin an analysis of this range first")
        t.send("x")
        t.expect("Cleared profile pin")
        t.send(b"\t")
        t.expect("LEVELS")
        t.send("h")
        t.expect("PROFILE")
        t.send(b"\x1b[F")
        t.expect("Tail after row 31")
        t.send("g")
        t.expect("Highest reading")
        t.send(b"\r")
        t.expect("Master profile")
        t.expect("row 6")
        t.expect("TRACKER")
        t.send("q")
        assert t.process.wait(timeout=5) == 0
    finally:
        t.close()
    assert Path(project["path"]).read_bytes() == initial
    print("Profile zoom, pin, reanalysis, comparison, live audition, tails and tracker navigation passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-profile-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
