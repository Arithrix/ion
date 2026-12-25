"""Read-only comparisons in the CLI, mastering screen and sample browser."""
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
    name = "Compare"
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def cli(action, *args, edit=None, reject=False):
        project = [] if action == "scan-samples" else [name]
        p = subprocess.run([build / "ion-song", "--compact", action, *project, *args], env=env,
                           capture_output=True, text=True, timeout=45,
                           input=None if edit is None else json.dumps(edit))
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    probe = root / "source.wav"
    with wave.open(str(probe), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", ""))
        data = bytearray(96000)
        for i in range(500, 48000, 5107):
            struct.pack_into("<h", data, 2 * i, 10000)
        stream.writeframes(data)
    clip = {"track": 3, "row": 0, "length": 16, "file": str(probe), "mode": "loop", "fade_in": 0, "fade_out": 0}
    created = cli("new", "-", edit={
        "mixes": [{"action": "store", "name": "Lower", "params": {"track3.fader": -6}}],
        "ops": [{"op": "pattern", "pattern": "01", "rows": 32}, {"op": "clips", "pattern": "01", "items": [clip]}]})
    token, path = created["revision"], Path(created["path"])
    before = path.read_bytes()
    ref = path.parent / "mix print.wav"
    cli("render", ref, "--end", "16", "--bits", "32", "--tail", "0")
    original = ref.read_bytes()
    same = cli("compare", ref.name, "--bars", "1", "--revision", token)
    assert (same["from"], same["end"], same["frames"]) == (0, 16, 96000), same
    assert same["can_match"] and same["warnings"] == [] and not same["preview"]
    assert not same["written"] and same["revision"] == token
    assert same["mix"] == same["reference"]
    assert same["loudness_delta_lu"] == 0
    assert len(same["bands"]) == 13 and all(b["stereo"]["delta_db"] == 0 for b in same["bands"])
    assert same["mix"]["correlation"] == 1
    assert same["mix"]["side_dbfs"] is None
    selection = ["--from", "2", "--offset", ".25", "--bars", "1"]
    lower = cli("compare", ref, *selection, "--mix", "Lower")
    preview = cli("compare", ref, *selection, "--edit", "-", edit={"revision": token, "params": {"track3.fader": -6}})
    assert lower["preview"] and preview["preview"]
    assert lower["mix"] == preview["mix"] and lower["frames"] == 84000 and lower["mix_window_frames"] == 96000
    assert lower["warnings"] and abs(lower["loudness_delta_lu"] + 6) < .001
    assert abs(lower["reference"]["match_db"] + 6) < .001 and lower["mix"]["match_db"] == 0
    assert all(abs(b["stereo"]["matched_delta_db"]) < .002 for b in lower["bands"]), lower["bands"]
    for extra in (["--offset", "nan"], ["--offset", "2"], ["--offset", "-1"], ["--limit", "1"], ["--from", "32"],
                  ["--bars", "0"], ["--bars", "17"], ["--revision", "old"], ["--from", ".1"],
                  ["--offset", "0", "--offset", "1"], ["--mix", "No mix"]):
        assert cli("compare", ref, *extra, reject=True)["error"]
    cli("compare", path, reject=True)
    cli("compare", "missing.wav", reject=True)
    cli("scan-samples", ref)
    terminal = Terminal([str(build / "ion"), "--silent", "--no-midi", "--project", name], env, 80, 24)

    def send(key, label=None):
        terminal.send(key, .12)
        if label:
            terminal.expect(label, 8)

    try:
        terminal.expect("TRACKER")
        send("B")
        send("j", "REFERENCE")
        send("o", "Reference file")
        send(ref.name)
        send(b"\r", ref.name)
        send(b"\r", "Snapshot")
        terminal.expect("Integrated")
        terminal.expect("Match trim")
        send(" ", "A MIX")
        send(" ", "B FILE")
        send("h", "Original")
        send("m", "Mono")
        send("i", "−18")
        send("x", "Stereo")
        send("r")
        send(b"\t", "RMS dBFS")
        send("t", "Mid")
        send(b"\x1b[F", "20k")
        send(b"\x1b[19~", "Snapshot")
        terminal.resize(136, 37)
        terminal.pump(.25)
        send(b"\t", "Momentary")
        send(b"\x1b[C", "0:01.00")
        send("a", "A MIX")
        terminal.expect("Short reference")
        send("e", "Reference start")
        send(b"\x15")
        send("3")
        send(b"\r")
        send(b"\r", "Offset beyond")
        send(b"\x1b")
        send(b"\x02", ref.name)
        send("J", "REFERENCE")
        terminal.expect("0:00.00")
        send("b", "B FILE")
        send("S", "TRACKER")
        send("q")
        assert terminal.process.wait(8) == 0
    finally:
        terminal.close()
    assert before == path.read_bytes() and ref.read_bytes() == original
    print("Mix snapshot, matching, bounds, browser selection, monitor controls and project integrity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        run(Path(sys.argv[1]).resolve(), Path(temp))
