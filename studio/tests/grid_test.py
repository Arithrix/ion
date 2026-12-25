"""Exercise the tracker grid and agent on the same silent test strip."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, folder):
    env = dict(os.environ, HOME=folder, ION_STUDIO_HOME=folder, TERM="xterm-256color", LANG="C.UTF-8")

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, "Grid", *args], env=env,
                           text=True, capture_output=True,
                           input=None if edit is None else json.dumps(edit), timeout=40)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    first = cli("new", "-", edit={
        "tracks": [{"track": 1, "name": "Pad check", "engine": "drum"}],
        "song": {"order": [{"pattern": "01", "transpose": 4}]}})
    pads = first["tracks"][0]["pads"]
    assert [p["note"] for p in pads] == list(range(36, 52))
    assert all(p["status"] == "empty" and p["target"].endswith(".note") for p in pads)
    path = Path(first["path"])
    before = path.read_bytes()
    t = Terminal([str(build / "ion"), "--project", "Grid", "--silent", "--no-midi"], env, 80, 24)

    def send(key, expect=None):
        t.send(key, .18)
        if expect:
            t.expect(expect)

    try:
        t.expect("TRACKER")
        send("G", "DRUM GRID")
        # SGR mouse events are 1-based. The 16-key kit has 16 columns of
        # four cells and a 16-cell name column in an 80-column terminal.
        send(b"\x1b[<0;17;5M\x1b[<32;29;5M\x1b[<0;29;5m")
        send(b"\x1a", "undid Grid")
        send(b"\x19", "redid Grid")
        assert path.read_bytes() == before
        send(b"\x13", "saved Grid")
        saved = cli("inspect")
        revision = saved["revision"]
        events = cli("song")["patterns"][0]["notes"]
        assert [(n["note"], n["row"]) for n in events] == [(32, r) for r in range(4)], events
        source = {"pattern": "01", "track": 1, "from": 0, "end": 4, "pitches": [32]}
        edit = {"revision": revision, "ops": [
            {**source, "op": "transform", "velocity": 59},
            {**source, "op": "copy", "row": 1, "move": True, "overlay": True}]}
        assert not cli("apply", "-", "--dry-run", edit=edit)["written"]
        written = cli("apply", "-", edit=edit)
        assert written["written"]
        cli("apply", "-", edit=edit, reject=True)
        send(b"\x12", "Reloaded Grid")
        t.resize(120, 34)
        t.pump(.3)
        send("G", "TRACKER")
        send(b"\x1b[H")
        send(b"\x1b[B")
        send("G", "DRUM GRID")
        send("h", "PIANO ROLL")
        send("t")
        send("+")
        send(b"\x13", "saved Grid")
        after = cli("song")
        events = after["patterns"][0]["notes"]
        assert [(n["row"], n["velocity"]) for n in events] == [(1, 60), (2, 59), (3, 59), (4, 59)], events
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    print("Passed real mouse paint, grouped undo, transposed pad pitch, agent move, resize and grid field entry")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        run(Path(sys.argv[1]).resolve(), folder)
