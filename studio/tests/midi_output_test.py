"""Exercise the terminal and agent on a hardware-only MIDI route, with all ports closed."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    app, song = str(build / "ion"), str(build / "ion-song")
    name = "Hardware"

    def cli(command, *args, edit=None, reject=False):
        proc = subprocess.run([song, "--compact", command, name, *args], capture_output=True, env=env,
                              text=True, input=None if edit is None else json.dumps(edit), timeout=20)
        assert proc.returncode == (2 if reject else 0), proc
        return json.loads(proc.stderr if reject else proc.stdout)

    for options in (["--midi-out", "--no-midi"], ["--sync", "--no-midi-in"]):
        p = subprocess.run([app, *options], env=env, capture_output=True, timeout=5)
        assert p.returncode == 2 and b"midi" in p.stderr.lower()
    created = cli("new", "-", edit={"song":{"midi_out":{"track7":{"channel":12}}}})
    path = Path(created["path"])
    start = path.read_bytes()
    token = created["revision"]
    t = Terminal([app, "--project", name, "--silent", "--no-midi"], env, 108, 30)

    def send(key, expect):
        t.send(key)
        t.expect(expect, 10)

    try:
        t.expect("TRACKER")
        send(b"\x0f", "MIDI OUT")
        send("d", "MIDI disabled")
        send("e", "MIDI disabled")
        send("n", "Number")
        send("12\r", "different output channel")
        send("n6\r", "MIDI 6")
        send(b"\t", "Outgoing pitch")
        send(b"n-12\r", "-12")
        send(b"\t", "Program change")
        send(b"\r128\r", "128")
        send(b"\t\r", "Thru forwards")
        send("a", "Hear on")
        send("cc", "Clock Run")
        send("}]", "11 ms")
        send("o", "Controls")
        send(b"n64\r", "CC 2")
        send(b"n74\r", "CC 74")
        send(b"\t", "u Lane")
        send(b"n96\r", "96")
        t.resize(60, 22)
        t.expect("track1.midi.out1")
        send(b"\x1a", "undid")
        send(b"\x19", "redid")
        assert path.read_bytes() == start
        send(b"\x13", "saved Hardware")
        data = cli("inspect")
        target = data["midi_out"]
        assert target["clock"] == "transport" and target["delay_ms"] == 11 and target["audition"]
        assert target["track1"] == {"channel":6, "program":128, "thru":True,
                                    "expression":True, "transpose":-12, "cc":[74]+[0]*7}, target
        assert target["track7"]["channel"] == 12
        assert data["tracks"][0]["engine"] == "none"
        assert data["revision"] != token
        send("u", "AUTOMATION")
        t.expect("MIDI Output 1")
        t.resize(112, 32)
        send("C", "CHORDS")
        send("1", "External")
        send(b"\x13", "saved Hardware")
        check = cli("inspect")
        assert check["tracks"][0]["engine"] == "none"
        # Isolated note for timing and transposition, with no device enabled.
        edit = {"revision":check["revision"],"ops":[
            {"op":"point","target":"track1.midi.out1","row":1,"value":106},
            {"op":"cell","track":1,"pattern":"01","row":0,"items":[{"note":60,"gate":2}]}]}
        probe = cli("timeline", "--track", "1", "--at", "0", "--edit", "-", edit=edit)
        out = probe["tracks"][0]["midi_out"]
        assert out["keys"] == [48] and out["cc"] == [{"slot":1,"cc":74,"value":96}], out
        result = cli("apply", "-", edit=edit)
        at = cli("timeline","--track","1","--at","1","--revision",result["revision"])
        assert at["tracks"][0]["midi_out"]["cc"][0]["value"] == 106
        report = cli("doctor", "--code", "external_instrument")
        assert report["total"] == 1
        assert cli("doctor", "--code", "no_instrument")["total"] == 0
        send(b"\x12", "Reloaded Hardware")
        send(b"\x0f", "MIDI OUT")
        send("o", "CC 74")
        send(b"\x0f", "CHORDS")
        t.send("q")
        assert t.process.wait(timeout=8) == 0
        print("Offline route editor, channel guard, CC lane, chord audition, agent timing and readback passed")
    finally:
        t.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-midi-out-") as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
