"""Audition a synth over an unmodified project, then exchange that patch with an agent."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, HOME=str(root), ION_HOME=str(root), LANG="C.UTF-8", TERM="xterm-256color")
    name = "Patch"

    def cli(*args, edit=None, fail=False):
        r = subprocess.run([str(build / "ion-song"), "--compact", *args], capture_output=True, text=True,
                           input=json.dumps(edit) if edit is not None else None, timeout=40, env=env)
        assert r.returncode == (2 if fail else 0), r
        return json.loads(r.stderr if fail else r.stdout)

    bank = cli("sounds", "--limit", "100")
    assert len(bank["items"]) == bank["total"] == 72
    assert all(not row["user"] for row in bank["items"])
    options = cli("sounds", "--min-voices", "9", "--family", "Pads")
    assert len(options["items"]) == options["total"] == 3
    assert all(row["engine"] == "fm" for row in options["items"])
    one = cli("sounds", "--query", "drift ice")["items"]
    assert len(one) == 1 and one[0]["id"] == "drift_ice"
    source = cli("sounds", "--id", "felt_tines")
    assert source["params"]["poly"] == 16 and source["voices"] == 16
    for flags in [("--min-voices", "17"), ("--engine", "flute"), ("--query", "x", "--id", "felt_tines"),
                  ("--id", "user:../escape"), ("--family", "wrong"), ("--limit", "0")]:
        cli("sounds", *flags, fail=True)
    init = {"tracks": [{"track": 1, "sound": "felt_tines", "channel": 6}],
            "params": {"track1.pan": -.5}, "song": {"harmony": {"draft": [{"symbol": "Dbmaj9(#11)/Ab"}]}}}
    first = cli("new", name, "-", edit=init)
    token = first["revision"]
    assert first["tracks"][0]["factory_sound"] == "felt_tines"
    for changes in [{"engine": "acid"}, {"sound": "unknown"}, {"samples": []}, {"fm_patch": {"file": "x.syx"}}]:
        part = {"track": 1, "sound": "felt_tines", **changes}
        cli("apply", name, "-", edit={"revision": token, "tracks": [part]}, fail=True)
    path = Path(first["path"])
    before = path.read_bytes()
    cli("save-sound", name, "Agent", "--track", "1", "--revision", "stale", fail=True)
    cli("save-sound", name, "Agent", "--track", "1", "--revision", token)
    cli("save-sound", name, "Agent", "--track", "1", fail=True)
    assert cli("sounds", "--id", "user:Agent")["params"] == source["params"]
    t = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(key, label=None):
        t.send(key, .14)
        if label:
            t.expect(label, 8)

    def field(key, value, label):
        send(key)
        send(b"\x15")
        send(value)
        send(b"\r", label)

    try:
        t.expect("TRACKER")
        send("I")
        send("h", "SOUNDS")
        t.expect("Felt Tines")
        send(" ", "LIVE")
        send("c", "LIVE")
        send("v", "v 7+")
        send(b"\x1b[B", "Reed Room")
        send("o", "Original")
        send("l", "LIVE")
        send(b"\x1b[18~", "LIVE")
        send(b"\x1b[19~", "Original")
        send("*", "Sound starred")
        send("f", "1 / 1")
        send("0")
        send("u", "Agent")
        send("s")
        send("My Keys")
        send(b"\r", "Saved user:My Keys")
        send(b"\x1b", "Sound audition ended")
        assert path.read_bytes() == before
        t.resize(128, 34)
        t.pump(.2)
        send("h", "SOUNDS")
        send("f", "Reed Room")
        send("0")
        field("/", "drift ice", "Drift Ice")
        send(b"\r", "Replace instrument")
        assert path.read_bytes() == before
        send(b"\r", "Loaded Drift Ice")
        send(b"\x1a")
        send(b"\x19")
        send(b"\x13", "saved Patch")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    changed = cli("inspect", name)
    loaded = changed["tracks"][0]
    assert loaded["factory_sound"] == "drift_ice" and loaded["channel"] == 6
    assert cli("show", name)["tracks"][0]["mixer"]["pan"] == -.5
    assert cli("sounds", "--id", "user:My Keys")["params"] == source["params"]
    assert cli("sounds", "--factory")["total"] == 72 and cli("sounds")["total"] == 74

    if sys.version_info >= (3, 9):
        script = Path(__file__).resolve().parents[1] / "agent" / "ion_mcp.py"
        from mcp_test import Client
        os.environ["ION_SONG"] = str(build / "ion-song")
        argv = [sys.executable, "-I", "-B", str(script)]
        with Client(argv, root, "--sound-library", "--mode", "read") as c:
            c.initialize()
            assert c.call("workspace")["personal_sounds"]
            assert c.call("sounds", id="user:My Keys")["params"] == source["params"]
            check = c.call("check", project=name, revision=changed["revision"],
                           edit={"tracks": [{"track": 4, "sound": "user:My Keys"}]})
            assert check["tracks"][3]["factory_sound"] == "felt_tines"
    out = cli("apply", name, "-", edit={"revision": changed["revision"],
              "tracks": [{"track": 2, "sound": "user:My Keys"}], "params": {"track2.fm.poly": 12}})
    assert out["tracks"][1]["voices"] == 12 and "factory_sound" not in out["tracks"][1]
    assert cli("validate", name)["valid"]
    print("Synthesis catalog, audition, filter, star, program change, local capture, MCP opt-in and reuse passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(sys.argv[1]).resolve(), Path(tmp))
