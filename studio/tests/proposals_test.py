"""Exercise proposal storage and the running terminal over a private, silent workspace."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import wave

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    project = "Test Desk"

    def call(command, *args, edit=None, rejected=False):
        proc = subprocess.run([str(build / "ion-song"), "--compact", command, project, *args],
                              input=None if edit is None else json.dumps(edit),
                              env=env, capture_output=True, text=True, timeout=35)
        assert proc.returncode == (2 if rejected else 0), proc
        return json.loads(proc.stderr if rejected else proc.stdout)

    path = root / "calibration.wav"
    with wave.open(str(path), 'wb') as out:
        out.setparams((2, 2, 48000, 0, 'NONE', ''))
        out.writeframes((bytes(4092) + struct.pack("<hh", 4096, -4096)) * 40)
    initial = call("new", "-", edit={
        "ops": [{"op": "pattern", "pattern": "01", "rows": 16},
                {"op": "clips", "pattern": "01", "items": [
                    {"row": 0, "track": 1, "length": 16, "file": str(path), "fade_in": 0, "fade_out": 0}]}]})
    file = Path(initial["path"])
    saved = file.read_bytes()
    token = initial["revision"]
    proposed = {"revision": token, "params": {"track1.fader": -6}}
    args = ("propose", "Headroom", "-", "--message", "Check the peak level")
    draft = call(*args, "--dry-run", edit=proposed)
    assert draft["dry_run"] and not draft["submitted"] and not draft["written"]
    assert not (file.parent / "proposals").exists()
    assert call("proposals")["proposals"] == []
    assert "error" in call("propose", "Bad title\n", "-", edit=proposed, rejected=True)
    assert "error" in call(*args, edit={"revision": "stale"}, rejected=True)
    assert "error" in call(*args, edit={}, rejected=True)
    assert "error" in call(*args, edit={"params": {"not.a.control": 1}}, rejected=True)
    assert call("proposals")["proposals"] == []
    assert file.read_bytes() == saved

    term = Terminal([str(build / "ion"), "--project", project, "--silent", "--no-midi"], env)
    try:
        term.expect("TRACKER")
        term.send("n")
        term.expect("Track name")
        term.send(b"\x15")
        term.send("Human")
        term.send(b"\r")
        submitted = call(*args, edit=proposed)
        info = submitted["proposal"]
        proposal = info["id"]
        assert proposal == draft["proposal"]["id"]
        assert submitted["submitted"] and not submitted["written"]
        assert submitted["revision"] == token == info["base_revision"]
        assert not call(*args, edit=proposed)["submitted"]
        assert call("proposals")["proposals"] == [info]
        detail = call("proposal", proposal, "--edit", "--details")
        assert detail["ready"] and not detail["conflicts"] and detail["edit"] == proposed
        assert detail["details"] == ["T[1].mixer.fader   0 → -6"], detail
        for bad in (("../",), (proposal, "--edit", "--edit"), ("ffffffffffffffff",)):
            assert "error" in call("proposal", *bad, rejected=True)
        selection = ("--proposal", proposal)
        preview = call("inspect", *selection)
        assert preview["revision"] == token and preview["proposal_id"] == proposal
        control = call("read", "--track", "1", "--path", "/mixer/fader", *selection)
        assert control["proposal_id"] == proposal and control["value"] == -6
        point = call("timeline", "--at", "0", "--param", "track1.fader", *selection)
        assert point["preview"] and point["controls"]["track1.fader"]["value"] == -6
        assert point["proposal_id"] == proposal
        plain = call("analyze", "--tail", "0")
        changed = call("analyze", "--tail", "0", *selection)
        assert abs(plain["sample_peak_dbfs"] - changed["sample_peak_dbfs"] - 6) < .005
        assert changed["proposal_id"] == proposal
        assert "error" in call("analyze", "--revision", "stale", *selection, rejected=True)
        assert "error" in call("timeline", "--edit", "-", *selection, edit={}, rejected=True)
        target = root / "test-preview.wav"
        result = call("render", str(target), "--tail", "0", *selection)
        assert result["sample_peak_dbfs"] == changed["sample_peak_dbfs"]
        assert target.exists() and file.read_bytes() == saved
        term.expect("proposal waiting")
        term.send(b"\x10")
        term.expect("PROPOSALS")
        term.expect("Headroom")
        term.expect("edits stay")
        term.send("d")
        term.expect("mixer.fader")
        term.send(" ")
        term.expect("LUFS", 15)
        term.expect("Spc Stop")
        term.send("m")
        term.expect("LUFS")
        term.send("a")
        term.expect("dB")
        term.send("b")
        term.expect("LUFS")
        term.resize(60, 24)
        term.expect("b Proposal")
        term.send(b"\x1b[19~")
        term.expect("Spc Hear")
        term.resize(112, 34)
        term.send("x")
        term.expect("inbox is empty")
        assert call("proposals")["proposals"] == []
        assert call("proposals", "--archived")["proposals"][0]["id"] == proposal
        term.send(b"\t")
        term.expect("Archived proposal")
        term.send("x")
        term.expect("No archived proposals")
        term.send(b"\t")
        term.expect("Headroom")
        term.send(b"\r")
        term.expect("Applied proposal")
        assert file.read_bytes() == saved
        term.send(b"\x1a")
        term.expect("undid apply proposal")
        term.send(b"\x19")
        term.expect("redid apply proposal")
        term.send(b"\x13")
        term.expect("saved Test Desk")
        version = call("inspect")
        assert version["tracks"][0]["name"] == "Human"
        assert version["revision"] != token
        assert call("timeline", "--at", "0", "--param", "track1.fader")["controls"]["track1.fader"]["value"] == -6
        review = call("proposal", proposal)
        assert not review["ready"] and "already present" in review["reason"]
        assert not call("proposals")["proposals"]
        assert "error" in call("inspect", *selection, rejected=True)
        print("Unsaved human edit + proposal → A/B → archive and restore → undo, redo and save passed")

        # A single draft chord checks instrument fallback and scratch playback.
        # Cancel leaves the strip, draft and saved version untouched.
        before = file.read_bytes()
        one = {"revision": version["revision"], "ops": [
            {"op": "slot", "action": "insert", "chord": {"symbol": "Dbmaj9(#11)/Ab", "rows": 4}}]}
        chord_id = call("propose", "Check voicing", "-", edit=one)["proposal"]["id"]
        term.send(b"\x10")
        term.expect("t Draft T1")
        term.send("b")
        term.expect("Using Plaits", 15)
        term.send("a")
        term.expect("Empty chord draft")
        term.send("t")
        term.expect("t Song")
        term.send(b"\x1b", .3)
        term.expect("TRACKER")
        assert file.read_bytes() == before
        assert call("song")["harmony"]["draft"] == []
        assert call("proposals")["proposals"][0]["id"] == chord_id
        print("Isolated draft comparison and cancellation preserved the working project")

        # A direct editor can still update the saved version. Review by ear
        # using the external changes window, then close without reloading.
        direct = call("apply", "-", edit={"revision": version["revision"], "params": {"track1.fader": -3}})
        term.send(b"\x07")
        term.expect("External edits")
        term.send(" ")
        term.expect("LUFS", 15)
        term.send(b"\x1b", .25)
        term.expect("TRACKER")
        term.send(b"\x12")
        term.expect("Reloaded")
        assert call("inspect")["revision"] == direct["revision"]
        term.send("q")
        assert term.process.wait(timeout=5) == 0
        print("Ctrl+G A/B preview, cancellation and reload passed")
    finally:
        term.close()

    # A proposal may arrive while the player's crash recovery is pending.
    auto = file.with_name("project.autosave.json")
    original = file.read_bytes()
    auto.write_bytes(original + b' ')
    os.utime(auto, (time.time() + 20,) * 2)
    assert "error" in call("apply", "-", edit={"song": {"bpm": 111}}, rejected=True)
    incoming = call("propose", "After recovery", "-", edit={"song": {"bpm": 111}})
    assert incoming["recovery"] and incoming["submitted"]
    assert file.read_bytes() == original and auto.read_bytes() == original + b' '
    print("Proposal submission respected a foreign recovery file")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-inbox-") as tmp:
        exercise(Path(sys.argv[1]).resolve(), Path(tmp))
