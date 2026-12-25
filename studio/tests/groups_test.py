"""Exercise the public render contract with a low DC reference."""
import array
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


def read(path):
    raw = path.read_bytes()
    assert raw[0:4] == b"RIFF" and raw[8:12] == b"WAVE"
    assert struct.unpack_from("<HHI", raw, 20) == (3, 2, 48000)
    if sys.byteorder == "little":
        assert struct.unpack_from("<I", raw, 4) == (len(raw) - 8,)
        assert struct.unpack_from("<I", raw, 16) == (18,)
        assert struct.unpack_from("<H4sII4sI", raw, 36) == (0, b"fact", 4, 24000, b"data", 24000 * 8)
    data = raw.index(b"data") + 8
    samples = array.array('f', raw[data:])
    if sys.byteorder == "big":
        samples.byteswap()
    assert len(samples) == 2 * 24000
    return samples


def verify(exe, root):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root))

    def call(action, *args, edit=None, error=False):
        result = subprocess.run([str(exe), "--compact", action, "Routing", *args], env=env,
                                input=json.dumps(edit) if edit is not None else None,
                                text=True, capture_output=True, timeout=25)
        assert result.returncode == (2 if error else 0), result
        return json.loads(result.stderr if error else result.stdout)

    source = root / "test.wav"
    with wave.open(str(source), "wb") as ref:
        ref.setparams((2, 2, 48000, 0, "NONE", ""))
        ref.writeframes(struct.pack("<hh", 1024, -512) * 24000)
    clip = {"track": 1, "row": 0, "length": 4, "file": str(source), "fade_in": 0, "fade_out": 0}
    init = {"ops": [{"op": "pattern", "pattern": "01", "rows": 4},
                    {"op": "clips", "pattern": "01", "items": [clip]}],
            "song": {"group_names": ["Pair", "Second", "Third", "Fourth"]}}
    project = call("new", "-", edit=init)
    version = project["revision"]
    initial = Path(project["path"]).read_bytes()
    args = ["--bits", "32", "--tail", "0", "--revision", version]
    base = root / "base.wav"
    info = call("render", base, *args, "--stems", root / "direct")
    assert len(info["levels"]) == 10 and len(info["files"]) == 11
    assert read(base) == read(root / "direct/track1.wav")
    assert abs(read(base)[400] - 1 / 32) < 1.e-6

    mix, stems, sources = root / "grouped.wav", root / "bus", root / "members"
    edit = {"tracks": [{"track": 1, "output": "group1"}], "params": {"group1.fader": -6}}
    solo = {"tracks": edit["tracks"], "params": {"group1.solo": 1}}
    state = call("timeline", "--at", "0", "--edit", "-", edit=solo)
    assert state["tracks"][0]["output"] == "group1" and state["groups"][0]["in_mix"]
    assert state["tracks"][0]["in_mix"] and not state["tracks"][1]["in_mix"]
    assert not state["groups"][1]["in_mix"]
    solo["params"]["track2.solo"] = 1
    solo["ops"] = [{"op": "lane", "target": "group1.mute",
                    "points": [{"row": 1, "value": 1}, {"row": 3, "value": 0}]}]
    for row in range(4):
        state = call("timeline", "--at", str(row), "--edit", "-", edit=solo)
        assert state["tracks"][0]["before_group"] and state["tracks"][1]["in_mix"]
        assert state["tracks"][0]["in_mix"] == state["groups"][0]["in_mix"] == (row in (0, 3))
    report = call("doctor", "--edit", "-", "--limit", "1", edit={
        "tracks": edit["tracks"], "params": {"group1.mute": 1}})
    assert report["next"] == 1 and report["counts"]["info"] == 2
    assert not report["written"] and report["revision"] == version
    details = call("doctor", "--edit", "-", "--code", "group_muted", "--track", "1", edit={
        "tracks": edit["tracks"], "params": {"group1.mute": 1}})
    assert details["findings"][0]["location"]["scope"] == "group1" and details["next"] is None
    assert details["tracks"][0]["clips"] == 1
    for invalid in [("--limit", "1025"), ("--track", "0"), ("--pattern", "XX"),
                    ("--level", "unknown"), ("--code", "a", "--code", "b")]:
        assert call("doctor", *invalid, error=True)["error"]
    info = call("render", mix, *args, "--edit", "-", "--stems", stems, "--sources", sources,
                "--spectrum", "group1", edit=edit)
    assert len(info["files"]) == 23 and len(info["levels"]) == 14
    assert info["levels"][10]["name"] == "Pair"
    assert info["spectrum"]["scope"] == "group1" and info["spectrum"]["frames"] == 24000
    assert abs(info["spectrum"]["total"]["rms_dbfs"] - info["levels"][10]["rms_dbfs"]) < .001
    assert abs(info["levels"][0]["rms_dbfs"] - info["levels"][10]["rms_dbfs"] - 6.) < .001
    assert read(mix) == read(stems / "group1.wav")
    assert read(sources / "track1.wav") == read(base)
    assert not any(read(stems / "track1.wav"))
    assert all(not any(read(sources / f"track{t}.wav")) for t in range(2, 9))
    assert abs(read(mix)[400] - 10 ** (-.3) / 32) < 1.e-6
    silent = call("analyze", "--tail", "0", "--edit", "-", edit={
        "tracks": edit["tracks"], "params": {"group1.mute": 1, "track1.send.b": 0, "track1.send.pre": 1}})
    assert silent["sample_peak_dbfs"] is None and silent["levels"][0]["sample_peak_dbfs"] is not None

    # No static routes here. Enable the fourth group only inside a clip.
    # Crossfades must split a track between two files without a doubled sample.
    for where in ["global", "local"]:
        path = root / (where + ".wav")
        folder = root / where
        automation = {"op": "lane", "target": "track1.output",
                      "points": [{"row": row, "value": value, "curve": "hold"}
                                 for row, value in [(0, 0), (1, 4), (2, 1), (3, 0)]]}
        if where == "local":
            automation["pattern"] = "01"
        info = call("render", path, *args, "--edit", "-", "--stems", folder, edit={"ops": [automation]})
        assert len(info["files"]) == 15
        a, b, c = [read(folder / (k + ".wav")) for k in ("track1", "group4", "group1")]
        samples = read(path)
        assert max(abs(x - y - z - w) for x, y, z, w in zip(samples, a, b, c)) < 1.e-7
        assert max(abs(x - y) for x, y in zip(samples, read(base))) < 1.e-7
        assert (a[400], b[400], c[400]) == (1 / 32, 0, 0)
        assert (a[16000], b[16000], c[16000]) == (0, 1 / 32, 0)
        assert (a[30000], b[30000], c[30000]) == (0, 0, 1 / 32)
        assert (a[44000], b[44000], c[44000]) == (1 / 32, 0, 0)
        assert sum(0 < x < 1 / 32 for x in a) == 2 * 63
        assert sum(0 < x < 1 / 32 for x in b) == 2 * 63
        assert sum(0 < x < 1 / 32 for x in c) == 2 * 63

    # Publish colliding paths only after all streams are finished. The
    # original reference file and any earlier exports must stay intact.
    bad = root / "duplicate"
    fail = root / "duplicate.wav"
    assert call("render", fail, *args, "--stems", bad, "--sources", bad, error=True)["error"]
    assert not fail.exists() and not list(bad.iterdir())
    single = root / "sources-only"
    info = call("render", root / "cap.wav", *args, "--sources", single, "--peak", "-24", "--edit", "-",
                edit={"params": {"master.trim": 12}})
    assert len(info["files"]) == 9 and info["gain_db"] < 0
    assert read(single / "track1.wav") == read(base)
    assert call("analyze", "--sources", single, error=True)["error"]
    assert call("render", fail, *args, "--sources", single, error=True)["error"]
    assert not fail.exists() and not list(root.rglob("*.writing-*"))
    assert Path(project["path"]).read_bytes() == initial
    print("Group routing, static and automated float stems, source files, spectrum and rollback passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ion-bus-") as directory:
        verify(Path(sys.argv[1]).resolve(), Path(directory))
