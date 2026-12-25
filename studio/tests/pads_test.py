"""One complex chord, unbound keys and a merged agent/human controller layout."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")
    name = "Keys"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    base = {"op": "chord_pad", "pad": 16}
    shape = {"symbol": "Dbmaj9(#11)/Ab", "rows": 7, "play": {"mode": "up"}}
    set_pad = {**base, "action": "set", "trigger": 36, "label": "Try this", "chord": shape}
    first = cli("new", "-", edit={"ops": [set_pad]})
    token = first["revision"]
    data = first["chord_pads"]
    assert not data["thru"]
    assert data["triggers"] == [51] + list(range(37, 51)) + [36]
    info, = data["assigned"]
    assert info["pad"] == 16 and info["play_mode"] == "up" and info["rows"] == 7
    assert info["pitches"] == [56, 61, 65, 68, 72, 75, 79]
    path = Path(first["path"])
    before = path.read_bytes()
    test = cli("apply", "-", "--dry-run", edit={"revision": token, "ops": [
        {**base, "action":"append"}, {**base, "action":"clear"},
        {**base, "action":"assign", "from":"draft", "index":0},
        {**base, "action":"swap", "with":4},
        {"op":"chord_pad", "action":"map", "triggers":list(range(80, 96))}]})
    assert test["chord_pads"]["assigned"] == [{**info, "pad":4, "trigger":83, "label":""}]
    for bad in [
        {**base, "action":"append", "pad":1}, {**set_pad, "pad":0}, {**set_pad, "trigger":128},
        {**set_pad, "trigger":1.5}, {**set_pad, "chord":{"degree":0}},
        {**set_pad, "label":"bad\nlabel"}, {**base, "action":"set"},
        {**base, "action":"assign", "from":"favorites", "index":0},
        {"op":"chord_pad", "action":"map", "triggers":[1]*16},
        {"op":"chord_pad", "action":"map", "triggers":list(range(120,136))}
    ]:
        cli("apply", "-", edit={"revision":token, "ops":[bad]}, reject=True)
    for pads in ([{"pad":1,"trigger":37}], [{"pad":1}]*2, [{"pad":1,"chord":{}}], [{"pad":2,"invalid":True}]):
        cli("apply", "-", edit={"revision":token, "song":{"harmony":{"pads":pads}}}, reject=True)
    assert before == path.read_bytes()
    t = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(key, label=None):
        t.send(key, .14)
        if label:
            t.expect(label, 7)

    def field(key, value):
        send(key)
        send(b"\x15")
        send(value)
        send(b"\r")

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send("y", "CHORD PADS")
        t.expect("Try this")
        send("*", "D♭maj9♯11/A♭")
        send(b"\x1b[19~")
        send(b"\r", "added")
        send("c")
        send(b"\x1b[C")
        send("V", "Paste chord pad")
        field("n", "My key")
        field("g", "79")
        send("t", "+ Keys")
        send(b"\x1b[20~", "LIVE")  # F9
        send(b"\x1bOR", "Mapped pads")  # F3
        send(b"\x1b", "CHORD PADS")
        send(b"\x1b[20~")
        send("k", "LEARN")
        send(b"\x1b", "MIDI learn cancelled")
        t.resize(132, 35)
        t.pump(.25)
        send(b"\t", "Draft")
        send(b"\x1b", "CHORDS")
        ref = cli("propose", "Pad name", "-", edit={"revision":token, "ops":[
            {**base, "action":"set", "label":"Agent key"}]})
        assert ref["submitted"] and before == path.read_bytes()
        send(b"\x10", "Pad name")
        send(b"\r", "Applied proposal")
        assert before == path.read_bytes()
        send(b"\x13", "saved Keys")
        send("y", "CHORD PADS")
        t.expect("Agent key")
        t.expect("My key")
        send("e", "CHORDS")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    result = cli("inspect")["chord_pads"]
    assert result["thru"] and result["triggers"][0] == 79
    assert result["assigned"] == [{**info,"pad":1,"trigger":79,"label":"My key"}, {**info,"label":"Agent key"}]
    harmony = cli("song")["harmony"]
    assert harmony["draft"][0] == harmony["pads"][0]["chord"]
    assert cli("validate")["valid"]
    print("Pad assignments, draft, learn cancellation, F3/F9 handoff and independent proposal merge passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        run(Path(sys.argv[1]).resolve(), Path(temp))
