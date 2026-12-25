"""Find both samplers by name and load the same local WAV into two different tracks."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def exercise(build, root):
    app = build / "ion"
    if not app.exists():
        app = build / "ion-studio"
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), LANG="C.UTF-8", TERM="xterm-256color")
    project = "Sampler check"
    with wave.open(str(root / "Probe.wav"), "wb") as f:
        f.setparams((1, 2, 48000, 0, "NONE", ""))
        f.writeframes(b"\x00\x10" + bytes(9598))

    def cli(action, edit=None):
        command = [str(build / "ion-song"), "--compact", action, project]
        if edit is not None:
            command.append("-")
        result = subprocess.run(command, input=json.dumps(edit) if edit is not None else None,
                                text=True, env=env, capture_output=True, timeout=30)
        assert result.returncode == 0, result.stderr[:800]
        return json.loads(result.stdout)

    original = cli("new")
    saved = Path(original["path"])
    before = saved.read_bytes()
    argv = [str(app), "--project", project, "--silent", "--no-midi"]
    t = Terminal(argv, env, 80, 24)

    def send(k, text=None):
        t.send(k, .12)
        if text:
            t.expect(text, 8)

    try:
        t.expect("e Instrument")
        t.expect("i Setups")
        send("I", "Drum Sampler")
        t.expect("e s  Sampler")
        send(b"\r", "Instrument for track 1")
        send("s")
        send(b"\x1b")
        send("S", "TRACKER")
        send("e", "Drum Sampler")
        send("s")
        send(b"\r", "Samples")
        # The final root is HOME. Choose a real file through the editor.
        send(b"\x1b[F", "(home)")
        send(b"\r", "Probe.wav")
        send(b"\x1b[F", "preview")
        send(b"\r", "track 1 ← Probe.wav")
        send("S", "TRACKER")
        send("i", "STUDIO SETUPS")
        send("4", "Track 4 only")
        t.expect("S Sampler")
        t.expect("D Drum Sampler")
        send("D", "Instrument for track 4")
        send(b"\x1b", "Track 4 only")
        send("D")
        send(b"\r", "Pad 1")
        send(b"\r", "pad 1 ← Probe.wav")
        send("c", "choke group")
        assert saved.read_bytes() == before
        send(b"\x13", "saved Sampler check")
        tracks = cli("inspect")["tracks"]
        assert [r["engine"] for r in tracks] == ["sampler", "none", "none", "drum"] + ["none"] * 4
        assert tracks[3]["pads"][0]["choke"] == 1
        disk = json.loads(saved.read_bytes())["tracks"]
        assert Path(disk[0]["sampler"]["sample"]).name == "Probe.wav"
        assert Path(disk[3]["drum"]["pads"][0]["sample"]).name == "Probe.wav"
        send("q")
        assert t.process.wait(timeout=8) == 0
    finally:
        t.close()
    print("Both instrument editors loaded one file. No unrelated setup tracks were added.")

    t = Terminal(argv, env, 60, 22)
    try:
        t.expect("TRACKER")
        send("I", "Probe")
        send("h", "SOUNDS")
        send("/", "Search sounds")
        send("sampler")
        send(b"\r", "Drum Sampler")
        t.expect("1 / 2 of 50")
        send(b"\x1b[B")
        send(b"\r", "Replace instrument")
        send(b"\x1b", "Probe")
        send("S", "TRACKER")
        send("4")
        send("e", "Instrument for track 4")
        send("s")
        send(b"\r", "Replace Drum Sampler?")
        send(b"\x1b")
        send("e")
        send("d")
        send(b"\r", "Drum Sampler")
        send("h", "Reopen")
        send(b"\r", "Drum Sampler")
        send(b"\x13", "saved Sampler check")
        assert json.loads(saved.read_bytes())["tracks"] == disk
        t.resize(120, 34)
        t.pump(.25)
        send("5")
        send("h", "SOUNDS")
        send(b"\x1b[D", "Drum Sampler")  # left wraps from All
        send(b"\r", "Loaded Drum Sampler")
        send("6")
        send("h")
        send("/", "Search sounds")
        send("sampler")
        send(b"\r", "Sampler")
        send(b"\r", "Loaded Sampler")
        send(b"\x13", "saved Sampler check")
        after = cli("inspect")["tracks"]
        assert [r["engine"] for r in after[4:6]] == ["drum", "sampler"]
        assert json.loads(saved.read_bytes())["tracks"][:4] == disk[:4]
        send("q")
        assert t.process.wait(timeout=8) == 0
    finally:
        t.close()
    print("Search, engine filters, cancellation, same-instrument settings and saved pad state passed.")

    # An agent starts the same instruments with ordinary project edits. A player
    # should see both and be able to undo a replacement without losing the files.
    project = "Agent samples"
    for name in ("keys.wav", "kick.wav", "snare.wav"):
        (root / name).write_bytes((root / "Probe.wav").read_bytes())
    initial = cli("new", {"tracks": [
        {"track": 1, "engine": "sampler", "samples": [{"pad": 1, "file": str(root / "keys.wav")}]},
        {"track": 4, "engine": "drum", "samples": [
            {"pad": 1, "file": str(root / "kick.wav")}, {"pad": 2, "file": str(root / "snare.wav")}]},
    ]})
    assert not initial["warnings"]
    t = Terminal([str(app), "--project", project, "--silent", "--no-midi"], env, 80, 24)
    try:
        t.expect("TRACKER")
        send("T", "Track 1 · Sampler")
        t.expect("04 Drum Sampler")
        send("e", "Instrument for track 1")
        send("d")
        send(b"\r", "Replace Sampler?")
        send(b"\r", "Drum Sampler · Track 1")
        send(b"\x1a", "Sampler · Track 1 · keys")
        send("4", "Drum Sampler · Track 4")
        t.expect("snare")
        send(b"\x13", "saved Agent samples")
        assert cli("inspect")["tracks"] == initial["tracks"]
        send("q")
        assert t.process.wait(timeout=8) == 0
    finally:
        t.close()
    print("The Tracks list, editor selection and undo preserved the agent's instruments.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(sys.argv[1]).resolve(), Path(tmp))
