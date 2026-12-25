"""Real terminal controls, count before overdub, and guide config isolation."""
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
    name = "Time"
    env = dict(os.environ, TERM="xterm-256color", LANG="C.UTF-8", ION_STUDIO_HOME=str(root), HOME=str(root))
    song = build / "ion-song"
    created = json.loads(subprocess.check_output([song, "new", name], env=env))
    path = Path(created["path"])
    original = path.read_bytes()
    cue = root / "private cue.wav"
    with wave.open(str(cue), "wb") as stream:
        stream.setparams((1, 2, 44100, 0, "NONE", ""))
        stream.writeframes(bytes(4000) + struct.pack("<h", 1000) + bytes(8192))
    prefix = [str(build / "ion"), "--silent", "--project", name, "--no-midi"]
    t = Terminal(prefix, env, 80, 24)

    def send(key, label=None):
        t.send(key, .12)
        if label:
            t.expect(label, 5)

    try:
        t.expect("TRACKER")
        send(b"\x05", "METRONOME")
        send("1", "1 bar")
        send("a", "All starts")
        send("s", "Halves")
        send("s", "Triplets")
        send("-", "-19 dBFS")
        send("f", "Choose a click")
        send(str(cue))
        send(b"\r", "private cue.wav")
        send(" ")
        send("t")
        send(b"\x0c", "All playback")
        send(b"\x1b", "TRACKER")
        send(b"\x1b[15~", "COUNT IN")
        send(b"\x1b[19~", "TRACKER")
        send(b"\x17", "COUNT IN")
        t.expect("Pattern overdub")
        send(b"\x1b[19~")
        send(b"\x1b[21~", "MIDI sync armed")
        send(b"\x17", "Following MIDI clock")
        send(b"\x1b[21~", "Internal transport")
        send("q")
        assert t.process.wait(6) == 0
    finally:
        t.close()
    assert path.read_bytes() == original
    cfg = root / "config" / "config.toml"
    assert cue.name in cfg.read_text()
    t = Terminal(prefix, env, 132, 36)
    try:
        t.expect("TRACKER")
        send(b"\x05", "private cue.wav")
        assert "All playback" in t.plain() and "Triplets" in t.plain()
        send("d", "Built in")
        send("0")
        send(b"\x17", "COUNT IN")
        send(b"\x17", "MIDI disarmed")
        send(b"\x1b[15~")
        t.pump(.2)
        assert "COUNT IN" not in t.plain()
        send(b"\x1b[19~")
        send("q")
        assert t.process.wait(6) == 0
    finally:
        t.close()
    assert path.read_bytes() == original and cue.name not in cfg.read_text()
    print("Count-in, Ctrl+W overdub, external sync guard, custom click and preferences passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        run(Path(sys.argv[1]).resolve(), Path(temp))
