"""Version discovery, terminal restore, undo and rescue from a damaged document."""
from __future__ import annotations

import fcntl
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    name = "History"

    def cli(action, *args, project=name, edit=None, reject=False):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, project, *args], env=env,
                                input=json.dumps(edit) if edit is not None else None, text=True,
                                capture_output=True, timeout=25)
        assert result.returncode == (2 if reject else 0), result
        return json.loads(result.stderr if reject else result.stdout)

    original = cli("new", "-", edit={"song": {"bpm": 115},
                                      "ops": [{"op": "pattern", "pattern": "01", "rows": 12}]})
    file = Path(original["path"])
    assert cli("history")["total"] == 0
    pristine = file.read_bytes()
    rev = original["revision"]
    cli("checkpoint", "Original", reject=True)
    first = cli("checkpoint", "Original", "--revision", rev)["version"]
    assert first["revision"] == rev and first["kind"] == "named"
    assert file.read_bytes() == pristine
    modified = cli("apply", "-", edit={"revision": rev, "song": {"bpm": 158},
                                       "ops": [{"op": "pattern", "pattern": "01", "rows": 20}]})
    current = modified["revision"]
    saved = file.read_bytes()
    assert saved != pristine and current != rev
    versions = cli("history", "--limit", "1")
    assert versions["next"] == 1 and versions["total"] == 2
    assert versions["versions"][0]["revision"] == rev
    assert cli("history", "--offset", "1")["versions"][0] == first
    assert len(list(file.parent.glob("versions/*.ion.json"))) == 2
    token = first["id"]
    assert cli("version", token, "--details")["details"]
    trial = ("restore", token, "--part", "pattern", "--pattern", "01", "--revision", current)
    cli(*trial, "--revision", current, reject=True)
    cli("restore", token, "--revision", rev, reject=True)
    cli("restore", token, "--part", "pattern", "--revision", current, reject=True)
    cli("version", "../project", reject=True)
    cli("version", token, "--part", "pattern", "--pattern", "missing", reject=True)
    cli("history", "--offset", "-1", reject=True)
    cli("checkpoint", "Already old", "--revision", rev, reject=True)
    check = cli(*trial, "--dry-run")
    assert check["changed"] and not check["written"] and check["revision"] == current
    assert cli("inspect", "--version", token)["rows"] == 12
    assert cli("read", "--version", token, "--path", "/song/bpm")["value"] == 115
    clip = cli("render", str(root / "reference.wav"), "--version", token, "--tail", "0")
    assert clip["version_id"] == token and (root / "reference.wav").exists()
    assert file.read_bytes() == saved
    print("JSON checkpoints, bounded pages, historical inspection and isolated silent mixdown passed")

    t = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(data, expected=None, pause=.13):
        t.send(data, pause)
        if expected is not None:
            t.expect(expected, 8)
        assert t.process.poll() is None

    try:
        t.expect("TRACKER")
        send(b"\x14", "VERSIONS")
        send(b"\t", "Original")
        send("d", "fields / cells")
        send(" ", "Spc Stop")
        t.expect("Silent output", 20)
        send("a")
        send("b")
        send(b"\x1b[19~", "Spc Hear")
        t.resize(128, 36)
        t.pump(.2)
        send("4", "choose pattern")
        send(b"\r", "Restored to working copy")
        assert file.read_bytes() == saved
        send(b"\x1a", "undid restore version")
        send(b"\x19", "redid restore version")
        send(b"\x13", "saved History")
        song = cli("song")
        assert song["bpm"] == 158 and song["patterns"][0]["rows"] == 12
        print("Terminal version A/B, pattern-only restore, undo and redo passed")
        # A named version can include the player's unsaved work.
        send("n", "Track name")
        send(b"\x15")
        send("Local strip")
        send(b"\r")
        send(b"\x14", "VERSIONS")
        send("n", "Name the current working copy")
        send("Desk")
        send(b"\r", "Checkpoint saved")
        local = cli("history", "--kind", "named")["versions"][0]
        assert local["title"] == "Desk"
        assert cli("inspect", "--version", local["id"])["tracks"][0]["name"] == "Local strip"
        assert cli("inspect")["tracks"][0]["name"] != "Local strip"
        send(b"\x1b", "TRACKER")
        send(b"\x13")
        t.send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()

    # Stored project files are human-readable, ordinary format 11 documents.
    for copy in file.parent.glob("versions/*.ion.json"):
        assert json.loads(copy.read_bytes())["format"] == 11
    refreshed = cli("inspect")["revision"]
    rollback = cli("restore", token, "--revision", refreshed)
    assert rollback["written"] and cli("inspect")["rows"] == 12 and cli("song")["bpm"] == 115
    assert cli("history", "--kind", "automatic")["versions"][0]["revision"] == refreshed
    damaged = b'{"format":11,'
    file.write_bytes(damaged)
    assert cli("history")["revision"] is None
    assert cli("history")["project_error"]
    cli("fork-version", token, name, reject=True)
    copy = cli("fork-version", local["id"], "Rescued")
    assert copy["tracks"][0]["name"] == "Local strip" and copy["written"]
    assert cli("song", project="Rescued")["bpm"] == 158
    cli("fork-version", token, "Rescued", reject=True)
    assert file.read_bytes() == damaged
    assert not list(root.rglob("*.writing-*"))
    print("Unsaved checkpoints, CLI restore, damaged-file recovery and collision guards passed")

    # Keep the live document accessible after a real cross-process lock
    # collision during quit, then try again after that writer finishes.
    folder = Path(copy["path"]).parent
    autosave = folder / "project.autosave.json"
    argv = [str(build / "ion"), "--project", "Rescued", "--silent", "--no-midi"]
    t = Terminal(argv, env, 104, 30)
    try:
        t.expect("TRACKER")
        send("n", "Track name")
        send(b"\x15")
        send("Unsaved input")
        send(b"\r")
        handle = os.open(folder, os.O_DIRECTORY | os.O_RDONLY)
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
            send("q", "Unsaved changes")
            send("q", "Autosave failed")
            assert not autosave.exists()
        finally:
            os.close(handle)
        t.send("q")
        assert t.process.wait(8) == 0 and autosave.is_file()
    finally:
        t.close()
    t = Terminal(argv, env, 104, 30)
    try:
        t.expect("Recover?")
        updated = autosave.read_bytes() + b" "
        autosave.write_bytes(updated)
        send("d", "recovery file kept")
        assert autosave.read_bytes() == updated
        t.send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    t = Terminal(argv, env, 104, 30)
    try:
        t.expect("Recover?")
        send("r", "Recovered unsaved changes")
        send(b"\x13", "saved Rescued")
        assert not autosave.exists()
        assert cli("inspect", project="Rescued")["tracks"][0]["name"] == "Unsaved input"
        t.send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    print("Lock failure, retry and changed autosave protection at startup passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-history-") as directory:
        exercise(Path(sys.argv[1]).resolve(), Path(directory))
