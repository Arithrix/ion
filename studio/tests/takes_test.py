"""Capture, edit and revisit a loop set using an isolated PTY and agent tools."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def cli(action, *args, edit=None, error=False):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, "Takes", *args], env=env,
                                input=json.dumps(edit) if edit is not None else None, text=True,
                                capture_output=True, timeout=20)
        assert result.returncode == (2 if error else 0), result
        return json.loads(result.stderr if error else result.stdout)

    # A blank master lets the test verify the transport without requiring a
    # device, importing content or sending audio to a system stream.
    original = cli("new", "-", edit={"song": {"bpm": 222.5, "rows_per_beat": 8, "swing": .17},
                                      "ops": [{"op": "pattern", "pattern": "01", "rows": 8},
                                              {"op": "order", "action": "update", "index": 0,
                                               "entry": {"repeat": 2}}]})
    file = Path(original["path"])
    pristine = file.read_bytes()
    assert cli("takes")["sets"] == []
    argv = [str(build / "ion"), "--project", "Takes", "--silent", "--no-midi"]
    t = Terminal(argv, env, 80, 24)

    def send(key, expect=None, pause=.12):
        t.send(key, pause)
        if expect is not None:
            t.expect(expect, 12)
        assert t.process.poll() is None

    up, down, right, home = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[H"
    shift_right = b"\x1b[1;2C"
    try:
        t.expect("TRACKER")
        send("R")
        send("t", "Loop recording")
        send("5")
        send("r", "REHEARSE", .05)
        t.expect("RECORD")
        t.expect("COMP", 10)
        t.expect("Fade 5 ms")
        assert file.read_bytes() == pristine
        sets = cli("takes", "--revision", original["revision"])["sets"]
        assert len(sets) == 1, sets
        source = sets[0]
        name = source["file"]
        recording = file.parent / name
        wav = recording.read_bytes()
        assert source["count"] == 4 and source["track"] == 5 and source["rows"] == 8
        assert source["frames_per_pass"] == round(48000 * 60 / 222.5)
        check = cli("takes", "--file", name)["destination"]
        assert check["occurrences"] == 2 and check["overlaps"] == 0
        print("PTY captured four complete silent loops and retained an unchanged project")

        # Use all of pass 3. Keep a two-row selection from pass 2, then
        # exercise the editor's local undo/redo and comparison previews.
        send(up)
        send("a")
        send(up)
        send(right)
        send(shift_right, "Rows 001")
        send(b"\r")
        send("-")
        send("+")
        send(" ", "F8 stops")
        send("c", "F8 stops")
        send(b"\x1b[19~")  # F8
        t.resize(126, 37)
        t.pump(.2)
        send("K", "TRACKER")
        send(b"\x13")
        details = cli("takes", "--file", name)
        assert details["destination"]["editable"]
        assert details["selection"] == {"picks": [3, 2, 2, 3, 3, 3, 3, 3], "fade_ms": 5}, details
        placed = cli("song")["patterns"][0]["clips"]
        assert len(placed) == 3 and all(x["mode"] == "fit" for x in placed)
        assert placed[0]["length"] > placed[1]["row"]
        send(b"\x1a")  # one project-level undo for the entire edit
        send(b"\x13")
        assert cli("song")["patterns"][0]["clips"] == []
        send(b"\x19")
        send(b"\x13")
        assert cli("song")["patterns"][0]["clips"] == placed
        print("Range choices, comp preview, fade overlap, single-step undo and redo passed")

        # Replace this recognized edit through the agent API. A fresh write
        # without an update mode must be rejected even with the right token.
        revision = cli("inspect")["revision"]
        saved = file.read_bytes()
        op = {"op": "comp", "file": name, "take": 1, "fade_ms": 0}
        assert cli("apply", "-", edit={"revision": revision, "ops": [op]}, error=True)["error"]
        op["mode"] = "update"
        edit = {"revision": revision, "ops": [op]}
        assert not cli("apply", "-", "--dry-run", edit=edit)["written"]
        assert file.read_bytes() == saved
        altered = cli("apply", "-", edit=edit)
        assert altered["written"]
        assert cli("takes", "--file", name)["selection"]["picks"] == [1] * 8
        assert cli("takes", "--revision", revision, error=True)["error"]
        send(b"\x12", "Reloaded Takes")
        send("R")
        send("t")
        send("b", "Recorded passes")
        send(b"\r", "K updates")
        send("u", "Only this repetition")
        send(home)
        send(down)
        send(b"\r")
        send("K", "TRACKER")
        send(b"\x13")
        result = cli("song")
        assert len(result["patterns"]) == 2
        assert len(result["order"]) == 2
        first = result["order"][0]["pattern"]
        assert first != result["order"][1]["pattern"]
        assert cli("takes", "--file", name, "--pattern", first)["selection"]["picks"] == [2] + [1] * 7
        assert cli("takes", "--file", name, "--pattern", "01")["selection"]["picks"] == [1] * 8
        assert recording.read_bytes() == wav
        assert not list(root.rglob("*.writing-*"))
        t.send("q")
        assert t.process.wait(5) == 0
        print("Agent update, stale guard, reload, independent occurrence and unchanged underlying WAV passed")
    finally:
        t.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-pass-") as directory:
        run(Path(sys.argv[1]).resolve(), Path(directory))
