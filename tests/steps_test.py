"""Compact tracker lines exchanged between an agent and the user's terminal."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, edit=None, reject=False, name="Probe"):
        result = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                                input=json.dumps(edit) if edit is not None else None,
                                env=env, text=True, timeout=30, capture_output=True)
        assert result.returncode == (2 if reject else 0), (edit, result.args, result.stderr[:500])
        return json.loads(result.stderr if reject else result.stdout)

    shape = {"symbol": "Dbmaj9(#11)/Ab"}
    init = {"tracks": [{"track": 1, "engine": "plaits"}], "params": {"track1.plaits.poly": 8},
            "song": {"harmony": {"draft": [shape]}},
            "ops": [{"op": "pattern", "pattern": "01", "rows": 16},
                    {"op": "order", "action": "update", "index": 0, "entry": {"repeat": 2, "transpose": 1}}]}
    result = cli("new", "-", edit=init)
    saved = Path(result["path"])
    token = result["revision"]
    before = saved.read_bytes()
    bare = cli("steps", "--pattern", "01")
    assert bare["uses"] == 2 and bare["rows"] == 16 and len(bare["ops"]) == 8
    assert all(op["line"] == ".*16" for op in bare["ops"])
    stack = {"op": "steps", "pattern": "01", "track": 1, "line": "@0:v94 - .!"}
    sub = {**stack, "track": 6, "line": ". X--", "stride": 2, "repeat": 2, "hit": 36}
    overlay = {**stack, "track": 6, "line": "x..!", "hit": 38, "mode": "overlay"}
    click = {**stack, "track": 6, "line": ".x..", "hit": 36, "mode": "hit"}
    edit = {"revision": token, "ops": [stack, sub, overlay, click]}
    compact = cli("steps", "--order", "0", "--edit", "-", edit=edit)
    assert compact["preview"] and compact["transpose"] == 1
    assert compact["ops"][0]["line"].count("+") == 6 and compact["uses"] == 2
    hit = cli("steps", "--track", "6", "--pitch", "36", "--pattern", "01", "--edit", "-", "--end", "4", edit=edit)
    assert hit["ops"][0]["line"] == ".x.." and hit["ops"][0]["hit"] == 36
    assert compact["ops"][5]["line"].startswith("D1 C1 .!")
    replay = {"revision": token, "ops": compact["ops"]}
    assert cli("steps", "--order", "0", "--edit", "-", edit=replay) == compact
    assert cli("timeline", "--edit", "-", edit=edit) == cli("timeline", "--edit", "-", edit=replay)
    assert saved.read_bytes() == before

    for bad in [{"track": 0}, {"track": 9}, {"track": True}, {"line": None}, {"line": 60}, {"line": ""},
                {"line": "@1"}, {"line": "X:r0"}, {"line": "X:d1"}, {"line": "[bad]"}, {"line": "x*17"},
                {"line": "60+60"}, {"line": "x--:v1"}, {"line": "x:g0"}, {"mode": "bad"}, {"stride": 0},
                {"from": 16}, {"repeat": 5}, {"hit": -1}, {"chance": 101}, {"gate": True}, {"delay": True},
                {"chance": False}, {"ratchet": 0}, {"unknown": 0}]:
        cli("apply", "-", edit={"revision": token, "ops": [stack, {**sub, **bad}]}, reject=True)
    cli("apply", "-", edit={"revision": token, "ops": [{**stack, "mode": "hit", "line": "x"}]}, reject=True)
    for flags in [(), ("--order", "1"), ("--order", "0", "--pattern", "01"), ("--pattern", "bad"),
                  ("--pitch", "3", "--order", "0"), ("--order", "0", "--track", "0"),
                  ("--order", "0", "--from", "4", "--end", "4"), ("--order", "0", "--end", "17"),
                  ("--order", "0", "--fold"), ("--order", "0", "--revision", "0"*16)]:
        cli("steps", *flags, reject=True)
    assert saved.read_bytes() == before

    # The same operation reads earlier draft changes in a single batch.
    cli("new", "-", name="Agent", edit={**init, "ops": [*init["ops"], stack]})
    expected = cli("song", name="Agent")
    readback = cli("steps", "--track", "1", "--order", "0", "--midi", name="Agent")
    assert readback["ops"][0]["line"].startswith("56:v94:g1.9+61:v94:g1.9")
    assert cli("validate", name="Agent")["valid"]
    print("Compact steps, single-key drum changes, atomic failure and revision-safe round trips passed", flush=True)

    # A whole beat by pad names, on a track past the first eight.
    beat = {"kick": "x...x...x...x...", "clap": "....x.......x...", "hat": "..x...x...x...x."}
    cli("new", "-", name="Beat", edit={"tracks": [{"track": 12, "kit": "sub"}, {"track": 11, "sound": "reese"}], "ops": [
        {"op": "pattern", "pattern": "01", "rows": 16},
        {"op": "steps", "pattern": "01", "track": 12, "lines": beat},
        {"op": "steps", "pattern": "01", "track": 12, "hit": "open", "line": "..............X."},
        {"op": "cell", "pattern": "01", "track": 11, "row": 0, "items": [{"note": "A0", "gate": 4}]},
        {"op": "cell", "pattern": "01", "track": 11, "row": 8, "chord": {"symbol": "Am7"}}]})
    drums = cli("steps", "--track", "12", "--pattern", "01", name="Beat")["ops"]
    assert len(drums) == 1 and set(drums[0]["lines"]) == {"kick", "clap", "hat", "open"}, drums
    assert drums[0]["lines"]["kick"].replace(" ", "").replace("|", "") == beat["kick"], drums
    fewer = {**drums[0], "lines": {"kick": "x...x...x...x...", "snare": "....x.......x..."}}
    cli("apply", "-", name="Beat", edit={"ops": [fewer]})
    after = cli("steps", "--track", "12", "--pattern", "01", name="Beat")["ops"][0]["lines"]
    assert set(after) == {"kick", "snare"}, after
    assert cli("steps", "--track", "11", "--pattern", "01", name="Beat")["ops"][0]["line"].startswith("A0:g4")
    wrong = cli("apply", "-", name="Beat", edit={"ops": [{**fewer, "lines": {"gong": "x"}}]}, reject=True)
    assert "has no pad called" in wrong["error"] and "Kick" in wrong["error"], wrong

    t = Terminal([str(build / "ion"), "--project", "Probe", "--silent", "--no-midi"], env, 80, 24)

    def send(k, caption=None):
        t.send(k, .15)
        if caption:
            t.expect(caption, 6)

    try:
        t.expect("TRACKER")
        send("t", "STEP TEXT")
        send("@0:v93 - .!", "Preview")
        send(b"\x01")
        send(b"\x1b[C"*6)
        send(b"\x7f")
        send("4", "94")
        send(b"\r", "Line")
        send(" ", "Listening")
        send("o", "Original")
        send(b"\x1b[19~")
        send(b"\r", "Wrote 8")
        send(b"\x13", "saved Probe")
        assert cli("song") == expected
        actual = cli("steps", "--track", "1", "--order", "0", "--midi")
        assert actual["ops"] == readback["ops"]
        t.resize(128, 36)
        t.pump(.25)
        send("t")
        send(b"\x12", "Read strip")
        send(b"\x15")
        send(b"\x1a", "Preview")
        send(b"\x19")
        send("x*17", "extends past")
        send(b"\x1b", "TRACKER")
        send("t")
        send(b"\x0c", "Read key")
        send(b"\x15")
        send("x:v61", "Preview")
        send(b"\r")
        send(b"\r", "Wrote 1")
        send(b"\x13", "saved Probe")
        changed = cli("song")
        part = changed["patterns"][0]["notes"]
        assert len(part) == 8 and part[0]["note"] == 56 and part[0]["velocity"] == 61
        assert part[1:] == expected["patterns"][0]["notes"][1:]
        send(b"\x1a", "Step text")
        send(b"\x13", "saved Probe")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("song") == expected and cli("validate")["valid"]
    print("Terminal caret, original versus edited loop, single key, local undo and save passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
