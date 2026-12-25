"""Play and write notes on the computer keyboard in a real terminal."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def exercise(build, root):
    # Without a display, notes last a set time instead of as long as their key.
    env = dict(os.environ, ION_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8", ION_LETTERS="1")
    for name in ("DISPLAY", "XDG_CONFIG_HOME", "XDG_DATA_HOME"):
        env.pop(name, None)

    def cli(*args, edit=None):
        result = subprocess.run([str(build / "ion-song"), *args], input=json.dumps(edit) if edit is not None else None,
                                env=dict(env, ION_LIVE="0"), text=True, capture_output=True, timeout=15)
        assert result.returncode == 0, result
        return json.loads(result.stdout)

    def notes():
        return json.loads((root / "projects" / "Keys" / "project.json").read_text())["song"]["patterns"][0]["notes"]

    cli("new", "Keys", "-", edit={"song": {"bpm": 120}, "ops": [
        {"op": "pattern", "pattern": "01", "rows": 16}]})
    terminal = Terminal([str(build / "ion"), "--project", "Keys", "--silent", "--no-midi"], env)
    try:
        terminal.expect("TRACKER")
        terminal.expect("PLAY")
        terminal.send("e")  # a letter that isn't a shortcut here
        terminal.expect("chooses an engine")
        terminal.send(b"\x1be", .3)  # Alt+e
        terminal.expect("Instrument for track 1")
        terminal.send("p", .2)
        terminal.send(b"\r", .4)
        terminal.send("S", .3)
        terminal.expect("TRACKER")
        terminal.send("zxc", .3)
        terminal.send(b"\x13", .3)
        assert notes() == [], notes()
        terminal.send(b"\x1b", .4)  # Edit on
        terminal.expect("WRITE")
        terminal.send("z", .2)
        terminal.send("x", .2)
        terminal.send("q", .2)
        terminal.send(b"\x13", .3)
        terminal.expect("saved")
        written = notes()
        assert [n["note"] for n in written] == [60, 62, 72], written
        assert [n["row"] for n in written] == [0, 1, 2], written
        # With the pattern looping, notes land where the song is, with their length.
        terminal.send(b"\x1b[3~", .1)
        terminal.send(b"\x1b[18~", .5)  # F7
        for _ in range(3):
            terminal.send("m", .45)
        terminal.send(b"\x1b[19~", .3)  # F8
        terminal.send(b"\x13", .3)
        played = [n for n in notes() if n["note"] == 71]
        assert len(played) == 3, played
        assert len({n["row"] for n in played}) == 3, played
        assert all(1.5 < n["gate"] < 4 for n in played), played  # 300 ms at 8 rows a second
        terminal.send("`", .2)
        terminal.expect("shortcut")
        terminal.send("K", .3)
        terminal.expect("DRUM KITS")
        print("keyboard: notes play, write and record; shortcuts keep working")
    finally:
        terminal.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-keyboard-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
