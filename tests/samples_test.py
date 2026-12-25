"""Exercise the indexed sample browser and an independent agent on a silent project."""
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def run(build, root):
    env = dict(os.environ, HOME=str(root), ION_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")

    def call(*args, edit=None, reject=False):
        p = subprocess.run([str(build / "ion-song"), "--compact", *args], env=env,
                           capture_output=True, text=True, timeout=30,
                           input=None if edit is None else json.dumps(edit))
        assert p.returncode == (2 if reject else 0), p
        return json.loads(p.stderr if reject else p.stdout)

    data = call("new", "Crate", "-", edit={"tracks": [{"track": 1, "engine": "chip"}]})
    path = Path(data["path"])
    files = root / "media"
    files.mkdir()

    def probe(file, frames, channels=1, rate=48000):
        with wave.open(str(file), "wb") as stream:
            stream.setparams((channels, 2, rate, 0, "NONE", ""))
            stream.writeframes(bytes(2 * channels * frames))
        return file

    one = probe(files / "Kick 2.wav", 4800)
    two = probe(files / "Kick 11.wav", 14400)
    voice = probe(files / "VOX F#m 96bpm.wav", 44100, 2, 44100)
    probe(files / ".hidden.wav", 4410)
    bad = files / "damaged.aif"
    bad.write_bytes(b"bad file")
    (files / "alias.wav").symlink_to(one)
    assert call("samples")["total"] == 0
    assert not (root / "data" / "samples.db").exists()
    t = Terminal([str(build / "ion"), "--silent", "--no-midi", "--project", "Crate"], env, 100, 28)
    try:
        def send(keys, text):
            t.send(keys)
            t.expect(text, 12)

        t.expect("TRACKER")
        send(b"\x02", "No indexed audio yet")
        send("i", "Scan path")
        t.send(str(files))
        send(b"\r", "Scan complete")
        t.expect("Kick 2.wav")
        t.expect("Files 1/3")
        send("?", "Sample index")
        send("?", "SAMPLES")
        send("*", "Added to favorites")
        send("t", "Tags")
        t.send("lead #Dry")
        send(b"\r", "Sample tags saved")
        hits = call("samples", "--starred", "--query", "#dry mono")
        assert hits["total"] == 1 and hits["items"][0]["file"] == str(one), hits
        first = call("samples", "--category", "kick", "--limit", "1")
        assert first["items"] == hits["items"] and first["next"] == 1
        rest = call("samples", "--category", "kick", "--offset", "1")
        assert rest["next"] is None and rest["items"][0]["file"] == str(two)
        meta = call("samples", "--query", "bpm:94..99 stereo len:1 key:F#min")["items"]
        assert len(meta) == 1 and meta[0]["file"] == str(voice) and meta[0]["rate"] == 44100
        assert call("samples", "--query", "bpm:94-99 stereo")["items"] == meta
        assert call("samples", "--query", "is:one-shot")["total"] == call("samples", "--query", "is:oneshot")["total"]
        nothing = call("samples", "--lines", "--query", "kick nosuchword")
        assert nothing["total"] == 0 and nothing["matches_without"]["nosuchword"] > 0, nothing
        assert call("samples", "--project", "Crate")["total"] == 0
        assert call("samples", "--status", "invalid")["items"][0]["file"] == str(bad)
        assert call("scan-samples", files)["unchanged"] == 4
        call("samples", "--query", "len:..nan", reject=True)
        call("tag-sample", one, "--tags", "cat:wrong", reject=True)
        assert call("inspect", "Crate")["revision"] == data["revision"]
        print("Folder scan, indexed favorites, tags, durations, sorting, file scope and paging passed")

        send("m", "1 marked")
        send("m", "2 marked")
        send(b"\r", "Choose an empty")
        send("3", "T3 Pads 01")
        send(b"\r", "Loaded 2 samples")
        send(b"\x1a", "undid")
        send(b"\x19", "redid")
        send(b"\x13", "saved Crate")
        desk = json.loads(path.read_text())
        drum = desk["tracks"][2]["drum"]["pads"]
        assert [Path(p["sample"]).name for p in drum[:2]] == [one.name, two.name], drum
        send(b"\x02", "Files 3/3")
        send("d", "T3 Pads 03")
        send("[", "T3 Pads 02")
        send(b"\r", "Replace T3")
        send(b"\x1b", "Kept existing")
        send("4", "T4 Clip")
        send("s", "T4 Sampler")
        send("/", "Find")
        t.send("stereo")
        send(b"\r", "Files 1/1")
        t.resize(60, 22)
        t.expect("VOX F#m")
        send(b"\r", "Loaded 1 sample")
        send(b"\x13", "saved Crate")
        assert call("inspect","Crate")["tracks"][3]["engine"] == "sampler"
        send("L", "Projects")
        send("b", "SAMPLES")
        send("x", "Files 1/3")
        send("1", "T1 Clip")
        send(b"\r", "Placed Kick 2.wav")
        send(b"\x13", "saved Crate")
        detail = call("song", "Crate")
        assert Path(detail["patterns"][0]["clips"][0]["file"]).name == one.name
        send("S", "TRACKER")
        t.send("q")
        assert t.process.wait(timeout=5) == 0
        print("Marked drum assignment, undo, redo, occupied guard, sampler and clip handoff passed")
    finally:
        t.close()

    one.unlink()
    assert call("samples", "--current")["total"] == 2
    assert call("scan-samples", files)["missing"] == 1
    assert call("samples", "--starred", "--status", "missing")["total"] == 1
    probe(one, 3000, channels=2)
    assert call("scan-samples", files)["updated"] == 1
    assert call("samples", "--query", "#dry stereo", "--starred")["total"] == 1
    print("Missing file detection, rescan after replacement and retained metadata passed")

    moved = root / "relocated"
    files.rename(moved)
    (moved / voice.name).rename(moved / "renamed.wav")
    alias = root / "same name"
    alias.mkdir()
    probe(alias / two.name, 13000)
    call("scan-samples", moved, alias)
    saved = path.read_bytes()
    stale = call("media", "Crate", "--missing", "--candidates")
    assert stale["unavailable"] == 3 and stale["references"] == 4
    shared = call("media", "Crate", "--file", str(one), "--candidates", "--limit", "1")
    assert shared["next"] == 1 and shared["asset"]["uses"] == 2
    assert shared["asset"]["candidates"][0]["same_bytes"]
    duplicate = call("media", "Crate", "--file", str(two), "--candidates")
    assert duplicate["asset"]["candidate_count"] == 2
    assert duplicate["asset"]["candidates"][0]["file"] == str(moved / two.name)
    values = [(one, one.name, 2), (two, two.name, 1), (voice, "renamed.wav", 1)]
    relink = [{"from": str(source), "file": str(moved / target), "uses": n} for source, target, n in values]
    edit = {"revision": stale["revision"], "relink": relink}
    preview = call("media", "Crate", "--edit", "-", edit=edit)
    assert preview["preview"] and preview["unavailable"] == 0
    call("media", "Crate", "--revision", "old", reject=True)
    call("apply", "Crate", "-", edit={"relink": [*relink[:-1], dict(relink[-1], uses=7)]}, reject=True)
    assert path.read_bytes() == saved
    t = Terminal([str(build / "ion"), "--silent", "--no-midi", "--project", "Crate"], env, 102, 29)
    try:
        t.expect("TRACKER")
        send(b"\x04", "DOCTOR")
        t.send("/clip_unavailable")
        send(b"\r", "Relink")
        send("b", "RELINK")
        t.expect("1/2  T3")
        send("]", "2/2  T1")
        send("a", "1 staged")
        send(b"\x1b[H", "Matches 1/2")
        send(b"\x1b[C", "Matches 2/2")
        send(b"\x1b[D", "Matches 1/2")
        send(b"\r", "2 staged")
        send(b"\x1b[F", "Matches 0/0")
        t.resize(68, 22)
        t.send("/renamed")
        send(b"\r", "Matches 1/1")
        send(b"\r", "3 staged")
        send("W", "Review  1 / 3")
        send(b"\x1b", "3 staged")
        send(b"\x1b", "3 staged")
        send(b"\x1b", "Discard staged")
        send(b"\x1b", "3 staged")
        send("w", "Review  1 / 3")
        send(b"\r", "Relinked 3 files")
        assert path.read_bytes() == saved
        send(b"\x1a", "undid")
        send(b"\x19", "redid")
        send(b"\x13", "saved Crate")
        t.send("q")
        assert t.process.wait(timeout=5) == 0
    finally:
        t.close()
    final = call("media", "Crate")
    assert final["items"] == preview["items"] and final["unavailable"] == 0
    call("apply", "Crate", "-", edit=edit, reject=True)
    print("Missing pad + clip, duplicate and renamed files repaired from Doctor in one reviewed edit")


def phrases(build, root):
    """A line of a vocal, found and placed without hearing it."""
    env = dict(os.environ, HOME=str(root), ION_HOME=str(root), ION_LIVE="0")

    def call(*args, edit=None):
        p = subprocess.run([str(build / "ion-song"), "--compact", *args], env=env, capture_output=True, text=True,
                           timeout=120, input=None if edit is None else json.dumps(edit))
        assert p.returncode == 0, p
        return json.loads(p.stdout) if p.stdout.startswith("{") else p.stdout

    root.mkdir()
    song = root / "120_Am_vox_line.wav"
    parts = [(0.5, 1.0, 440.0), (2.0, 0.5, 523.25), (3.0, 0.75, 659.26)]  # A, C, E in four seconds
    samples = [0.0] * (4 * 48000)
    for start, length, hz in parts:
        for i in range(int(length * 48000)):
            samples[int(start * 48000) + i] = 0.5 * math.sin(2 * math.pi * hz * i / 48000)
    with wave.open(str(song), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", ""))
        stream.writeframes(struct.pack(f"<{len(samples)}h", *(round(v * 32767) for v in samples)))
    found = call("phrases", str(song))
    assert found["bpm"] == 120 and found["key"] == "Am" and len(found["phrases"]) == 3, found
    for line, (start, length, _), note in zip(found["phrases"], parts, "ACE"):
        offset, seconds, beat, beats, _, tones = (x.strip() for x in line.split("|"))
        assert abs(float(offset) - start) < 0.04 and abs(float(seconds) - length) < 0.06, line
        assert abs(float(beat) - 2 * start) < 0.1 and tones.split()[0] == note, line

    # Placed by phrase it lasts as long as it should; by hand with the whole file's beats it drags, and that's said.
    piece = {"op": "loop", "pattern": "01", "track": 1, "file": str(song), "row": 8, "offset": 2.0, "seconds": 0.5}
    slow = {"file": str(song), "track": 2, "row": 0, "length": 8, "mode": "stretch", "beats": 8, "offset": 2.0}
    made = call("new", "Line", "-", edit={"song": {"bpm": 150}, "ops": [piece, {"op": "clips", "pattern": "01", "items": [slow]}]})
    clip = call("song", "Line")["patterns"][0]["clips"][0]
    assert clip["beats"] == 1 and clip["span"] == 0.5 and clip["length"] == 4 and clip["fade_out"] > 0, clip
    assert len([w for w in made["warnings"] if "0.50 times as fast" in w]) == 1, made
    speeds = [f for f in call("doctor", "Line")["findings"] if f["code"] == "clip_speed"]
    assert len(speeds) == 1 and speeds[0]["location"]["track"] == 2, speeds

    # The remade copies are kept, so the next command doesn't make them again.
    call("listen", "Line")
    kept = {p: p.read_bytes() for p in (root / "data" / "stretched").glob("*.copy")}
    if call("capabilities").get("stretch"):
        assert kept
    first = call("render", "Line", str(root / "a.wav")), (root / "a.wav").read_bytes()
    for p in kept:
        p.write_bytes(b"damaged")  # remade, not played
    call("render", "Line", str(root / "b.wav"))
    assert first[1] == (root / "b.wav").read_bytes()
    assert {p: p.read_bytes() for p in (root / "data" / "stretched").glob("*.copy")} == kept

    # Only what plays in the range counts there.
    quiet = call("listen", "Line", "--from", "32", "--end", "48")
    assert not any("makes no sound" in note for note in quiet["notes"]), quiet["notes"]
    mine = call("listen", "--help")
    assert mine.startswith("ion-song listen NAME") and "ion-song render" not in mine
    assert "hint" in call("samples", "--lines", "--query", "zither")
    print("Phrases found by silence and pitch, placed in time, slow clips pointed out, copies kept")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-samples-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
        phrases(Path(sys.argv[1]).resolve(), Path(folder) / "phrases")
