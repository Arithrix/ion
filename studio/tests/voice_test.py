"""Compare live register edits of one complex slash chord with a checked agent edit."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")
    name = "Voices"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    shape = {"symbol": "Dbmaj9(#11)/Ab", "rows": 4}
    draft = [shape, {**shape, "octave": 1}]
    first = cli("new", "-", edit={"song": {"harmony": {"draft": draft, "smooth": False}}})
    token = first["revision"]
    old, high = [slot["pitches"] for slot in first["draft"]]
    assert old == [56, 61, 65, 68, 72, 75, 79] and high == [key + 12 for key in old]
    edge, = first["voice_leading"]["transitions"]
    assert edge["travel"] == 84 and edge["largest"] == 12
    path = Path(first["path"])
    before = path.read_bytes()
    fit = {"op": "lead", "action": "fit"}

    def check(*ops, reject=False):
        return cli("apply", "-", "--dry-run", edit={"revision": token, "ops": ops}, reject=reject)

    fitted = check(fit)
    edge, = fitted["voice_leading"]["transitions"]
    assert edge["travel"] < 84 and fitted["draft"][0] == first["draft"][0]
    assert len(edge["links"]) == 7 and fitted["voice_leading"]["return"]["travel"] == edge["travel"]
    move = {"op": "lead", "action": "move", "index": 0, "voice": 7, "steps": 1}
    placed = {**fit, "action": "set", "index": 0, "pitches": old[:-1] + [91]}
    frozen = {**fit, "action": "freeze"}
    assert check(move)["draft"] == check(placed)["draft"]
    assert check(move, {**fit, "action": "release"})["draft"] == first["draft"]
    assert all(s["octaves"] == [0]*7 for s in check(frozen)["draft"])
    assert check({**fit, "pins": [0, 1]})["draft"] == first["draft"]
    for bad in [
        {**fit, "low": 90, "high": 89}, {**fit, "pins": [1, 1]}, {**fit, "pins": [2]},
        {**fit, "profile": "other"}, {**fit, "keep_top": "no"},
        {**move, "steps": 0}, {**move, "voice": 0}, {**move, "voice": 8}, {**move, "index": 2},
        {**placed, "pitches": old[:-1] + [78]}, {**placed, "pitches": old[1:] + [92]},
        {**placed, "pitches": old[::-1]}, {**placed, "pitches": old[:-1]},
    ]:
        check(bad, reject=True)
    for invalid in [[1], [0]*6 + [11], [0]*6 + [1.5], [1] + [0]*6]:
        cli("apply", "-", edit={"revision": token, "song": {"harmony": {
            "draft": [{**shape, "octaves": invalid}]}}}, reject=True)
    assert path.read_bytes() == before
    t = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(key, text=None):
        t.send(key, .15)
        if text:
            t.expect(text, 7)

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send("v", "VOICE LEADING")
        send("m", "Hear on edit off")
        send("g", "fitted unpinned")
        send(b"\x1a", "Undid voicing")
        send(b"\x19", "Restored voicing")
        send("h", "Keep top line on")
        send(b"\x1b[5~", "Top is locked")
        send("h")
        send(b"\r", "Updated draft")
        assert path.read_bytes() == before
        send(b"\x13", "saved Voices")
        saved = cli("inspect")
        assert saved["draft"] == fitted["draft"] and saved["voice_leading"] == fitted["voice_leading"]
        t.resize(132, 35)
        t.pump(.25)
        send("v", "VOICE LEADING")
        send(b"\t", "Compact")
        send("X", "Released octave")
        for key in ("z", " ", "a", "A", "o", "O"):
            send(key, "VOICE LEADING")
        send(b"\x1b[19~")
        send(b"\x1b", "CHORDS")
        send(b"\x13")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    current = cli("inspect")
    assert current["draft"] == fitted["draft"]
    assert not cli("timeline", "--kind", "note")["events"]
    dest = {"write_draft": {"pattern": "01", "row": 0, "track": 1}}
    events = cli("timeline", "--kind", "note", "--edit", "-", edit=dest)["events"]
    assert sorted(e["note"] for e in events) == sorted(n for slot in current["draft"] for n in slot["pitches"])
    update = {"op": "slot", "action": "update", "index": 1}
    token = current["revision"]
    assert check({**update, "chord": {"velocity": 57}})["draft"] == current["draft"]
    assert check({**update, "chord": {"symbol": shape["symbol"]}})["draft"][1]["octaves"] == []
    assert cli("validate")["valid"]
    print("Voice UI, loop and register constraints, agent equivalence, write-back and validation passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
