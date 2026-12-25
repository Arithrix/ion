"""Listen before changing a take and give the same timing to a second project."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, name="Timing", edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    probes = [{"row": i, "track": t, "note": 60, "velocity": 88 + i * t, "gate": .5 * t,
               "delay": .025 * ((i * 3 + t) % 9)} for i in range(12) for t in (1, 2)]
    first = {"op": "notes", "pattern": "01", "items": probes}
    source = {"track": 2, "cycle": 4}
    groove = {"op": "groove", "pattern": "01", "track": 1, "source": source, "accent": 100, "length": 75}
    tracks = [{"track": 1, "engine": "plaits"}, {"track": 2, "engine": "chip"}]
    info = cli("new", "-", edit={"tracks": tracks, "ops": [first]})
    path = Path(info["path"])
    original = path.read_bytes()
    token = info["revision"]
    query = ["--pattern", "01", "--track", "2", "--cycle", "4", "--group", "15"]
    report = cli("groove", *query, "--revision", token)
    assert report["observations"] == [3] * 4 and not report["written"]
    assert report["source"]["cycle"] == 4
    assert report["steps"][0]["velocity"] == 96
    known = cli("new", "-", name="Played", edit={"ops": [first, groove]})
    assert known["written"]
    expected = cli("song", name="Played")
    frozen = {**groove, "steps": report["steps"]}
    frozen.pop("source")
    cli("new", "-", name="Fixed", edit={"ops": [first, frozen]})
    assert cli("song", name="Fixed") == expected
    staged = cli("groove", "--pattern", "01", "--track", "1", "--edit", "-", "--cycle", "4",
                 edit={"ops": [frozen]})
    assert staged["preview"] and staged["steps"][0]["velocity"] == report["steps"][0]["velocity"]
    for bad in [{"track": 0}, {"last_track": 0}, {"from": 64}, {"from": 8, "end": 8},
                {"divisions": 0}, {"steps": [None]}, {"source": {"cycle": 5}},
                {"group": 55}, {"source": {"track": 3}}, {"source": {"pattern": "X", "track": 1}},
                {"swing": True}, {"jitter": 51}, {"dynamics": 1.1}, {"pitches": [60, 60]}, {"other": "no"}]:
        cli("apply", "-", edit={"revision": token, "ops": [{**groove, **bad}]}, reject=True)
    for args in (["--group", "70"], ["--cycle", "0"], ["--revision", "0"*16], ["--order", "0"]):
        cli("groove", "--pattern", "01", "--track", "2", *args, reject=True)
    assert path.read_bytes() == original

    t = Terminal([str(build / "ion"), "--project", "Timing", "--silent", "--no-midi"], env, 80, 24)

    def send(k, caption=None):
        t.send(k, .14)
        if caption:
            t.expect(caption, 7)

    def number(k, value):
        send(k)
        send(b"\x15")
        send(str(value))
        send(b"\r", "TIMING & GROOVE")

    try:
        t.expect("TRACKER")
        send("k", "TIMING & GROOVE")
        send("7", "Learn timing")
        number("c", 4)
        number("a", 100)
        number("l", 75)
        send(" ", "Playing")
        send("o", "Original")
        send(b"\x1b[19~")
        assert path.read_bytes() == original
        send(b"\r", "Adjusted 12 notes")
        send(b"\x1a", "Groove")
        send(b"\x19", "Groove")
        send(b"\x13", "saved Timing")
        assert cli("song") == expected
        t.resize(128, 36)
        t.pump(.25)
        send("b")
        send(b"\x1b[C")
        send(b"\x1b[B")
        send("k", "T1–2")
        send("6", "Loose")
        send("r")
        send("x", "x C3")
        send(">")
        send(b"\x1a")
        send(b"\x19")
        send(b"\x1b", "Kept the original timing")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("song") == expected and cli("validate")["valid"]
    print("Tracker groove, template extraction, scoped preview, agent agreement and local undo passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
