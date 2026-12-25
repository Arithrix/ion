"""Black-box mastering tests. Measurements use two adjacent calibration impulses."""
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


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def call(action, *args, edit=None, error=False):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, "Meters", *args], env=env,
                                input=json.dumps(edit) if edit is not None else None,
                                text=True, capture_output=True, timeout=20)
        assert result.returncode == (2 if error else 0), result
        return json.loads(result.stderr if error else result.stdout)

    path = root / "pair.wav"
    with wave.open(str(path), 'wb') as wav:
        wav.setparams((2, 2, 48000, 0, 'NONE', ''))
        wav.writeframes(bytes(400) + struct.pack("<hh", 16384, -16384) * 2 + bytes(800))
    clip = {"track": 3, "row": 6, "length": 1, "file": str(path), "fade_in": 0, "fade_out": 0}
    project = call("new", "-", edit={"mixes": [{"action": "store", "name": "Quiet", "params": {"track3.fader": -9}}],
                                    "ops": [
        {"op": "pattern", "pattern": "01", "rows": 8},
        {"op": "clips", "pattern": "01", "items": [clip]}]})
    edit_revision = project["revision"]
    initial = Path(project["path"]).read_bytes()
    selection = ["--from", "4", "--end", "8", "--tail", "0", "--revision", edit_revision]
    original = call("analyze", *selection)
    assert original["frames"] == 24000 and original["files"] == []
    assert original["revision"] == edit_revision and original["from"] == 4 and original["end"] == 8
    assert original["lra_lu"] is None and original["max_short_term_lufs"] is None
    assert original["sample_peak_at"]["frame"] == 12100 and original["true_peak_at"]["frame"] == 12100.5
    assert abs(original["true_peak_at"]["row"] - (6 + 100.5 / 6000)) < 1e-9
    assert original["input_estimated_dbtp"] > original["sample_peak_dbfs"] + 1
    strip = original["levels"][2]
    assert strip["scope"] == "track3" and strip["correlation"] == -1.
    assert strip["peak_at"] == original["sample_peak_at"]
    assert abs(strip["rms_dbfs"] - 20 * math.log10(0.5 * math.sqrt(2 / 24000))) < 0.001
    assert len(original["levels"]) == 10 and original["levels"][-1]["peak_at"] is None
    assert original["max_reduction_at"] is None
    assert project["mixes"][0]["changes"] == 1
    variant = call("analyze", *selection, "--mix", "Quiet")
    assert abs(variant["sample_peak_dbfs"] - original["sample_peak_dbfs"] + 9) < .001
    assert variant["mix"] == "Quiet" and not variant["preview_edit"]
    test_edit = {"revision": edit_revision, "params": {"track3.fader": -9}}
    preview = call("analyze", *selection, "--edit", "-", edit=test_edit)
    assert {**preview, "mix": "Quiet", "preview_edit": False} == variant
    restored = call("render", root / "quiet.wav", *selection, "--mix", "Quiet")
    assert {**restored, "files": []} == variant
    assert call("render", root / "missing.wav", "--mix", "missing", error=True)["error"]
    assert not (root / "missing.wav").exists()
    assert call("analyze", "--edit", "-", edit={"revision":"stale"}, error=True)["error"]
    assert Path(project["path"]).read_bytes() == initial
    cap = call("analyze", *selection, "--peak", "-12")
    assert -12.002 < cap["estimated_dbtp"] <= -12.0 and cap["files"] == []
    assert cap["levels"] == original["levels"] and cap["gain_db"] < 0
    assert cap["input_integrated_lufs"] == original["integrated_lufs"]
    assert abs(cap["integrated_lufs"] - cap["input_integrated_lufs"] - cap["gain_db"]) < .001
    assert "spectrum" not in cap
    scopes = {key: call("analyze", *selection, "--peak", "-12", "--spectrum", key)["spectrum"]
              for key in ("track3", "master", "delay")}
    for key in ("track3", "master"):
        scope = scopes[key]
        assert scope["scope"] == key and scope["frames"] == 24000
        assert scope["window_frames"] == 8192 and scope["bin_hz"] == 48000 / 8192
        expected = strip["rms_dbfs"] + (cap["gain_db"] if key == "master" else 0)
        assert abs(scope["total"]["rms_dbfs"] - expected) < .001
        assert scope["total"]["side_fraction"] > .99999 and scope["total"]["correlation"] < -.99999
        assert len(scope["bands"]) == 13 and abs(sum(row["fraction"] for row in scope["bands"]) - 1) < 1e-9
        # Reconstruct broadband RMS from the powers in non-overlapping bands.
        assert abs(10 * math.log10(sum(10 ** (row["rms_dbfs"] / 10) for row in scope["bands"])) - expected) < .001
    assert all(row["fraction"] is None and row["rms_dbfs"] is None for row in scopes["delay"]["bands"])
    assert call("analyze", "--spectrum", "track9", error=True)["error"]
    assert call("analyze", "--spectrum", "master", "--spectrum", "track3", error=True)["error"]
    rendered = call("render", root / "spectral.wav", *selection, "--bits", "32", "--spectrum", "master",
                    "--peak", "-12")
    assert rendered["spectrum"] == scopes["master"]
    print("Integrated spectral power, anti-phase channels, strip vs master gain, silent return and WAV parity passed")
    assert call("analyze", *selection, "--peak", "-1")["gain_db"] == 0
    assert call("analyze", *selection, "--target", "-14", "--peak", "-12")["warnings"]
    short = call("analyze", "--from", "6", "--end", "7", "--tail", "0", "--target", "-14", "--peak", "-8")
    assert short["integrated_lufs"] is None and short["estimated_dbtp"] <= -8
    assert any("short" in w for w in short["warnings"])
    assert call("analyze", "--tail", "0", "--tail", "1", error=True)["error"]
    assert call("analyze", "--end", "0", error=True)["error"]
    mix = root / "test.wav"
    bounce = call("render", mix, *selection, "--bits", "32", "--peak", "-12")
    assert mix.is_file() and bounce["files"] == [str(mix)]
    assert {**bounce, "files": []} == cap
    keep = mix.read_bytes()
    assert call("render", mix, "--stems", root / "stems", error=True)["error"]
    assert mix.read_bytes() == keep
    # Publish the mix to the same name as one of its stems. Even a late
    # conflict should leave no partial stem set or temporary files around.
    folder = root / "collision"
    folder.mkdir()
    marker = folder / "existing.txt"
    marker.write_text("preserve")
    assert call("render", folder / "track8.wav", *selection, "--stems", folder, error=True)["error"]
    assert list(folder.iterdir()) == [marker] and marker.read_text() == "preserve"
    assert Path(project["path"]).read_bytes() == initial
    print("Peak position, channel measurements, normalization, preview/render parity and stem rollback passed")

    terminal = Terminal([str(build / "ion"), "--project", "Meters", "--screen", "master", "--silent", "--no-midi"],
                        env, cols=80, rows=24)
    try:
        terminal.expect("LRA")
        terminal.send("a")
        terminal.expect("Mono sum")
        terminal.send("i")
        terminal.expect("dimmed")
        terminal.send("h")
        terminal.expect("Loudness")
        terminal.send("+")
        terminal.expect("15 s")
        terminal.send("E")
        terminal.expect("EXPORT")
        terminal.send("B")
        terminal.expect("Stereo")
        terminal.send("V")
        terminal.expect("track3.fader")
        terminal.expect("Quiet")
        terminal.send(" ")
        terminal.send(b"\x1b[D")
        terminal.expect("95%")
        terminal.send("V")
        terminal.expect("BUS")
        terminal.send("z")
        terminal.expect("SPECTRUM")
        terminal.expect("c Stereo")
        terminal.send(b"\x1b[18~")  # F7 loops the impulse pair
        terminal.expect_pattern(r"Peak \d+(\.\d+)? k?Hz +-\d", 6)
        terminal.send("n")
        terminal.expect("Pinned Master")
        terminal.send("f")
        terminal.expect("Frozen")
        terminal.send("c")
        terminal.expect("c Mid")
        terminal.send("3")
        terminal.expect("Track 3")
        terminal.expect("Reference")
        terminal.send("t")
        terminal.expect("Pre EQ")
        terminal.send("t")
        terminal.expect("Post EQ")
        terminal.send(b"\x1b[19~")
        terminal.send("z")
        terminal.expect("BUS")
        terminal.send("E")
        terminal.send("a")
        terminal.expect("Analysis complete", 15)
        terminal.send("z")
        terminal.expect("BANDS")
        terminal.expect("Frequency balance")
        terminal.expect("Side %")
        terminal.send("n")
        terminal.expect("Pinned frequency balance")
        terminal.send("c")
        terminal.expect("Δ vs master")
        terminal.resize(114, 32)
        terminal.expect("Δ dB")
        terminal.send("z")
        terminal.expect("EXPORT")
        for _ in range(8):
            terminal.send(b"\x1b[B", .04)
        terminal.send(b"\x1b[C")
        terminal.expect("Delay return")
        terminal.send("a")
        terminal.expect("Analysis complete", 15)
        terminal.send("z")
        terminal.expect("Δ vs master")
        terminal.expect("delay")
        terminal.send(b"\t")
        terminal.expect("LEVELS")
        terminal.expect("Master · dBTP")
        terminal.expect("6.016")
        for _ in range(5):
            terminal.send(b"\x1b[B", .04)
        terminal.send(b"\r")
        terminal.expect("Measured peak")
        terminal.expect("row 6")
        terminal.expect("TRACKER")
        terminal.send("q")
        assert terminal.process.wait(timeout=5) == 0
    finally:
        terminal.close()
    assert Path(project["path"]).read_bytes() == initial
    print("Master history, monitor reset, live spectrum, pinned band report and track-peak navigation passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-meters-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
