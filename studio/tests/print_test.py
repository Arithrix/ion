"""Resampling through fresh renderers, a real console and reversible agent edits."""
import array
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def read(path):
    raw = path.read_bytes()
    assert raw[:4] == b"RIFF" and raw[8:12] == b"WAVE"
    assert struct.unpack_from("<HHI", raw, 20) == (3, 2, 48000)
    samples = array.array("f", raw[raw.index(b"data") + 8:])
    if sys.byteorder == "big":
        samples.byteswap()
    return samples


def run(build, home):
    env = dict(os.environ, HOME=str(home), ION_STUDIO_HOME=str(home), LANG="C.UTF-8", TERM="xterm-256color")

    def cli(action, *args, edit=None, reject=False, name="Print"):
        p = subprocess.run([str(build / "ion-song"), "--compact", action, name, *args],
                           input=json.dumps(edit) if edit is not None else None, text=True,
                           capture_output=True, timeout=40, env=env)
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    impulse = home / "ref.wav"
    with wave.open(str(impulse), "wb") as ref:
        ref.setparams((2, 2, 48000, 0, "NONE", ""))
        ref.writeframes(struct.pack("<hh", 8192, -1024) * 200 + bytes(23800 * 4))
    probe = {"track": 1, "row": 0, "note": 60, "velocity": 78, "gate": 4}
    clip = {"track": 1, "row": 0, "length": 4, "file": str(impulse), "fade_in": 0, "fade_out": 0}
    edit = {"tracks": [{"track": 1, "engine": "chip", "output": "group1"}],
            "ops": [{"op": "pattern", "pattern": "01", "rows": 4},
                    {"op": "notes", "pattern": "01", "items": [probe]}],
            "params": {"track1.fader": -6, "group1.fader": -3, "master.fader": -3}}
    result = cli("new", "-", edit=edit)
    project = Path(result["path"])
    folder = project.parent
    token = result["revision"]
    initial = project.read_bytes()
    printed = folder / "prints"

    def export(*args, where="track1", **kwargs):
        return cli("print", "--source", where, *args, **kwargs)

    dry = export("--revision", token, "--target", "clip", "--dry-run")
    assert dry["frames"] == 24000 and dry["to_track"] == 2 and not dry["written"]
    assert not dry["project_written"] and not printed.exists()
    assert not dry["preview"] and "file" not in dry
    for bad in [["--tail", "-1"], ["--tail", "60.001"], ["--tail", "NaN"], ["--from", "4"], ["--end", "5"],
                ["--end", "1", "--from", "1"], ["--tap", "bad"], ["--target", "bad"], ["--pad", "1"],
                ["--mute-source"], ["--target", "drum", "--layer"], ["--target", "file", "--to-track", "3"],
                ["--to-track", "1"], ["--target", "drum", "--to-track", "1"], ["--revision", "01"],
                ["--end", "2", "--end", "3"], ["--to-track", "0"], ["--bogus", "yes"]]:
        export(*bad, reject=True)
    for scope in ("group1", "master", "delay", "reverb"):
        export("--tap", "instrument", where=scope, reject=True)
        export("--mute-source", "--to-track", "3", where=scope, reject=True)
    cli("print", reject=True)
    export(where="track9", reject=True)
    export(where="track8", reject=True)
    muted = {"params": {"track1.mute": 1}}
    export("--edit", "-", edit=muted, reject=True)
    lane = {"op": "lane", "target": "track1.mute", "points": [{"row": 0, "value": 0}]}
    export("--edit", "-", "--mute-source", "--target", "clip", edit={"ops": [lane]}, reject=True)
    assert not printed.exists() and project.read_bytes() == initial
    printed.symlink_to(home, target_is_directory=True)
    export(reject=True)
    assert not list(home.glob("track*.wav"))
    printed.unlink()

    # The stems are before the group, the group before the master. Master
    # compensation and a non-block-aligned preroll must be sample-exact.
    stems, sources, mix = home / "stems", home / "sources", home / "mix.wav"
    cli("render", mix, "--tail", "0", "--bits", "32", "--sources", sources, "--stems", stems)
    for scope, reference in [("track1", sources / "track1.wav"), ("group1", stems / "group1.wav"), ("master", mix)]:
        first = export(where=scope)
        assert first["written"] and not first["project_written"] and first["revision"] == token
        assert first["tap"] == "post" and first["bits"] == 32 and first["rate"] == 48000
        assert "edit" not in first and first["file"].startswith("prints/")
        base = read(folder / first["file"])
        assert len(base) == 2 * first["frames"]
        assert base == read(reference), scope
        part = export("--from", "1", "--preroll", where=scope)
        assert part["frames"] == 18000
        assert read(folder / part["file"]) == base[12000:], scope
    more = export("--tail", ".025")
    assert more["frames"] == 25200 and more["file"].endswith("-2.wav")
    assert read(printed / "track1-post-0-4.wav") == read(sources / "track1.wav")
    tone = read(folder / export("--tap", "instrument")["file"])
    assert read(folder / export("--tap", "dry")["file"]) == tone
    assert read(folder / export("--tap", "dry", "--edit", "-", edit=muted)["file"]) == tone
    clips = {"ops": [{"op": "clips", "scope": "song", "items": [clip]}]}
    for tap in ["instrument", "dry"]:
        measured = export("--tap", tap, "--edit", "-", edit=clips)
        assert measured["preview"]
        with_clip = read(folder / measured["file"])
        if tap == "instrument":
            assert with_clip == tone
        else:
            assert abs(with_clip[20] - tone[20] - .25) < 1.e-6
            assert abs(with_clip[21] - tone[21] + .03125) < 1.e-6
    broken = {"ops": [{"op": "clips", "scope": "song", "items": [{**clip, "file": "gone.wav"}]}]}
    export("--edit", "-", edit=broken, reject=True)
    assert export("--edit", "-", "--tap", "instrument", "--dry-run", edit=broken)["frames"] == 24000
    faster = export("--edit", "-", "--target", "clip", edit={"song": {"bpm": 240}})
    assert faster["frames"] == 12000 and faster["edit"]["revision"] == token
    assert faster["edit"]["ops"][0]["items"][0]["length"] == 2
    assert project.read_bytes() == initial

    # A returned edit is ordinary, validate-able JSON. No save until apply.
    adds = export("--to-track", "1", "--layer")
    assert adds["edit"]["ops"][0]["items"][0]["track"] == 1
    for mode in ["drum", "sampler"]:
        opts = ["--pad", "13"] if mode == "drum" else []
        audio = export("--target", mode, *opts)
        assert audio["edit"]["tracks"][0]["samples"] == [{"pad": 13 if opts else 1, "file": audio["file"]}]
        cli("apply", "-", "--dry-run", edit={"revision": token, **audio["edit"]})
        assert project.read_bytes() == initial
        export("--target", mode, "--to-track", "2", *opts, "--edit", "-", edit=audio["edit"], reject=True)
    arranged = export("--target", "clip", "--mute-source", "--tail", ".25")
    assert arranged["frames"] == 36000
    packet = arranged["edit"]
    assert packet["params"]["track1.mute"] == 1
    placed = packet["ops"][0]["items"][0]
    assert placed["row"] == 0 and placed["length"] == 4 and placed["track"] == 2 and placed["file"] == arranged["file"]
    apply = cli("apply", "-", edit={"revision": token, **packet})
    assert apply["written"] and cli("song")["clips"][0] == placed
    cli("apply", "-", edit=packet, reject=True)
    # A preview can vacate a busy track, but the returned edit would be
    # applied to the saved arrangement, where the instrument still exists.
    switch = {"tracks": [{"track": 1, "engine": "none"}],
              "ops": [{"op": "erase", "pattern": "01", "track": 1, "from": 0, "end": 4}]}
    export("--target", "sampler", "--to-track", "1", "--edit", "-", edit=switch, where="track2", reject=True)
    assert export("--target", "sampler", "--to-track", "3", "--edit", "-", "--dry-run",
                  edit=switch, where="track2")["frames"] == 24000
    export("--revision", token, reject=True)
    assert cli("validate")["valid"]
    assert not any(p.name.startswith(".") for p in printed.iterdir())
    print("Post and input taps, aligned master, preroll, protected targets and revision-safe print edits passed", flush=True)

    # Drive the terminal with the same starting document. Check cancellation,
    # preview cache, automatic placement, undo, redo and handoff to ion-song.
    ui = cli("new", "-", name="Console", edit=edit)
    saved = Path(ui["path"])
    files = saved.parent / "prints"
    before = saved.read_bytes()
    t = Terminal([str(build / "ion"), "--project", "Console", "--silent", "--no-midi"], env, 80, 24)

    def send(key, caption=None):
        t.send(key, .16)
        if caption:
            t.expect(caption, 9)

    try:
        t.expect("TRACKER")
        send("P", "PRINT")
        send("1", "Instrument")
        send(" ", "Listening")
        send(b"\x1b[19~", "Ready")
        send(b"\x1b", "TRACKER")
        assert not files.exists() and saved.read_bytes() == before
        send("P", "PRINT")
        send("m", "whole")
        send(" ", "Listening")
        send(b"\r", "Printed")
        assert list(files.iterdir()) == [files / "track1-post-0-4.wav"]
        assert read(files / "track1-post-0-4.wav") == read(sources / "track1.wav")
        send(b"\x1a", "Print")
        send(b"\x13", "saved Console")
        assert cli("song", name="Console")["clips"] == []
        send(b"\x19", "Print")
        send(b"\x13", "saved Console")
        restored = cli("song", name="Console")["clips"]
        assert len(restored) == 1 and restored[0]["track"] == 2 and restored[0]["length"] == 4
        assert cli("timeline", "--at", "0", name="Console")["tracks"][0]["in_mix"] is False
        send("S", "TRACKER")
        send("P", "PRINT")
        send("d", "Drum pad")
        send(b"\x1b[B", "Pad")
        send(b"\x1b[C")
        send(b"\r", "Printed")
        send(b"\x13", "saved Console")
        send("q")
        assert t.process.wait(8) == 0
    finally:
        t.close()
    assert cli("validate", name="Console")["valid"]
    files = cli("media", name="Console")
    assert files["files"] == 2
    print("Terminal print preview, clip / pad placement and combined undo passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]).resolve(), Path(tmp))
