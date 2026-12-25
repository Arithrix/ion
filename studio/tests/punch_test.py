"""Rehearse, capture, save and re-read a song punch in a private silent terminal.

Pass --long to record the complete 15 minutes in real time. The recording
contains silence and stays in the temporary project until all checks finish.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

from terminal_test import Terminal


def run(build, root, long=False):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    name = "Stage"

    def cli(command, *args, edit=None):
        p = subprocess.run([str(build / "ion-song"), "--compact", command, name, *args], env=env,
                           input=None if edit is None else json.dumps(edit),
                           capture_output=True, text=True, timeout=75)
        assert p.returncode == 0, p
        return json.loads(p.stdout)

    rows, repeats = (240, 30) if long else (8, 2)
    total = rows * repeats
    first = 0 if long else 3
    created = cli("new", "-", edit={"song": {"bpm": 120, "patterns": [{"id": "01", "rows": rows}],
                                    "order": [{"pattern": "01", "repeat": repeats}]}})
    song = Path(created["path"])
    before = song.read_bytes()
    recordings = song.parent / "recordings"
    argv = [str(build / "ion"), "--project", name, "--silent", "--no-midi"]
    t = Terminal(argv, env, 100, 28)

    def send(key, label=None):
        t.send(key, .14)
        if label:
            t.expect(label, 8)

    try:
        t.expect("TRACKER")
        send("R")
        send("P", "PUNCH IN")
        send("5", "T5")
        if not long:
            send(b"\r", "Start row")
            send(b"\x15")
            send(str(first))
            send(b"\r")
            send(" ", "Rehearsal")
            send(b"\x1b[19~")  # F8
            send("r", "Disk queue")
            send(b"\x1b", "arrangement unchanged")
            assert not list(recordings.glob("*.wav"))
            assert not list(recordings.glob(".ion.writing-*"))
            t.resize(80, 24)
            t.pump(.25)
        started = time.monotonic()
        send("r", "Disk queue")
        if long:
            last = 0
            while time.monotonic() < started + 895 and not list(recordings.glob("*.wav")):
                t.pump(2)
                assert t.process.poll() is None
                elapsed = time.monotonic() - started
                if elapsed - last > 30 or not last:
                    mem = Path("/proc", str(t.process.pid), "status").read_text().split("VmRSS:")[1].splitlines()[0].strip()
                    size = sum(p.stat().st_size for p in recordings.glob(".ion.writing-*"))
                    print(f"elapsed={elapsed:.1f} s staged={size} bytes resident={mem}", flush=True)
                    assert song.read_bytes() == before
                    last = elapsed
        t.expect("SONG AUDIO", 60 if long else 12)
        assert song.read_bytes() == before
        assert not list(recordings.glob(".ion.writing-*"))
        audio, = recordings.glob("*.wav")
        expected = (total - first) * 6000
        side = json.loads(audio.with_suffix(".json").read_bytes())
        assert side["frames"] == expected and side["sample_rate"] == 48000
        assert side["punch"] == {"from": first, "end": total, "track": 5, "lead_frames": first * 6000,
                                 "complete": True, "replace": False, "disk_overrun": False}
        with audio.open("rb") as stream:
            header = stream.read(58)
        assert header[:4] == b"RIFF" and header[8:16] == b"WAVEfmt "
        assert struct.unpack_from("<I", header, 4)[0] == audio.stat().st_size - 8
        if sys.byteorder == "little":
            assert struct.unpack_from("<H4sII4sI", header, 36) == (0, b"fact", 4, expected, b"data", expected * 8)
            assert audio.stat().st_size == 58 + expected * 8
        else:
            assert audio.stat().st_size == 44 + expected * 8
        send(b"\x1a", "undid Punch recording")
        send(b"\x19", "redid Punch recording")
        send(b"\x13", "saved Stage")
        send("q")
        assert t.process.wait(10) == 0
    finally:
        t.close()
    placed, = cli("song")["clips"]
    assert placed["row"] == first and placed["length"] == total-first and placed["track"] == 5
    assert placed["file"] == "recordings/" + audio.name
    assert not cli("timeline", "--at", str(total - 1), "--track", "1")["clips"]
    tail, = cli("timeline", "--at", str(total - 1), "--track", "5")["clips"]
    assert tail["scope"] == "song" and tail["carry_in"]
    assert tail["source_seconds"] == (expected - 6000) / 48000
    assert tail["end_frame"] == total * 6000
    assert cli("validate")["valid"]
    seconds = time.monotonic() - started
    print(f"Punch passed in {seconds:.1f} seconds, {expected} frames, queue drained and final seek verified")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder), "--long" in sys.argv)
