"""A player marks a specific repetition. An agent replies in a proposal."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    name = "Handoff"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    first = cli("new", "-", edit={"song":{"order":[{"pattern":"01","repeat":2}]}})
    assert first["cues"]["total"] == 0
    file = Path(first["path"])
    prior = file.read_bytes()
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
        send(b"\x0e", "CUES & NOTES")
        send("a", "Task at row 0")
        send("Check return")
        send(b"\r", "Task added")
        send("3","Cue updated")
        field("g", "72 88")
        field("o","Agent")
        field("y","Review gain")
        send("l", "Looping 72")
        send(b"\x1b[19~")  # F8
        assert prior == file.read_bytes()
        send(b"\x13", "saved Handoff")

        token = cli("inspect")["revision"]
        saved = file.read_bytes()
        result = cli("cues","--status","open","--owner","Agent","--track","3","--at","87","--query","review",
                     "--revision",token)
        assert result["total"] == 1
        cue = result["cues"][0]
        key = cue["id"]
        assert cue["row"] == 72 and cue["end"] == 88 and cue["track"] == 3
        assert cue["replies"] == [{"by":"Player","text":"Review gain"}]
        assert cue["position"] == {"order":0,"pattern":"01","repeat":1,"local_row":8,"beat":2,"bar":4,"step":0}
        assert cli("cues","--track","2")["total"] == 0
        assert cli("cues","--at","88")["total"] == 0
        assert cli("cues","--from","80","--end","100")["total"] == 1
        assert cli("timeline","--at","72.6","--track","3")["cues"][0]["id"] == key
        assert not cli("timeline","--at","88")["cues"]
        for bad in [("--at","0","--inbox"),("--track","0"),("--limit","0"),("--inbox","--from","1"),
                    ("--end","0"),("--offset","999"),("--status","later"),("--revision",first["revision"])]:
            cli("cues",*bad,reject=True)

        # An unrelated unsaved field of the same cue can merge with an agent reply.
        t.resize(116, 34)
        t.pump(.15)
        field("e","Check both speakers")
        send(b"\x1b","TRACKER")
        update = {"revision":token, "params":{"track3.fader":-3}, "ops":[
            {"op":"cue","action":"reply","id":key,"by":"Agent","text":"Reduced by 3 dB","status":"done"},
            {"op":"cue","action":"add","id":"general","title":"Check monitors","status":"open"}]}
        review = cli("propose","Return review","-",edit=update)["proposal"]["id"]
        planned = cli("cues","--proposal",review,"--limit","1")
        assert planned["next_offset"] == 1 and planned["preview"]
        assert planned["cues"][0]["status"] == "done"
        assert cli("cues","--proposal",review,"--inbox")["cues"][0]["id"] == "general"
        assert saved == file.read_bytes()
        send(b"\x10","Return review")
        send(b"\r","Applied proposal")
        assert saved == file.read_bytes()
        send(b"\x1a","undid")
        send(b"\x19","redid")
        send(b"\x13","saved Handoff")
        report = cli("cues","--id",key)
        entry = report["cues"][0]
        assert entry["status"]=="done" and entry["detail"]=="Check both speakers"
        assert [r["by"] for r in entry["replies"]] == ["Player","Agent"]
        assert cli("timeline","--at","72","--param","track3.fader")["controls"]["track3.fader"]["value"] == -3
        print("Saved task, agent reply in a proposal, local changes to the same cue, undo/redo and merge passed")

        send(b"\x0e", "CUES & NOTES")
        send("/")
        send("reduced")
        send(b"\r", "Reduced by 3 dB")
        send(b"\r", "TRACKER")
        t.expect("008/64")
        send(b"\x0e","CUES & NOTES")
        send("i","Inbox task")
        send("Another check")
        send(b"\r","Task added")
        send(b"\x13","saved Handoff")
        send(b"\x1b", "TRACKER")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()

    shrink = {"ops":[{"op":"order","index":0,"action":"update","entry":{"repeat":1},"ripple":True}]}
    inbox = cli("cues","--edit","-","--inbox",edit=shrink)
    assert inbox["total"] == 3 and all(c["position"] is None for c in inbox["cues"])
    assert next(c for c in inbox["cues"] if c["id"] == key)["replies"] == entry["replies"]
    assert cli("cues","--inbox")["total"] == 2
    print("Range playback, thread search, repeat-specific jump, inbox and ripple retention passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(sys.argv[1]).resolve(),Path(folder))
