"""Use a silent strip to take one complex voicing through both editors."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, "Reading", *args], env=env,
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    first = cli("new", "-", edit={
        "tracks": [{"track": 1, "name": "Empty sampler", "engine": "sampler"}],
        "song": {"order": [{"pattern": "01", "transpose": 2}],
                 "harmony": {"draft": [{"symbol": "Dbmaj9(#11)/Ab", "rows": 4, "strum": -.58, "velocity": 86}]}},
        "write_draft": {"track": 1, "order": 0, "row": 2}})
    original = cli("song")
    no_draft = cli("apply", "-", edit={"revision": first["revision"], "song": {"harmony": {"draft": []}}})
    revision = no_draft["revision"]
    path = Path(first["path"])
    prior = path.read_bytes()
    source = ("--order", "0", "--track", "1", "--revision", revision)
    read = cli("read-chords", *source)
    assert (read["first"], read["end"], read["transpose"], read["exact"]) == (2, 6, 2, True)
    stack = read["stacks"][0]
    assert stack["pitches"] == first["draft"][0]["pitches"]
    assert stack["chord"]["quality"] == "maj9#11" and stack["chord"]["bass"] == 8
    assert abs(stack["chord"]["strum"] + .58) < 1e-8
    raw = cli("read-chords", "--pattern", "01", "--track", "1", "--full")
    assert raw["stacks"][0]["pitches"] == [n - 2 for n in stack["pitches"]]
    assert raw["end"] == 64 and not raw["exact"]
    copy = {"ops": [{"op": "read_chords", **read["source"], "action": "replace"}],
            "write_draft": {"order": 0, "track": 1, "row": 9}}
    again = cli("read-chords", *source, "--from", "9", "--edit", "-", edit=copy)
    assert again["first"] == 9 and again["exact"] and again["stacks"][0]["chord"] == stack["chord"]
    for extra in [{"pattern": "01"}, {"order": 2}, {"order": -1}, {"order": 0.5}]:
        cli("apply", "-", "--dry-run", edit={**copy, "write_draft": {**copy["write_draft"], **extra}}, reject=True)
    for extra in [("--order", "1"), ("--pattern", "01"), ("--minimum", "13"), ("--window", "-1"),
                  ("--from", "3"), ("--unknown", "0")]:
        cli("read-chords", *source, *extra, reject=True)
    cli("read-chords", "--order", "0", "--track", "1", "--revision", first["revision"], reject=True)
    preview = {"ops": [{"op": "note", "action": "update", "pattern": "01",
                        "match": {k: original["patterns"][0]["notes"][0].get(k, 0) for k in ("row","track","note","delay")},
                        "changes": {"velocity": 1}}]}
    altered = cli("read-chords", *source, "--edit", "-", edit=preview)
    assert altered["preview"] and not altered["exact"] and "Used highest velocity" in altered["stacks"][0]["differences"]
    op = {"op": "read_chords", "order": 0, "track": 1, "action": "store", "name": "Checked"}
    batch = {"revision": revision, "ops": [*preview["ops"], op]}
    cli("apply", "-", "--dry-run", edit=batch, reject=True)
    op["allow_changes"] = True
    assert not cli("apply", "-", "--dry-run", edit=batch)["written"]
    assert path.read_bytes() == prior
    print("Pattern, occurrence, revision and lossy conversion checks passed")

    t = Terminal([str(build / "ion"), "--project", "Reading", "--silent", "--no-midi"], env, 80, 24)

    def send(key, label=None):
        t.send(key, .16)
        if label:
            t.expect(label, 7)

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send("Z", "READ CHORDS")
        send("o", "Loop")
        send("a", "Source")
        send(b"\x1b[19~")  # F8
        t.resize(106, 32)
        t.pump(.15)
        send("n", "separate chord draft")
        send("Saved")
        send(b"\r", "Saved Saved")
        assert path.read_bytes() == prior
        send(b"\r", "tracker unchanged")
        send(b"\x1a", "undid")
        send(b"\x19", "redid")
        send(b"\x13", "saved Reading")
        after = cli("song")
        assert after["patterns"] == original["patterns"]
        assert after["harmony"]["ideas"][0]["draft"] == after["harmony"]["draft"]
        assert cli("inspect")["draft"][0]["pitches"] == first["draft"][0]["pitches"]
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    print("Controller-sized voicing, comparison, save as idea, undo, redo and exact tracker preservation passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
