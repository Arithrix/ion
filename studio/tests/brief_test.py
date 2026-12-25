"""One targeted handoff page, safely isolating repeated patterns."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, ION_STUDIO_HOME=str(home), HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, name="Console", edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args], env=env,
                           input=json.dumps(edit) if edit is not None else None,
                           capture_output=True, text=True, timeout=40)
        assert p.returncode == (2 if reject else 0), (p.args, p.stderr[:400])
        return json.loads(p.stderr if reject else p.stdout)

    wave_path = home / "Test tone.wav"
    with wave.open(str(wave_path),"wb") as writer:
        writer.setparams((1,2,48000,0,"NONE",""))
        writer.writeframes(bytes(9600))
    clip = {"track":1,"row":7,"length":4,"file":str(wave_path)}
    cue = {"id":"handoff","title":"One pass only","detail":"Check the note length","status":"open",
           "track":1,"row":24,"end":37,"owner":"Studio","replies":[{"by":"Player","text":"Focus on the middle"}]}
    lane = {"target":"track1.pan","points":[{"row":0,"value":-1},{"row":12,"value":.5}]}
    setup = {"setup":"loft","song":{"patterns":[{"id":"01","rows":16,"automation":[lane],"clips":[clip]}],
               "order":[{"pattern":"01","repeat":3,"label":"Pass","transpose":1,"bpm":102}],
               "cues":[cue,{"id":"notes","title":"Project","status":"open"}],
               "clips":[{**clip,"row":23}],
               "automation":[{**lane,"target":"track2.pan"},{**lane,"target":"master.fader"}]},
             "ops":[{"op":"chart","line":"| Dbmaj9(#11)/Ab |"},
                    {"op":"steps","pattern":"01","track":1,"from":8,"line":"@0:v94"}]}
    source = cli("new","-",edit=setup)
    path = Path(source["path"])
    original = path.read_bytes()
    rev = source["revision"]
    plain = cli("brief")
    assert plain["open"] == 2 and len(plain["tasks"]) == 2 and plain["cue"] is None
    assert plain["project"] == "Console" and not plain["written"] and plain["revision"] == rev
    assert plain["window"]["from"] == 0 and plain["window"]["end"] == 16 and plain["window"]["next_at"] == 16
    assert plain["section"]["uses"] == 3 and len(plain["target"]["lines"]) == 8
    assert plain["tracks"][0]["notes"] == 7 and plain["tracks"][0]["factory_sound"] == "felt_tines"
    assert len(plain["tracks"][2]["pads"]) == 16
    assert plain["draft"]["line"] == "D♭maj9♯11/A♭:16" and plain["draft"]["slots"] == 1
    assert plain["lanes"]["total"] == 3
    view = cli("brief","--cue","handoff","--revision",rev)
    assert view["cue"] == cue
    assert not view["preview"] and view["section"]["order"] == 0 and view["section"]["occurrence"] == 1
    assert view["section"]["start"] == 16 and view["section"]["transpose"] == 1 and view["section"]["bpm"] == 102
    assert view["window"] == {"track":1,"from":24,"end":32,"local_from":8,"local_end":16,"next_at":32}
    assert view["clips"]["total"] == 2 and view["clips"]["items"][0]["name"] == wave_path.name
    assert [c["scope"] for c in view["clips"]["items"]] == ["pattern","song"]
    assert view["lanes"]["total"] == 2
    values = [i["lane_at_start"] for i in view["lanes"]["items"]]
    assert abs(values[0]) < 1e-6 and abs(.5-values[1]) < 1e-6, values
    target = view["target"]
    assert target["strategy"] == "isolate" and target["pattern"] != "01" and target["order"] == 1
    assert len(target["lines"]) == 1 and "v94" in target["lines"][0]["line"]
    assert target["prepare"] == [{"op":"order","action":"isolate","index":0,"occurrence":1}]
    assert target["pattern"] == target["lines"][0]["pattern"]
    direct = cli("brief","--cue","handoff","--at","24","--linked","--midi","--rows","2")
    assert direct["target"]["strategy"] == "linked" and direct["target"]["prepare"] == []
    assert direct["target"]["lines"][0]["line"].startswith("56") and direct["window"]["next_at"] == 26
    assert direct["target"]["lines"][0]["pattern"] == "01"
    for args in [("--cue","absent"),("--cue","handoff","--at","23"),("--cue","handoff","--at","37"),
                 ("--track","0"),("--track","9"),("--at","-1"),("--at","48"),("--at","2.5"),("--rows","0"),
                 ("--rows","65"),("--order","1"),("--linked","--linked"),("--revision","0"*16)]:
        cli("brief",*args,reject=True)
    edit = {"revision":rev,"ops":[*target["prepare"],{**target["lines"][0],"line":target["lines"][0]["line"].replace("v94","v78")},
                      {"op":"cue","action":"reply","id":"handoff","by":"Agent","text":"Isolated the pass"}]}
    preview = cli("brief","--cue","handoff","--edit","-",edit=edit)
    assert preview["preview"] and preview["section"]["uses"] == 1 and preview["target"]["strategy"] == "unique"
    assert preview["target"]["prepare"] == [] and "v78" in preview["target"]["lines"][0]["line"]
    last = cli("brief","--cue","handoff","--at","32","--edit","-",edit=edit)
    assert last["window"]["end"] == 37 and last["window"]["next_at"] is None
    assert last["section"]["order"] == 2 and last["section"]["pattern"] == "01"
    proposal = cli("propose","Pass","-",edit=edit)["proposal"]["id"]
    proposed = cli("brief","--cue","handoff","--proposal",proposal)
    assert proposed.pop("proposal_id") == proposal and proposed == preview
    assert path.read_bytes() == original
    print("Agent brief with one anchored cue, exact slots, instruments, clip and automation context passed",flush=True)

    plan = cli("apply","-",edit=edit)
    assert plan["written"] and plan["revision"] != rev
    cli("brief","--revision",rev,reject=True)
    result = cli("song")
    assert [section["pattern"] for section in result["order"]] == ["01",target["pattern"],"01"]
    assert [set(n["velocity"] for n in p["notes"]) for p in result["patterns"]] == [{94},{78}]
    assert result["patterns"][0]["automation"] == result["patterns"][1]["automation"]
    assert result["cues"][0]["replies"][-1]["by"] == "Agent"
    assert cli("brief","--cue","notes","--at","47")["window"]["next_at"] is None
    print("Repeated-pass protection, paging across patterns, preview, proposal and saving keep the other uses intact")

    blocked = {"song":{"patterns":[{"id":str(n).zfill(2),"rows":4} for n in range(1,257)],
                       "order":[{"pattern":"01","repeat":2}]}}
    cli("new","-",name="Full",edit=blocked)
    state = cli("brief","--at","4",name="Full")
    assert state["target"]["strategy"] == "blocked" and not state["target"]["lines"]
    assert state["target"]["pattern"] is None and "limit" in state["target"]["blocked"]
    allowed = cli("brief","--at","4","--linked",name="Full")
    assert allowed["target"]["strategy"] == "linked" and len(allowed["target"]["lines"]) == 8

    dense = {"setup":"loft","ops":[{"op":"steps","track":i,"pattern":"01",
             "line":"C3:v88:g1.4159:d0.005:p80:r2*64"} for i in range(1,9)]}
    cli("new","-",name="Dense",edit=dense)
    page = cli("brief","--rows","64",name="Dense")
    assert 0 < page["window"]["next_at"] < 64
    lines = []
    while True:
        lines.extend(page["target"]["lines"])
        if page["window"]["next_at"] is None:
            break
        page = cli("brief","--rows","64","--at",str(page["window"]["next_at"]),name="Dense")
    prev = cli("song",name="Dense")
    cli("apply","-",name="Dense",edit={"revision":page["revision"],"ops":lines})
    assert cli("song",name="Dense") == prev
    print("Dense text pages reconstruct the source and exhausted pattern capacity prevents silent linked edits")

    t = Terminal([str(build/"ion"),"--project","Console","--silent","--no-midi"],env,80,24)
    try:
        t.expect("TRACKER")
        t.send(b"\x0e")
        t.expect("CUES & NOTES")
        t.send("B")
        t.expect("AGENT HANDOFF")
        t.expect("./studio/run song --compact brief 'Console' --cue handoff")
        t.expect('ion_brief {"project":"Console","cue":"handoff"}')
        t.expect("nothing sent")
        t.send(b"\x1b")
        t.expect("CUES & NOTES")
        t.send("d")
        t.send("B")
        t.expect("Ctrl+S saves")
        t.send(b"\x13")
        t.expect("saved Console")
        t.expect("nothing sent")
        t.send(b"\x1b")
        t.send(b"\x1b")
        t.send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("brief","--cue","handoff")["cue"]["status"] == "done"
    print("Terminal handoff from a cue, save state and displayed CLI and MCP commands passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
