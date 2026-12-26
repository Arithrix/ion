"""Exercise the running TUI and CLI together on an isolated silent project."""
from __future__ import annotations

import fcntl
import json
import os
from pathlib import Path
import pty
import re
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time


class Terminal:
    def __init__(self, argv, env, cols=112, rows=34):
        self.buffer = bytearray()
        self.fd, slave = pty.openpty()
        self.process = None
        self.resize(cols, rows)
        env = {"ION_LETTERS": "0", **env}  # keys here are shortcuts unless a test asks for notes
        try:
            self.process = subprocess.Popen(argv, stdin=slave, stdout=slave, stderr=slave, env=env)
        finally:
            os.close(slave)

    def resize(self, cols, rows):
        size = struct.pack("HHHH", rows, cols, 0, 0)
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, size)
        if self.process and self.process.poll() is None:
            self.process.send_signal(signal.SIGWINCH)

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if select.select([self.fd], [], [], .015)[0]:
                try:
                    data = os.read(self.fd, 65536)
                except OSError:
                    break
                if not data:
                    break
                self.buffer.extend(data)
                if b"\x1b[6n" in data:
                    os.write(self.fd, b"\x1b[1;1R")
                if len(self.buffer) > 4000000:
                    del self.buffer[:-1000000]
            elif self.process.poll() is not None:
                break

    def send(self, data, pause=.1):
        self.buffer.clear()
        os.write(self.fd, data if isinstance(data, bytes) else data.encode())
        self.pump(pause)

    def plain(self):
        return re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", self.buffer).decode(errors="replace")

    def expect(self, item, seconds=6):
        self.expect_pattern(re.escape(item), seconds)

    def expect_pattern(self, pattern, seconds=6):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if re.search(pattern, self.plain()):
                return
            self.pump(.05)
            if self.process.poll() is not None:
                break
        raise AssertionError(f"expected {pattern!r} in terminal output (exit {self.process.poll()})\n"
                             + self.plain()[-2600:])

    def finish(self, seconds=8):
        """Wait for the program to quit, reading its output: a full terminal would block it."""
        end = time.monotonic() + seconds
        while self.process.poll() is None and time.monotonic() < end:
            self.pump(.05)
        return self.process.wait(timeout=.5)

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        os.close(self.fd)


def exercise(build, root):
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def cli(*args, edit=None):
        result = subprocess.run([str(build / "ion-song"), *args], input=json.dumps(edit) if edit is not None else None,
                                env=env, text=True, capture_output=True, timeout=15)
        assert result.returncode == 0, result
        return json.loads(result.stdout)

    info = cli("new", "Bridge", "-", edit={"song": {"bpm": 124.5},
                 "ops": [{"op": "pattern", "pattern": "01", "rows": 16}]})
    argv = [str(build / "ion"), "--project", "Bridge", "--silent", "--no-midi"]
    terminal = Terminal(argv, env)
    try:
        terminal.expect("TRACKER")
        for cols, rows in ((80, 24), (156, 40), (112, 32)):
            terminal.resize(cols, rows)
            terminal.pump(.1)
            assert terminal.process.poll() is None
        cli("apply", "Bridge", "-", edit={"revision": info["revision"], "song": {"bpm": 153.5}})
        terminal.expect("changed on disk")
        terminal.send(b"\x12")  # Ctrl+R
        terminal.expect("Reloaded Bridge")
        terminal.expect("153.5")
        terminal.send("n")
        terminal.expect("Track name")
        terminal.send(b"\x15")  # Ctrl+U
        terminal.send("Keyboard")
        terminal.send(b"\r")
        cli("apply", "Bridge", "-", edit={"song": {"bpm": 165.25}})
        terminal.send(b"\x07")  # Ctrl+G
        terminal.expect("External edits")
        terminal.expect("Tempo")
        terminal.expect("Merge")
        terminal.send(b"\r")
        terminal.expect("Merged external edits")
        terminal.send(b"\x1a")  # Ctrl+Z
        terminal.expect("undid merge external changes")
        terminal.send(b"\x19")  # Ctrl+Y
        terminal.expect("redid merge external changes")
        terminal.send(b"\x13")  # Ctrl+S
        terminal.expect("saved Bridge")
        result = cli("inspect", "Bridge")
        assert result["tracks"][0]["name"] == "Keyboard", result
        assert result["bpm"] == 165.25
        terminal.send("C")
        terminal.expect("CHORDS")
        terminal.send(b"\x1bOR")  # F3
        terminal.expect("CHORD TAKE")
        terminal.send(b"\t")
        terminal.expect("White key pads")
        terminal.send("t")
        terminal.expect("Played timing")
        terminal.send(b"\x1bOR")
        terminal.expect("REVIEW")
        terminal.send(b"\x12")  # A reload must not dismiss a take.
        terminal.expect("Review this take")
        terminal.send(b"\x1b", .25)
        terminal.expect("CHORDS")
        terminal.send("f")
        terminal.expect("EXPLORE")
        terminal.send(b"\x1b", .25)
        terminal.expect("CHORDS")
        terminal.send("K")
        terminal.expect("MATCH KEYS")
        terminal.send(b"\x1b", .25)
        terminal.send("S")
        terminal.expect("TRACKER")
        terminal.send(b"\x1b[21~")  # F10
        terminal.expect("MIDI sync armed")
        terminal.send(b"\x1b[21~")
        terminal.expect("Internal transport")
        terminal.send("E")
        terminal.expect("EXPORT")
        terminal.send("a")
        terminal.expect("Analysis complete", 15)
        terminal.send("b")
        terminal.expect("Export complete", 15)
        output = root / "exports" / "Bridge.wav"
        assert output.is_file() and output.read_bytes()[:4] == b"RIFF"
        terminal.send("i")
        terminal.expect("Export MIDI")
        terminal.send(b"\r")
        terminal.expect("MIDI export complete")
        mid = root / "exports" / "Bridge.mid"
        assert mid.is_file() and mid.read_bytes()[:4] == b"MThd"
        terminal.send("A")
        terminal.expect("ARRANGE")
        terminal.send("i")
        terminal.expect("Import MIDI")
        terminal.send(str(mid))
        terminal.send(b"\r")
        terminal.expect("MIDI · 0 notes")
        terminal.send(b"\x1a")
        terminal.expect("undid Import MIDI")
        terminal.send(b"\x13")
        terminal.expect("saved Bridge")
        assert cli("inspect", "Bridge")["rows"] == 16
        if cli("capabilities")["stretch"]:
            # Feed the silent export back to the same timeline. Preview must
            # keep the project folder free of newly rendered audio.
            clip = {"file":str(output),"row":0,"track":1,"length":8,"span":0.5}
            cli("apply", "Bridge", "-", edit={"ops":[{"op":"clips","pattern":"01","items":[clip]}]})
            terminal.send(b"\x12")
            terminal.expect("Reloaded Bridge")
            terminal.send("D")
            terminal.expect("Bridge.wav")
            terminal.send("h")
            terminal.expect("STRETCH & PITCH")
            terminal.send(b"\x1b[D")
            terminal.send(" ")
            terminal.expect("Hearing processed clip", 15)
            folder = root / "projects" / "Bridge" / "samples"
            assert not list(folder.glob("stretch-*.wav"))
            terminal.send("a")
            terminal.expect("Hearing original clip")
            terminal.send(b"\r")
            terminal.expect("Stretched to a new WAV", 15)
            terminal.send(b"\x13")
            terminal.expect("saved Bridge")
            placed = cli("song", "Bridge")["patterns"][0]["clips"][0]
            assert placed["length"] == 7
            assert (folder.parent / placed["file"]).is_file()
            assert output.is_file()
            terminal.send(b"\x1a")
            terminal.expect("undid Stretch clip")
            terminal.send(b"\x13")
            terminal.expect("saved Bridge")
            assert cli("song", "Bridge")["patterns"][0]["clips"][0]["file"] == str(output)
        # The agent places a single named chord. The human adjusts just
        # voice two and the agent reads the saved stack back by coordinate.
        rev = cli("inspect", "Bridge")["revision"]
        shape = {"symbol": "Dbmaj9(#11)/Ab", "velocity": 81}
        place = {"op": "cell", "pattern": "01", "row": 0, "track": 1, "chord": shape}
        branch = cli("apply", "Bridge", "-", edit={"revision": rev, "ops": [place]})
        before = cli("timeline", "Bridge", "--at", "0", "--track", "1", "--revision", branch["revision"])
        count = len(before["notes"])
        assert count >= 5 and all(n["velocity"] == 81 for n in before["notes"])
        terminal.send(b"\x12")
        terminal.expect("Reloaded Bridge")
        terminal.send("S")
        terminal.send("1")
        terminal.send(b"\x1b[H")
        terminal.send("a")
        terminal.expect(f"Voice 2/{count}")
        terminal.send(b"\t")
        terminal.send("+")
        terminal.send(b"\x13")
        terminal.expect("saved Bridge")
        current = cli("timeline", "Bridge", "--at", "0", "--track", "1")
        assert current["revision"] != branch["revision"]
        touched = [n for n in current["notes"] if n["velocity"] != 81]
        assert len(touched) == 1 and touched[0]["index"] == 1 and touched[0]["velocity"] == 82, touched
        assert current["tracks"][0]["chord_matches"] == before["tracks"][0]["chord_matches"]
        restore = {"op": "erase", "pattern": "01", "track": 1, "from": 0, "end": 1}
        cli("apply", "Bridge", "-", edit={"revision": current["revision"], "ops": [restore]})
        terminal.send(b"\x12")
        terminal.expect("Reloaded Bridge")
        print("Agent chord cell → human voice edit → agent timeline passed")
        terminal.send("q")
        assert terminal.finish(4) == 0
        print("Agent edit → notice → reload → tracker edit → save → CLI inspect → UI export passed")
    finally:
        terminal.close()
    # A headless one-shot exits after playing the complete silent arrangement.
    check = subprocess.run([*argv, "--headless", "--play"], env=env,
                           capture_output=True, text=True, timeout=12)
    assert check.returncode == 0, check
    assert "165.25 BPM" in check.stdout, check
    print("Silent one-shot playback passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-terminal-") as tmp:
        exercise(Path(sys.argv[1]).resolve(), Path(tmp))
