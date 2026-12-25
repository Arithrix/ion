"""Chord sheet from the same blank session in the console and from an agent."""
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

    initial = {"setup": "loft"}
    blank = cli("new", "-", edit=initial)
    original = Path(blank["path"]).read_bytes()
    token = blank["revision"]
    empty = cli("chart")
    assert empty["slots"] == [] and empty["op"] is None and not empty["trial"]
    text = "Dbmaj9(#11)/Ab"
    sheet = cli("chart", "--line", text+" | ", "--revision", token)
    chord = sheet["slots"][0]
    assert sheet["trial"] and not sheet["preview"] and not sheet["written"]
    assert sheet["rows"] == sheet["bar_rows"] == 16 and chord["pitches"] == [56, 61, 65, 68, 72, 75, 79]
    assert sheet["line"] == "D♭maj9♯11/A♭:16" and sheet["added"] == 1
    edit = {"ops": [sheet["op"]]}
    same = cli("chart", "--edit", "-", edit=edit)
    assert same["preview"] and not same["trial"] and same["slots"] == [chord]
    assert same["op"] == {"op":"chart", "mode":"replace", "line":sheet["line"]}
    for mode in ("append", "replace", "insert", "slot"):
        opts = ("--at", "0") if mode in ("insert", "slot") else ()
        result = cli("chart", "--edit", "-", "--mode", mode, "--line", "@0:8", *opts, edit=edit)
        assert result["new_rows"] == 8 and result["removed"] == int(mode in ("slot", "replace"))
        assert result["slots"][result["first"]]["pitches"] == chord["pitches"]
        checked = cli("apply", "-", "--dry-run", edit={"revision":token,"ops":[sheet["op"],result["op"]]})
        assert len(checked["draft"]) == len(result["slots"])
    rich = cli("chart", "--line", "1", "--color", "13", "--rows", "7")
    assert rich["rows"] == 7 and len(rich["slots"][0]["pitches"]) == 7
    for options in [("--pattern","01"), ("--color","5","--line","1"), ("--line","@0"), ("--mode","append"),
                    ("--line","1","--mode","insert"), ("--at","0","--line","1"), ("--revision","a"*16),
                    ("--line","| 1:17 |"), ("--line","-"), ("--line","1*129")]:
        cli("chart", *options, reject=True)
    for errors in [{"mode":"unknown"}, {"rows":0}, {"at":1}, {"color":11.3}, {"line":""}, {"repeat":1},
                   {"line":"@0"}, {"mode":"slot"}, {"mode":"slot","at":0}, {"mode":"insert","at":-1}]:
        cli("apply", "-", edit={"revision":token, "ops":[{**sheet["op"], **errors}]}, reject=True)
    layout = cli("parts","--layout","split","--ripple","--edit","-",edit=edit)
    final = {**initial, "ops":[sheet["op"],layout["op"]]}
    cli("new","-",name="Agent",edit=final)
    expected = cli("song",name="Agent")
    assert len(expected["patterns"][-1]["notes"]) == 7
    assert Path(blank["path"]).read_bytes() == original
    print("Sheet reports, previews, placements, symbols, extensions, validation and parts passed",flush=True)

    t = Terminal([str(build / "ion"), "--project", "Console", "--silent", "--no-midi"], env, 113, 34)

    def send(k, caption=None):
        t.send(k, .15)
        if caption:
            t.expect(caption, 6)

    try:
        t.expect("TRACKER")
        send("C","CHORDS")
        send(":","CHORD SHEET")
        send(text,"7 voices")
        send(b"\r","16 rows")
        send(b"\x1b[18~", "Listening · One chord")
        send(b"\x1b[19~")
        send(b"\x1a","4 rows")
        send(b"\x19","16 rows")
        send(b"\t","Sheet · Tab")
        send(" ","Listening · Sheet")
        send("z","One chord")
        send("e","Listening · Added")
        send("b","b Song")
        send(" ","+ backing")
        send(b"\x1b[19~")
        send("Q","CHORD PARTS")
        send(b"\r","Wrote 7")
        send(b"\x13","saved Console")
        actual = cli("song")
        assert actual == expected, (actual["order"],expected["order"])
        send("C")
        send(";","CHORD SHEET")
        send(b"\x12",sheet["line"])
        send(b"\x15")
        send(b"\x0c","@0")
        send(":8","8 rows")
        send(b"\t")
        send("o","Listening · Original")
        send(b"\x1b[19~")
        send(b"\r","Replace 1 slot?")
        send(b"\x1b")
        send(b"\x1b","CHORDS")
        assert cli("song") == expected
        send(":")
        send(b"\x12")
        send(b"\x15")
        send("@0:8")
        send(b"\t")
        send(b"\r","Replace 1 slot?")
        send(b"\r","Kept 1 chord")
        send(b"\x13","saved Console")
        changed = cli("chart")
        assert changed["rows"] == 8 and changed["slots"][0]["pitches"] == chord["pitches"]
        assert cli("song")["patterns"] == expected["patterns"]
        send(b"\x1a","Chord sheet")
        send(b"\x13","saved Console")
        assert cli("song") == expected
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("validate")["valid"]
    print("Sheet text, listening modes, recall, references, confirmation, undo and terminal/agent parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
