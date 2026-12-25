"""Check the same draft and audition choices from keys and the agent protocol."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")
    name = "Options"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=50, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    shape = {"symbol": "Dbmaj9(#11)/Ab", "rows": 6, "velocity": 94, "strum": .18}
    start = cli("new", "-", edit={"song": {"harmony": {"smooth": True, "draft": [shape]}},
                                  "tracks": [{"track": 1, "sound": "felt_tines"}]})
    token = start["revision"]
    path = Path(start["path"])
    original = path.read_bytes()
    top = start["draft"][0]["pitches"][-1]
    opts = ["--revision", token, "--color", "rich", "--chromatic", "--direction", "bright", "--loop"]
    proposed = cli("next-chords", *opts)
    assert not proposed["preview"] and not proposed["written"]
    assert proposed["previous"]["index"] == proposed["following"]["index"] == 0
    assert proposed["rows"] == 6 and proposed["smooth"]
    assert proposed["next_offset"] == len(proposed["choices"]) == 7
    assert cli("next-chords", *opts, "--limit", "14")["choices"][7:] == cli(
        "next-chords", *opts, "--offset", "7")["choices"]
    for i, choice in enumerate(proposed["choices"]):
        op = choice["operation"]
        assert op["action"] == "insert" and op["index"] == 1 and choice["need"] >= 5
        result = cli("apply", "-", "--dry-run", edit={"revision": token, "ops": [op]})
        assert result["draft"][1]["pitches"] == choice["pitches"] and choice["why"]
        assert result["draft"][0] == start["draft"][0]
    changed = cli("next-chords", *opts, "--keep-top", "--slot", "0")
    assert changed["choices"] and all(item["pitches"][-1] == top for item in changed["choices"])
    op = changed["choices"][0]["operation"]
    assert op["action"] == "update" and op["index"] == 0
    check = cli("apply", "-", "--dry-run", edit={"ops": [op]})
    assert check["draft"][0]["pitches"] == changed["choices"][0]["pitches"]
    staged = cli("next-chords", "--insert", "0", "--edit", "-", edit={"ops": [op]})
    assert staged["preview"] and staged["following"]["pitches"] == changed["choices"][0]["pitches"]
    assert staged["previous"] is None
    for bad in [["--revision", "0"*16], ["--direction", "sideways"], ["--slot", "1"], ["--track", "1"],
                ["--slot", "0", "--insert", "1"], ["--insert", "2"], ["--keep-top", "1"],
                ["--chromatic", "--chromatic"], ["--limit", "50"], ["--max-voices", "0"], ["--color", "x"]]:
        cli("next-chords", *bad, reject=True)
    assert path.read_bytes() == original
    selected = proposed["choices"][2]
    t = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(k, caption=None):
        t.send(k, .17)
        if caption:
            t.expect(caption, 7)

    try:
        t.expect("TRACKER")
        send("C", "CHORDS")
        send("w", "NEXT CHORD")
        send(b"\x1b[C")
        send(b"\x1b[C")
        send("k", "Outside")
        send("t")
        send("t")
        send("t", "Rich 5+")
        send("l")
        send("3")
        send(" ", "NEXT CHORD")
        send("z")
        send(".")
        send("n")
        send("o")
        send("O", "Original draft")
        send(b"\x1b[19~")
        assert path.read_bytes() == original
        send(b"\r", "in slot 2")
        send(b"\x1a", "undid Next chord")
        send(b"\x19", "redid Next chord")
        send(b"\x13", "saved Options")
        result = cli("inspect")
        assert len(result["draft"]) == 2
        assert result["draft"][1]["pitches"] == selected["pitches"]
        assert cli("song")["harmony"]["draft"][1] == selected["operation"]["chord"]
        t.resize(128, 36)
        t.pump(.3)
        send(b"\t", "Replace")
        send("<")
        send("0")
        send("k")
        send("u")
        send("d")
        send("0")
        send("]")
        send("a", "Append")
        send(b"\x1b", "CHORDS")
        send("w", "NEXT CHORD")
        send("e", "Edit this choice")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("inspect")["revision"] == result["revision"]
    assert cli("validate")["valid"]
    print("Shared chord suggestions, neighboring slots, protected preview, locked top and terminal choice passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
