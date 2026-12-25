"""Build sections from a single stacked test chord in both interfaces."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, ION_STUDIO_HOME=str(home), HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def call(action, *args, name="Scenes", edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args], env=env,
                           input=json.dumps(edit) if edit is not None else None,
                           capture_output=True, text=True, timeout=35)
        assert p.returncode == (2 if reject else 0), (p.args, edit, p.stderr[:480])
        return json.loads(p.stderr if reject else p.stdout)

    base = {"setup":"loft", "ops":[{"op":"chart","line":"| Dbmaj9(#11)/Ab |"},
            {"op":"parts","start":True,"parts":[{"track":1,"pick":"upper"},{"track":2,"pick":"low"}]}]}
    original = call("new", "-", edit=base)
    start = call("song")
    items = [{"label":"Entry","tracks":[1],"repeat":2}, {"label":"Full"}, {"label":"Close","tracks":[2]}]
    op = {"op":"scenes","order":0,"link":True,"ripple":True,"items":items}
    edit = {"revision":original["revision"],"ops":[op]}
    test = call("apply", "-", "--dry-run", edit=edit)
    assert test["rows"] == 64 and len(test["order"]) == 3 and not test["written"]
    at = call("brief", "--at", "56", "--edit", "-", edit=edit)
    assert at["window"]["from"] == 56 and at["target"]["pattern"] == "03"
    names = {"op":"scenes","order":0,"items":[{"label":"Alt","as":"edit"},{"tracks":[]}],"after":True}
    trial = call("apply","-","--dry-run", edit={**edit, "ops":[names,
                 {"op":"steps","pattern":"edit","track":1,"from":8,"line":"C3"}]})
    assert trial["rows"] == 48 and any(x["id"] == "edit" for x in trial["patterns"])
    for patch in ({"after":True,"occurrence":0}, {"link":1}, {"order":2}, {"order":3.5}, {"items":[]},
                  {"items":[{}]*33}, {"ripple":"yes"}, {"occurrence":1}, {"unknown":0}):
        call("apply","-",edit={**edit,"ops":[{**op,**patch}]},reject=True)
    for item in ({"tracks":[1,1]}, {"tracks":[0]}, {"tracks":[1.2]}, {"tracks":[2**32+1]},
                 {"tracks":[9]}, {"tracks":"12"}, {"as":"01"}, {"as":""}, {"repeat":0}, {"typo":1}):
        call("apply","-",edit={**edit,"ops":[{**op,"items":[item]}]},reject=True)
    assert call("song") == start
    call("new","-",name="Agent",edit={**base,"ops":base["ops"]+[op]})
    expected = call("song",name="Agent")
    assert [x["pattern"] for x in expected["order"]] == ["02","01","03"]
    assert [len(p["notes"]) for p in expected["patterns"]] == [7,6,1]
    print("One request from a chart through a split, section masks and an editable, linked arrangement", flush=True)

    t = Terminal([str(build / "ion"), "--project", "Scenes", "--screen", "arrange", "--silent", "--no-midi"],
                 env, 80, 24)

    def send(k, caption=None):
        t.send(k, .12)
        if caption:
            t.expect(caption, 6)

    try:
        t.expect("ARRANGE")
        send("f","SCENES")
        send(" ","Looping one scene")
        send(b"\x1b[B","Looping one scene")
        send("o","Looping all scenes")
        send(b"\x1b[19~")
        send("f","Contrast")
        send(b"\x1a","Scene edit undone")
        send(b"\x1b[H","Open")
        send("d","4 sections")
        send(b"\x1b[1;2B")
        send(b"\x1b[1;2A")
        send("x","3 sections")
        send(b"\x1b[H")
        send("2")
        send(b"\x1a","Scene edit undone")
        send("+","64 rows")
        send("a","Scene label")
        send(b"\x15")
        send("Entry")
        send(b"\r","Entry")
        send("b","After section")
        send("b","Expand pass")
        send("j","Linked")
        send(b"\r","Review sections")
        send(b"\x1b","SCENES")
        t.resize(117, 34)
        send(b"\r","Review sections")
        send("o","Looping all scenes")
        assert call("song") == start
        send(b"\r","Built 3 sections")
        send(b"\x13","saved Scenes")
        actual = call("song")
        assert actual == expected, (actual["order"],expected["order"])
        send(b"\x1a")
        send(b"\x13","saved Scenes")
        assert call("song") == start
        send("q")
        assert t.process.wait(timeout=6) == 0
    finally:
        t.close()
    print("Terminal scene previews, local undo, movement, renamed section, link reuse, exact CLI match and undo passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-scenes-") as d:
        run(Path(sys.argv[1]).resolve(), Path(d))
