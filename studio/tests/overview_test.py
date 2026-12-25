"""Follow a shared overview from an agent preview into real keyboard edits."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    name = "View"

    def cli(action, *args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args], env=env,
                           capture_output=True, text=True, timeout=45,
                           input=None if edit is None else json.dumps(edit))
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    file = root / "probe.wav"
    with wave.open(str(file), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", ""))
        probe = bytearray(96000)
        for at in (0, 6234, 47000):
            struct.pack_into("<h", probe, 2 * at, 12288)
        stream.writeframes(probe)
    clip = {"track": 2, "file": str(file), "row": 0, "length": 6, "mode": "loop", "fade_in": 0, "fade_out": 0}
    s = {"swing": .1, "patterns": [{"id": "01", "rows": 8, "clips": [{**clip, "row": 2, "length": 2}]}],
         "order": [{"pattern": "01"}, {"pattern": "01", "bpm": 60}],
         "clips": [clip, {**clip, "row": 4, "length": 7}]}
    created = cli("new", "-", edit={"song": s})
    token = created["revision"]
    path = Path(created["path"])
    before = path.read_bytes()
    overview = cli("timeline", "--overview", "256", "--track", "2", "--revision", token)
    assert overview["row_edges"] == list(range(17))
    assert overview["frame_edges"][-1] == 144000
    assert overview["section_starts"] == [1] + [0] * 7 + [1] + [0] * 7
    assert overview["tracks"][0]["clips"] == "ss++ssssss+p....", overview
    for extra in (["--limit", "7"], ["--at", "3"], ["--from", ".1"], ["--kind", "clip"]):
        cli("timeline", "--overview", "16", *extra, reject=True)
    for cols in ("-1", "0", "257", "1.5"):
        cli("timeline", "--overview", cols, reject=True)
    op = {"op": "clip", "action": "crossfade", "scope": "song", "index": 0, "with": 1}
    planned = cli("timeline", "--at", "5", "--edit", "-", edit={"ops": [op]})
    assert planned["preview"]
    for extra in ({"with": 0}, {"with": 2}, {"curve": "magic"}, {"pattern": "01"}):
        cli("apply", "-", edit={"revision": token, "ops": [{**op, **extra}]}, reject=True)
    assert before == path.read_bytes()

    term = Terminal([str(build / "ion"), "--project", name, "--silent", "--no-midi"], env, 80, 24)

    def send(key, label=None):
        term.send(key, .12)
        if label:
            term.expect(label, 6)

    try:
        term.expect("TRACKER")
        send("A", "ARRANGE")
        send("H", "SONG VIEW")
        send("2", "Song #1")
        send("b")
        send(b"\x1b[C", "2 layers")
        send("h", "Equal-power crossfade")
        send("z")
        send(b"\x1b[C", "MARK 4…8")
        send("Q", "Task for this track")
        send("Inspect seam")
        send(b"\r")
        send("G")
        send(b"\x1b[19~")
        send("P", "Range from arrangement")
        send(b"\x1b")
        send("A")
        send("H", "SONG VIEW")
        term.resize(132, 39)
        term.pump(.3)
        send("2")
        send(b"\x1b[H")
        send("e", "Place song clip")
        send("3")
        send(b"\x1b[C")
        send("d", "Clip copied")
        send("+", "×2")
        send("0", "×1")
        send("D", "SONG AUDIO")
        assert before == path.read_bytes()
        send(b"\x13", "saved View")
        send("q")
        assert term.process.wait(6) == 0
    finally:
        term.close()
    data = cli("song")
    l, r, copy = data["clips"]
    assert l["fade_out_curve"] == r["fade_in_curve"] == "power"
    assert abs(l["fade_out"] - (12000-1)/48) < .001
    assert l["fade_out"] == r["fade_in"]
    assert copy["track"] == 3 and copy["row"] == 4
    marker, = data["cues"]
    assert (marker["row"], marker["end"], marker["track"], marker["status"]) == (4, 9, 2, "open")
    narrowed = cli("timeline", "--from", "4", "--end", "9", "--overview", "5")
    assert narrowed["open_tasks"] == [1, 0, 0, 0, 0]
    assert narrowed["tracks"][2]["clips"] == "sssss"
    cli("timeline", "--overview", "8", "--revision", token, reject=True)
    print("Shared arrangement overview, ranges, markers, crossfade and audio copy passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        run(Path(sys.argv[1]).resolve(), Path(temp))
