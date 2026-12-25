"""Voice splitting from the same saved harmony in the console and from an agent."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, ION_STUDIO_HOME=str(home), HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, name="Console", edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args], env=env,
                           input=json.dumps(edit) if edit is not None else None,
                           capture_output=True, text=True, timeout=40)
        assert p.returncode == (2 if reject else 0), (p.args, edit, p.stderr[:400])
        return json.loads(p.stderr if reject else p.stdout)

    shape = {"symbol": "Dbmaj9(#11)/Ab", "rows": 12, "strum": -.25}
    initial = {"song": {"harmony": {"draft": [shape]}}, "setup": "loft"}
    blank = cli("new", "-", edit=initial)
    base = cli("song")
    file = Path(blank["path"])
    token = blank["revision"]
    original = file.read_bytes()
    for layout, size in [("single", 1), ("split", 2), ("trio", 3), ("layers", 2),
                         ("roll", 3), ("weave", 3), ("divide", 2)]:
        info = cli("parts", "--layout", layout, "--first", "0", "--end", "1", "--revision", token)
        assert info["layout"] == layout and info["inserted"] == 1
        assert info["revision"] == token and not info["preview"] and not info["warnings"]
        assert len(info["parts"]) == size and all(p["track"] != 3 for p in info["parts"])
        trial = {"revision": token, "ops": [info["op"]]}
        outcome = cli("apply", "-", "--dry-run", edit=trial)
        assert outcome["patterns"][-1]["notes"] == info["notes"]
        assert not outcome["written"] and outcome["draft"] == blank["draft"]
    first_loop = {}
    for layout in ("single","split"):
        start = cli("parts","--start","--layout",layout)
        assert start["start"] and start["op"]["start"] and start["order"] == 0 and start["row"] == 0
        assert start["inserted"] == 0 and start["pattern"] == "01" and start["notes"] == 7
        cli("new","-",name=layout,edit={**initial,"ops":[start["op"]]})
        first_loop[layout] = cli("song",name=layout)
        assert len(first_loop[layout]["order"]) == 1 and first_loop[layout]["patterns"][0]["rows"] == 12
        cli("parts","--start",name=layout,reject=True)
    for args in [("--row","0"),("--order","0"),("--replace",)]:
        cli("parts","--start",*args,reject=True)
    for bad in [{"order":0},{"row":0},{"replace":False},{"start":False},{"after_order":0}]:
        cli("apply","-",edit={"revision":token,"ops":[{**start["op"],**bad}]},reject=True)
    report = cli("parts", "--layout", "trio", "--row", "0", "--ripple")
    assert report["parts"][1]["min_note"] == 44 and report["parts"][0]["peak_keys"] == 5
    op = report["op"]
    assert op["order"] == 0 and op["ripple"] and op["row"] == 0
    other = cli("new", "-", name="Agent", edit={**initial, "ops": [op]})
    assert other["draft"] == blank["draft"]
    checked = cli("parts", "--row", "0", "--replace", "--edit", "-", edit={"ops": [op]})
    assert checked["preview"] and checked["replaced"] == 6
    expected = cli("song", name="Agent")
    assert len(expected["patterns"][0]["notes"]) == 7
    row = {"track": 1, "pick": "all"}
    for bad in [{"pick": "none"}, {"track": 0}, {"pick": "voices"}, {"voices": [1]},
                {"pick": "voices", "voices": [1, 2, 2]}, {"pick": "voices", "voices": [2, 1]},
                {"pick": "voices", "voices": [14]}, {"play": "unknown"}, {"step": 2},
                {"play": "stack", "step": 3}, {"step": 0, "play": "up"}, {"accent": 127},
                {"octave": -4}, {"octave": False}, {"new": True}]:
        cli("apply", "-", edit={"revision": token, "ops": [{**op, "parts": [{**row, **bad}]}]}, reject=True)
    for bad in [{"after_order": 0}, {"end": 0}, {"first": 1}, {"order": 9}, {"row": 64}, {"replace": 1},
                {"parts": [row, row]}, {"parts": []}, {"ripple": 1}, {"parts": [{"track": 1, "pick": "off"}]}]:
        cli("apply", "-", edit={"revision": token, "ops": [{**op, **bad}]}, reject=True)
    for options in [("--replace",), ("--layout", "unknown"), ("--pattern", "01"), ("--revision", "0"*16),
                    ("--track", "9"), ("--end", "2"), ("--row", "512")]:
        cli("parts", *options, reject=True)
    assert file.read_bytes() == original
    print("Seven part layouts, split note counts, preview overlays, validation and fresh sections passed", flush=True)

    t = Terminal([str(build / "ion"), "--project", "Console", "--silent", "--no-midi"], env, 113, 34)

    def send(k, caption=None):
        t.send(k, .15)
        if caption:
            t.expect(caption, 6)

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send("!", "First loop · 12 rows")
        send(b"\x13","saved Console")
        assert cli("song") == first_loop["single"]
        send("C")
        send("!","First loop needs")
        send("S")
        send(b"\x1a","First loop")
        send("C")
        send("Q")
        send("!", "First loop · 12r")
        send(b"\r", "Wrote 7")
        send(b"\x13","saved Console")
        assert cli("song") == first_loop["split"]
        send(b"\x1a","Chord parts")
        send(b"\x13","saved Console")
        assert cli("song") == base
        original=file.read_bytes()
        send("C", "CHORDS")
        send("Q", "CHORD PARTS")
        send(" ", "· Parts")
        send("s", "· Solo")
        send("o", "· Original")
        send("z", "· Slot")
        send("b", "· Backing")
        send(b"\x1b[19~")
        send("v", "Voice numbers")
        send("0")
        send("13")
        send(b"\r", "1,3")
        send(b"\x1a", "Upper")
        send(b"\x19", "1,3")
        send("3", "Inner")
        send("i", "Row 000")
        assert file.read_bytes() == original
        send(b"\r", "Wrote 7 notes")
        send(b"\x13", "saved Console")
        assert cli("song") == expected
        send("C")
        send("Q")
        send("i", "Destination has notes")
        send("X", "X Replace")
        send(b"\r", "Replace 6 notes")
        send(b"\x1b")
        send(b"\x1b", "CHORDS")
        send("S")
        send(b"\x1a", "Chord parts")
        send(b"\x13", "saved Console")
        assert cli("song") == base
        send("C")
        send("Q")
        send("5", "arpeggio")
        send(b"\r", "Wrote")
        send(b"\x13", "saved Console")
        rolled = cli("song")
        assert len(rolled["patterns"]) == 2 and len(rolled["order"]) == 2
        assert len(rolled["patterns"][1]["notes"]) == 19 and rolled["harmony"] == base["harmony"]
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("validate")["valid"]
    print("Parts, solo, original, slot and backing playback, voice picks, undo and terminal/agent parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
