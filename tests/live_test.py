"""ion-song and the running program on the same open project."""
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import threading
import time

from terminal_test import Terminal


class Screen:
    """A terminal that keeps reading in the background, as a real one does."""

    def __init__(self, argv, env):
        self.terminal = Terminal(argv, env)
        self.lock = threading.Lock()
        self.running = True
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()

    def read(self):
        while self.running and self.terminal.process.poll() is None:
            with self.lock:
                self.terminal.pump(.03)
            time.sleep(.002)

    def send(self, data):
        with self.lock:
            self.terminal.send(data, .05)
        time.sleep(.25)

    def expect(self, text, seconds=6):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            with self.lock:
                if text in self.terminal.plain():
                    return
            time.sleep(.05)
        raise AssertionError(f"expected {text!r}:\n" + self.terminal.plain()[-2500:])

    def stop(self):
        self.running = False
        self.thread.join(2)


def exercise(build, root):
    env = dict(os.environ, HOME=str(root), ION_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    env.pop("ION_LIVE", None)
    env.pop("ION_SONG_FULL", None)

    def cli(*args, edit=None, reject=False):
        done = subprocess.run([str(build / "ion-song"), "--compact", *args], env=env, text=True, capture_output=True,
                              timeout=30, input=json.dumps(edit) if edit is not None else None)
        assert done.returncode == (2 if reject else 0), (args, done.stdout[:500], done.stderr[:900])
        return json.loads(done.stderr if reject else done.stdout)

    made = cli("new", "Live", "-", edit={"tracks": [{"track": 1, "engine": "chip"}], "song": {"bpm": 120},
                                         "ops": [{"op": "pattern", "pattern": "01", "rows": 64},
                                                 {"op": "notes", "pattern": "01", "items": [
                                                     {"row": 0, "track": 1, "note": 60, "velocity": 100, "gate": 60}]}]})
    assert made["written"] and made["rows"] == 64 and "tracks" not in made
    path = Path(made["path"])
    assert cli("live", "Live") == {"project": "Live", "open": False}
    screen = Screen([str(build / "ion"), "--project", "Live", "--silent", "--no-midi"], env)
    try:
        screen.expect("120")
        state = cli("live", "Live")
        assert state["open"] and state["revision"] == made["revision"] and not state["unsaved"]

        # An edit arrives while the song plays, without stopping it, and is saved.
        assert cli("live", "Live", "play", "--row", "0", "--loop")["open"]
        time.sleep(.6)
        assert cli("live", "Live")["playing"]
        result = cli("apply", "Live", "-", edit={"label": "Brighter lead", "params": {"track1.fader": -4},
                                                  "song": {"bpm": 132}})
        assert result["written"] and not result["open_in_program"]["unsaved"]
        assert result["open_in_program"]["playing"]
        screen.expect("Brighter lead")
        saved = json.loads(path.read_text())
        assert saved["song"]["bpm"] == 132 and saved["tracks"][0]["mixer"]["fader"] == -4
        assert cli("live", "Live")["playing"]

        # It is one undo step there, and ion-song sees the unsaved result.
        screen.send(b"\x1a")
        assert cli("inspect", "Live")["bpm"] == 120
        assert cli("live", "Live")["unsaved"]
        assert json.loads(path.read_text())["song"]["bpm"] == 132
        # The player's unsaved work stays unsaved, and an edit adds to it.
        result = cli("apply", "Live", "-", edit={"params": {"track1.pan": .25}})
        assert result["open_in_program"]["unsaved"]
        now = cli("song", "Live")
        assert now["bpm"] == 120
        old = result["revision"]
        cli("live", "Live", "stop")
        cli("apply", "Live", "-", edit={"revision": made["revision"], "song": {"bpm": 90}}, reject=True)
        cli("apply", "Live", "-", edit={"revision": old, "song": {"bpm": 90}})
        assert not cli("live", "Live")["playing"]

        # A closed terminal keeps unsaved work, and ion-song carries on from it.
        screen.terminal.process.send_signal(signal.SIGHUP)
        assert screen.terminal.process.wait(10) == 0
        assert path.with_name("project.autosave.json").exists()
        result = cli("apply", "Live", "-", edit={"song": {"swing": .1}})
        assert result["included_autosave"] and not path.with_name("project.autosave.json").exists()
        song = cli("song", "Live")
        assert song["bpm"] == 90 and song["swing"] == .1
    finally:
        screen.stop()
        screen.terminal.close()

    # Every problem in a batch is named at once, and nothing is written.
    before = path.read_bytes()
    error = cli("apply", "Live", "-", reject=True, edit={"ops": [
        {"op": "note", "pattern": "01", "row": 0},
        {"op": "pattern", "pattern": "02"},
        {"op": "wobble", "pattern": "01"}]})["error"]
    assert "ops[0] note" in error and "ops[1] pattern: unknown pattern: 02" in error and "ops[2] wobble" in error, error
    assert path.read_bytes() == before
    # A draft written in order survives being split into scenes.
    result = cli("apply", "Live", "-", edit={"song": {"harmony": {"draft": [{"symbol": "Am7", "rows": 32}, {"symbol": "F", "rows": 32}]}},
        "ops": [{"op": "write_draft", "pattern": "01", "track": 2, "row": 0},
                {"op": "scenes", "order": 0, "items": [{"label": "Chords", "tracks": [2]}, {"label": "All"}]}]})
    song = cli("song", "Live")
    assert not result["warnings"], result
    first = next(p for p in song["patterns"] if p["id"] == song["order"][0]["pattern"])
    assert any(n["track"] == 2 for n in first["notes"])
    for bad in ("--hidden", ".hidden", "-x"):
        assert "error" in cli("new", bad, reject=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-live-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
