"""Play and swap drum sounds at the terminal, share kits without external media."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, edit=None, reject=False, name="Console"):
        cmd = [str(build / "ion-song"), "--compact", action]
        if action != "kits":
            cmd.append(name)
        result = subprocess.run([*cmd, *args], input=json.dumps(edit) if edit is not None else None,
                                env=env, text=True, timeout=30, capture_output=True)
        assert result.returncode == (2 if reject else 0), (edit, result.args, result.stderr[:500])
        return json.loads(result.stderr if reject else result.stdout)

    index = cli("kits")
    assert index["count"] == 6 and index["pad_count"] == 16 and index["first_note"] == 36
    pieces = set()
    for kit in index["kits"]:
        pads = cli("kits", "--id", kit["id"])["kits"][0]["pads"]
        assert len(pads) == 16 and [p["note"] for p in pads] == list(range(36, 52))
        pieces.update(p["drum"] for p in pads)
        assert [p["pad"] for p in pads if p["choke"]] == [7, 9, 11]
    assert len(pieces) == 96
    cli("kits", "--id", "typo", reject=True)
    hit = {"op": "steps", "track": 1, "pattern": "01", "hit": 36, "line": "x"}
    track = {"track": 1, "kit": "sub", "samples": [{"pad": 3, "drum": "dust.pedal"}]}
    reference = cli("new", "-", edit={"tracks": [track], "ops": [hit]}, name="Agent")
    assert reference["tracks"][0]["pads"][2]["drum"] == "dust.pedal"
    assert cli("media", name="Agent")["files"] == 0
    imported = cli("import", reference["path"], "--collect", name="Portable")
    assert imported["tracks"] == reference["tracks"]
    assert cli("media", name="Portable")["files"] == 0
    expected = cli("show", name="Agent")["tracks"]
    assert expected == cli("show", name="Portable")["tracks"]
    assert cli("analyze", "--end", "4", "--tail", "0", name="Portable")["sample_peak_dbfs"] > -20
    keep = {"track1.drum.pad3.note": 80, "track1.drum.pad3.tune": 6}
    baseline = cli("new", "-", edit={"tracks": [track], "params": keep}, name="Swap")
    for selection in [{"kit_mode": "sounds"}, {"kit_mode": "fill"}, {}]:
        change = {"revision": baseline["revision"], "tracks": [{"track": 1, "kit": "glass", **selection}]}
        result = cli("apply", "-", edit=change, name="Swap")
        baseline = result
        pad = result["tracks"][0]["pads"][2]
        assert pad["note"] == 80 and pad["drum"] == "glass.snare"
    reset = {"revision": baseline["revision"], "tracks": [{"track": 1, "kit": "wire", "reset_keys": True}]}
    assert cli("apply", "-", edit=reset, name="Swap")["tracks"][0]["pads"][2]["note"] == 38

    init = cli("new", "-", edit={"ops": [hit]})
    file = Path(init["path"])
    data = file.read_bytes()
    for bad in [{"kit": "misspelled"}, {"kit": "arc", "engine": "fm"}, {"kit_mode": "fill"},
                {"kit": "sub", "sound": "felt_tines"}, {"reset_keys": True}, {"kit": "sub", "reset_keys": 1},
                {"kit": "sub", "kit_mode": "fill", "reset_keys": True}, {"kit": "dust", "kit_mode": "one"},
                {"kit": "arc", "samples": [{"pad": 1, "drum": "sub.kick", "file": "ambiguous.wav"}]},
                {"kit": "arc", "samples": [{"pad": 1, "drum": "arc.invalid"}]},
                {"kit": "arc", "samples": [{"pad": 1, "drum": "arc.kick"}, {"pad": 1, "drum": "arc.rim"}]}]:
        cli("apply", "-", edit={"tracks": [{"track": 1, **bad}], "revision": init["revision"]}, reject=True)
        assert data == file.read_bytes()
    print("Kit IDs, renders, import, trigger maps, rejected edits and portable pads passed", flush=True)

    t = Terminal([str(build / "ion"), "--project", "Console", "--silent", "--no-midi"], env, 80, 24)

    def send(key, caption=None):
        t.send(key, .16)
        if caption:
            t.expect(caption, 6)

    try:
        t.expect("TRACKER")
        send("K", "DRUM KITS")
        send("x", "Listening")
        send("o", "Original instrument")
        send(b"\x1b[C", "Sub Rim")
        send("b", "Listening")
        send(b"\x1b[17~", "Listening")
        send("o", "Original instrument")
        send(b"\x1b[19~")
        assert data == file.read_bytes()
        send(b"\r", "Loaded Sub")
        send(b"\x13", "saved Console")
        kit = cli("inspect")["tracks"][0]["pads"]
        assert len(kit) == 16 and all(p["drum"].startswith("sub.") for p in kit)
        t.resize(120, 35)
        t.pump(.25)
        send("K", "DRUM KITS")
        send("m", "Sounds")
        send("m", "Fill empty")
        send(b"\r", "No empty pads")
        send("i", "One pad")
        send(".", "Pad 03")
        send(b"\x1b[C", "Dust")
        send("q", "Dust Pedal hat")
        send(b"\r", "Replace 1 pad?")
        send(b"\x1b", "One pad")
        send(b"\r", "Replace 1 pad?")
        send(b"\r", "Loaded Dust Pedal hat")
        send(b"\x13", "saved Console")
        assert cli("show")["tracks"] == expected
        send(b"\x1a")
        send(b"\x13", "saved Console")
        assert cli("inspect")["tracks"][0]["pads"] == kit
        send(b"\x19")
        send(b"\x13", "saved Console")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("show")["tracks"] == expected and cli("validate")["valid"]
    print("Terminal A/B, loop, individual hits, replacement confirmation, undo, redo and agent parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
