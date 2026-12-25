"""Shape editing at fractional boundaries and a shared control lane."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, name="Draw", edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    base = {"op": "curve", "action": "draw", "pattern": "01", "target": "track1.pan", "wave": "ramp",
            "from": 0, "through": 16, "a": -.25, "b": .5}
    first = cli("new", "-", edit={"ops": [base]})
    token = first["revision"]
    path = Path(first["path"])
    before = path.read_bytes()
    shape = {**base, "from": 0, "through": 12.5, "wave": "swell", "cycles": 3, "split": .25,
             "a": -.75, "b": .625, "replace": True}
    other = cli("new", "-", name="Agent", edit={"ops": [base, shape]})
    assert other["written"]
    goal = cli("song", name="Agent")["patterns"][0]["automation"]
    points = goal[0]["points"]
    assert len(points) == 8 and points[0]["value"] == -.75 and points[1]["value"] == .625
    assert points[1]["curve"] == "smooth" and points[-1]["row"] == 16
    assert points[-2]["row"] == 12.5 and points[-2]["curve"] == "hold"
    for bad in [{"through": 65}, {"a": -1.1}, {"target": "none"}, {"wave": "other"}, {"replace": False},
                {"cycles": 0}, {"cycles": 1.2}, {"cycles": 129}, {"split": True}, {"split": 1},
                {"seed": 23}, {"wave": "ramp"}, {"knob": 1}, {"a": True}, {"replace": "yes"}]:
        cli("apply", "-", edit={"revision": token, "ops": [{**shape, **bad}]}, reject=True)
    assert before == path.read_bytes()
    t = Terminal([str(build / "ion"), "--project", "Draw", "--silent", "--no-midi"], env, 80, 24)

    def send(key, label=None):
        t.send(key, .14)
        if label:
            t.expect(label, 7)

    def field(key, value):
        send(key)
        send(b"\x15")
        send(value)
        send(b"\r", "DRAW AUTOMATION")

    try:
        t.expect("TRACKER")
        send("U", "AUTOMATION")
        send("d", "DRAW AUTOMATION")
        send("4")
        field("a", "-0.75")
        field("b", "0.625")
        field("t", "3")
        field("e", "12.5")
        field("d", "25")
        send(" ", "Playing")
        send("o", "Original")
        send(b"\x1b[19~")
        send("v")
        send(b"\r", "original points protected")
        send("r", "Replace enabled")
        assert path.read_bytes() == before
        send(b"\r", "Drew 7 points")
        send(b"\x1a", "Automation")
        send(b"\x19", "Automation")
        send(b"\x13", "saved Draw")
        assert cli("song")["patterns"][0]["automation"] == goal
        t.resize(132, 35)
        t.pump(.3)
        send("z")
        send(b"\x1b[B")
        send("d", "DRAW AUTOMATION")
        send("9", "Drift")
        field("n", "173")
        send(b"\x1a")
        send(b"\x19")
        send("o")
        send(b"\x1b", "Kept the original automation")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("song")["patterns"][0]["automation"] == goal
    current = cli("inspect")
    motion = {**base, "wave": "drift", "cycles": 16, "seed": 254, "target": "track5.eq.hp.freq",
              "from": .125, "a": 2000, "b": 30}
    del motion["pattern"]
    cli("apply", "-", edit={"revision": current["revision"], "ops": [motion]})
    lane, = cli("song")["automation"]
    assert lane["target"] == motion["target"] and lane["points"][0]["row"] == .125
    assert lane["points"][0]["value"] == lane["points"][-1]["value"]
    assert cli("validate")["valid"]
    print("Shape editor, fractional preview, cancellation, protection and shared timeline passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
