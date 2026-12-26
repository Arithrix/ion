"""Black-box project exchange test. All files stay in a temporary Studio home."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


def main(root):
    env = dict(os.environ, ION_HOME=root)
    project = Path(root, "projects", "Bridge", "project.json")

    def run(*args, edit=None, code=0):
        command = [sys.argv[1], *args]
        result = subprocess.run(command, env=env, capture_output=True, text=True,
                                input=json.dumps(edit) if edit is not None else None, timeout=15)
        assert result.returncode == code, (command, result)
        return json.loads(result.stderr if code == 2 else result.stdout)

    assert run("list")["projects"] == []
    draft = {"tracks": [{"track": 1, "engine": "chip", "name": "Main"}],
             "song": {"bpm": 117, "swing": 0.1},
             "ops": [{"op": "pattern", "pattern": "01", "rows": 16}]}
    assert run("new", "Bridge", "-", "--dry-run", edit=draft)["written"] is False
    assert not project.exists()
    info = run("new", "Bridge", "-", edit=draft)
    assert info["written"] and info["rows"] == 16
    assert run("inspect", "Bridge")["revision"] == info["revision"]
    assert run("list")["projects"] == ["Bridge"]
    assert run("params", "Bridge", "track1.fader")["track1.fader"]["min"] == -96
    assert len(run("harmony")["qualities"]) > 50
    assert not Path(root, "data", "state.toml").exists()
    start = project.read_bytes()
    # Navigate a saved project in bounded pages. Lookup anchors use the
    # public one-based track and stable string ID, pointers use array indices.
    doc = json.loads(start)
    cursor, paged = 0, {}
    while cursor is not None:
        page = run("read", "Bridge", "--revision", info["revision"], "--keys", "--offset", str(cursor),
                   "--limit", "4")
        assert page["revision"] == info["revision"] and page["total"] == len(doc)
        assert page["path"] == "" and page["keys_only"]
        assert len(page["items"]) <= 4
        paged.update((item["key"], item) for item in page["items"])
        cursor = page["next"]
    assert sorted(paged) == sorted(doc) and paged["tracks"]["count"] == 8 and paged["tracks"]["expand"]
    assert paged["format"]["value"] == doc["format"]
    by_id = run("read", "Bridge", "--pattern", "01", "--path", "/rows")
    assert by_id["path"] == "/song/patterns/0/rows" and by_id["value"] == 16
    controls = run("read", "Bridge", "--track", "1", "--path", "/chip/params")
    assert controls["path"] == "/tracks/0/chip/params"
    assert controls["items"][0]["path"].startswith(controls["path"] + "/")
    values = run("read", "Bridge", "--path", "/song/track_names", "--offset", "1", "--limit", "2")
    assert [item["key"] for item in values["items"]] == [1, 2] and values["next"] == 3
    assert run("read", "Bridge", "--offset", "9999")["items"] == []
    for bad in (("--track", "0"), ("--pattern", "missing"), ("--pattern", "01", "--track", "1"),
                ("--path", "a/b"), ("--path", "/song/patterns/99"), ("--path", "/not~3valid"),
                ("--revision", "stale"), ("--keys", "--keys"), ("--limit", "0"), ("--limit", "2049")):
        assert "error" in run("read", "Bridge", *bad, code=2)
    assert project.read_bytes() == start
    # One repeated test key. A dry timeline query must expose the source
    # indices, gate ownership and effective controls without changing a file.
    proposal = {
        "revision": info["revision"],
        "song": {"bpm": 120, "swing": 0, "order": [
            {"pattern": "01", "repeat": 2, "label": "Pass", "transpose": 1, "bpm": 150}]},
        "params": {"track1.pan": -0.75},
        "ops": [{"op": "notes", "pattern": "01", "items": [
            {"track": 1, "row": 5, "note": -1},
            {"track": 1, "row": 0, "note": 60, "gate": 10},
            {"track": 1, "row": 3, "note": 60, "gate": 10},
            {"track": 1, "row": 8, "note": 60, "gate": 1, "ratchet": 4},
            {"track": 1, "row": 10, "note": 60, "chance": 0}]},
            {"op": "lane", "target": "track1.pan", "points": [
                {"row": 0, "value": -1}, {"row": 32, "value": 1}]},
            {"op": "lane", "target": "track1.pan", "pattern": "01", "points": [
                {"row": 2, "value": 0.75, "curve": "hold"}]},
            {"op": "lane", "target": "track2.solo", "points": [{"row": 2, "value": 1}]}]}

    def query(*args, code=0, data=proposal):
        return run("timeline", "Bridge", "--edit", "-", *args, edit=data, code=code)

    plan = query()
    assert plan["preview"] and not plan["written"] and plan["revision"] == info["revision"]
    assert plan["rows"] == 32 and plan["total"] == 16 and plan["next_offset"] is None
    assert plan["events"][0]["kind"] == "section" and plan["events"][0]["label"] == "Pass"
    assert plan["events"][0]["end_frame"] == 16 * 4800
    assert [e["kind"] for e in plan["events"][0:4]] == ["section", "note", "note", "cut"]
    assert plan["events"][1]["release"] == "retrigger" and plan["events"][1]["end_row"] == 3
    assert plan["events"][2]["release"] == "cut" and plan["events"][2]["end_row"] == 5
    assert [e["hit"] for e in plan["events"][4:8]] == list(range(4))
    assert [e["index"] for e in plan["events"][4:8]] == [3] * 4
    assert plan["events"][5]["duration_frames"] == 1200
    assert query("--kind", "cut", "--track", "2")["total"] == 0
    assert query("--kind", "section")["events"][1]["repeat"] == 1
    page = query("--limit", "3")
    assert page["next_offset"] == 3
    assert query("--limit", "3", "--offset", "3")["events"] == plan["events"][3:6]
    subset = query("--track", "1", "--from", "16.25", "--end", "19", "--kind", "note")
    assert subset["total"] == 1 and subset["events"][0]["carry_in"]
    assert subset["events"][0]["source_note"] == 60 and subset["events"][0]["note"] == 61
    at = query("--at", "19.5", "--track", "1", "--param", "master.fader", "--param", "track1.pan")
    assert at["position"]["local_row"] == 3.5 and at["position"]["repeat"] == 1
    assert at["position"]["order"] == 0 and at["notes"][0]["index"] == 1
    assert at["controls"]["master.fader"]["source"] == "base"
    pan = at["controls"]["track1.pan"]
    assert (pan["base"], pan["song"], pan["value"], pan["source"]) == (-0.75, 0.21875, 0.75, "pattern")
    assert at["tracks"][0]["keys"] == [61] and not at["tracks"][0]["in_mix"]
    assert query("--at", "1.5")["controls"]["track1.pan"]["source"] == "song"
    assert query("--at", "5")["notes"] == []
    for args in (("--track", "0"), ("--end", "0"), ("--at", "32"), ("--at", "nan"),
                 ("--kind", "wrong"), ("--offset", "-2"), ("--limit", "2049"),
                 ("--at", "0", "--from", "0"), ("--track", "1", "--track", "1"),
                 ("--at", "1", "--param", "unknown"), ("--revision", "stale")):
        assert query(*args, code=2)["error"]
    assert run("timeline", "Bridge")["total"] == 1 and project.read_bytes() == start
    # One isolated chord, inspected as ordinary source notes. Resolve its
    # symbol through the public chord command for a cross-interface check.
    shell = {"op": "cell", "pattern": "01", "row": 1, "track": 1}
    symbol = "Dbmaj9(#11)/Ab"
    choice = {**shell, "chord": {"symbol": symbol, "velocity": 81, "strum": 0.25}}
    captured = query("--at", "1.5", "--track", "1", data={"ops": [choice]})
    pitches = run("chord", symbol)["pitches"]
    assert captured["tracks"][0]["keys"] == sorted(pitches)
    assert len(captured["notes"]) == len(pitches) and captured["tracks"][0]["chord_matches"]
    assert all(e["velocity"] == 81 and e["cell"] == 1 for e in captured["notes"])
    high = captured["notes"][-1]
    selected = {"op": "note", "pattern": "01", "match": high["match"]}
    updated = {**selected, "action": "update", "changes": {"velocity": 38}}
    check = query("--at", "1.5", data={"ops": [choice, updated]})
    assert [e["velocity"] for e in check["notes"]] == [81] * (len(pitches) - 1) + [38]
    sliced = query("--at", "1.5", data={"ops": [choice, {**selected, "action": "remove"}]})
    assert sliced["tracks"][0]["keys"] == sorted(pitches)[:-1]
    copied = query("--at", "1.5", data={"ops": [choice, {**selected, "action": "copy", "changes": {"track": 2}}]})
    assert copied["tracks"][1]["keys"] == [high["source_note"]]
    plain = {**shell, "items": [{"note": 60}, {"note": 60, "delay": .25}]}
    replaced = query("--at", "1.5", data={"ops": [plain, {**choice, "replace": True}]})
    assert replaced["notes"] == captured["notes"]
    transposed = query("--at", "19.5", data={**proposal, "ops": proposal["ops"] + [
        {"op": "note", "pattern": "01", "match": at["notes"][0]["match"],
         "action": "update", "changes": {"velocity": 93}}]})
    assert transposed["notes"][0]["note"] == 61 and transposed["notes"][0]["velocity"] == 93
    specific = {"op": "note", "pattern": "01", "index": 1, "action": "update", "changes": {"chance": 0}}
    assert len(query("--kind", "note", data={"ops": [plain, specific]})["events"]) == 1
    for ops in ([plain, choice], [choice, {**updated, "changes": {}}], [choice, {**updated, "index": 0}],
                [choice, {**updated, "changes": {"note": 128}}], [plain, {**specific, "index": 3}],
                [plain, {"op": "note", "pattern": "01", "action": "remove",
                         "match": {"row": 1, "track": 1, "note": 60}}],
                [choice, {**selected, "action": "copy", "to_pattern": "missing"}],
                [{**choice, "items": []}], [{**shell, "items": [{"track": 7, "note": 60}]}]):
        assert query(code=2, data={"ops": ops})["error"]
    assert project.read_bytes() == start
    for bad in [{"ops": [{"op": "pattern", "pattern": "01", "rows": 0}]},
                {"tracks": [{"track": 1, "engine": "unknown"}]},
                {"params": {"track1.fader": 130}},
                {"params": {"track1.faderr": 0}},
                {"tracks": [{"track": 2, "engine": "plaits"}], "song": {"typo": 1}},
                {"ops": [{"op": "lane", "target": "track1.no", "points": [{"row": 0, "value": 1}]}]}]:
        assert "error" in run("apply", "Bridge", "-", edit=bad, code=2)
        assert project.read_bytes() == start
    change = {"revision": info["revision"], "inserts": [{"scope": "track1", "slot": 1, "type": "chorus"}],
              "params": {"track1.fader": -5},
              "ops": [{"op": "lane", "target": "master.fader", "points": [{"row": 0, "value": -6}]}]}
    checked = run("apply", "Bridge", "-", "--dry-run", edit=change)
    assert not checked["written"] and checked["revision"] == info["revision"]
    assert any(item.startswith("Song automation") for item in checked["changes"])
    assert any("mixer" in item for item in checked["changes"])
    edited = run("apply", "Bridge", "-", edit=change)
    assert checked["changes"] == edited["changes"]
    assert edited["revision"] != info["revision"]
    assert run("validate", "Bridge")["valid"]
    saved = run("show", "Bridge")
    assert saved["song"] == run("song", "Bridge")
    assert saved["tracks"][0]["mixer"]["fader"] == -5
    assert saved["tracks"][0]["inserts"][0]["type"] == "chorus"
    assert "revision" in run("apply", "Bridge", "-", edit=change, code=2)["error"]
    assert run("show", "Bridge") == saved
    assert run("new", "Bridge", code=2)
    assert run("new", "../bad", code=2)
    assert len(run("params", "Bridge")) > 100
    assert run("analyze", "Bridge", "--tail", "0")["frames"] == info["frames"]
    for bits in (16, 24, 32):
        dest = Path(root, f"empty {bits}.wav")
        extra = ["--stems", str(Path(root, "stems"))] if bits == 32 else []
        result = run("render", "Bridge", str(dest), "--bits", str(bits), "--tail", "0",
                     "--from", "0", "--end", "2", "--target", "-14", *extra)
        assert len(result["files"]) == (11 if bits == 32 else 1)
        assert result["sample_peak_dbfs"] is None
        data = dest.read_bytes()
        assert data[:4] == b"RIFF" and data[8:12] == b"WAVE"
        assert int.from_bytes(data[34:36], "little") == bits
        assert result["frames"] == round(48000 * 60 / 117 / 2)
        assert run("render", "Bridge", str(dest), code=2)
        assert dest.read_bytes() == data
    assert run("render", "Bridge", str(Path(root, "bad.wav")), "--tail", "-1", code=2)
    assert not list(Path(root).rglob("*.writing-*"))

    # Read a legacy project from an unrelated directory and collect the one
    # shared media file. A fork must survive moving that directory away.
    original = Path(root, "source project")
    original.mkdir()
    source = original / "input.wav"
    with wave.open(str(source), "wb") as audio:
        audio.setparams((2, 2, 48000, 1024, "NONE", "silence"))
        audio.writeframes(bytes(4096))
    legacy = original / "project.json"
    legacy.write_text(json.dumps({"format": 10, "tracks": [
        {"track": 1, "engine": "sampler", "sampler": {"sample": "input.wav"}}]}))
    before = legacy.read_bytes()
    assert not run("import", "Migrated", str(legacy), "--collect", "--dry-run")["written"]
    assert not Path(root, "projects", "Migrated").exists()
    assert run("import", "Migrated", str(legacy), "--collect")["copied"] == 1
    assert legacy.read_bytes() == before
    run("fork", "Migrated", "Independent")
    original.rename(original.with_name("moved"))
    Path(root, "projects", "Migrated").rename(Path(root, "moved project"))
    assert run("validate", "Independent")["valid"]
    assert run("show", "Independent")["tracks"][0]["sampler"]["sample"] == "samples/input.wav"
    assert run("collect", "Independent")["copied"] == 0
    assert run("collect", "Independent", "--revision", "old", code=2)["error"]
    single = {"op": "clip", "pattern": "01", "index": 0}
    clip_edit = {"ops": [
        {"op": "pattern", "pattern": "02", "rows": 64},
        {"op": "clips", "pattern": "01", "items": [
            {"file": "samples/input.wav", "track": 1, "row": 0, "length": 8, "mode": "loop", "span": 0.01}]},
        {**single, "action": "split", "row": 2.125},
        {**single, "action": "trim", "from": 1, "end": 2},
        {**single, "action": "copy", "index": 1, "to_pattern": "02", "row": 0, "track": 8},
        {**single, "action": "update", "index": 1, "changes": {"mode": "fit", "fade_in": 4.25}},
        {**single, "action": "reveal"},
        {**single, "action": "remove"}
    ]}
    assert run("apply", "Independent", "-", edit=clip_edit)["written"]
    grid, other = run("song", "Independent")["patterns"]
    assert len(grid["clips"]) == len(other["clips"]) == 1
    assert grid["clips"][0]["mode"] == "fit" and "carry_in" not in grid["clips"][0]
    assert other["clips"][0]["track"] == 8 and other["clips"][0]["carry_in"] == 2.125
    now = run("inspect", "Independent")["revision"]
    region = run("timeline", "Independent", "--at", "3.5", "--revision", now)
    assert region["clips"][0]["mode"] == "fit" and region["clips"][0]["index"] == 0
    assert region["clips"][0]["carry_in"] and region["clips"][0]["source_seconds"] > 0
    assert not region["preview"] and not region["written"]
    assert run("timeline", "Independent", "--kind", "clip", "--track", "1")["total"] == 1
    for bad in [{"action": "split", "row": 2.125}, {"action": "update", "changes": {"span": -1}},
                {"action": "trim", "from": 0, "end": 9}, {"action": "copy", "row": 9, "to_pattern": "none"}]:
        run("apply", "Independent", "-", edit={"ops": [{**single, **bad}]}, code=2)
    assert run("inspect", "Independent")["revision"] == now
    if run("capabilities")["stretch"]:
        job = ["stretch", "Independent", "--order", "0", "--clip", "0", "--source", "visible",
               "--rows", "4.25", "--pitch", "-1.5", "--quality", "fast", "--formants"]
        folder = Path(root, "projects", "Independent", "samples")
        initial = set(folder.iterdir())
        run(*job, "--revision", "stale", code=2)
        run(*job, "--pitch", "0", code=2)
        report = run(*job, "--revision", now, "--dry-run")
        assert not report["written"] and report["revision"] == now
        assert report["stretch"]["output_frames"] == 25500
        assert set(folder.iterdir()) == initial
        done = run(*job, "--revision", now)
        assert done["written"] and done["revision"] != now
        assert done["stretch"]["engine"] == 2
        new_file = folder.parent / done["stretch"]["file"]
        assert new_file.read_bytes()[:4] == b"RIFF"
        assert set(folder.iterdir()) == initial | {new_file}
        clip = run("song", "Independent")["patterns"][0]["clips"][0]
        assert clip["file"] == done["stretch"]["file"]
        assert clip["length"] == 4.25 and clip["pitch"] == 0
        assert clip["fade_in"] == 4.25
        run(*job, "--revision", now, code=2)
        assert run("validate", "Independent")["valid"]
    duplicate = subprocess.run([sys.argv[1], "apply", "Bridge", "-"], env=env, capture_output=True,
                               input='{"params":{},"params":{}}', text=True, timeout=10)
    assert duplicate.returncode == 2 and "duplicate" in duplicate.stderr
    assert run("identify", "60", "64", "67")["matches"][0]["quality"] == "major"
    assert "error" in run("identify", "256", code=2)
    # A single isolated shape can move from the read-only finder to an
    # editable slot and back through an exact-time query, without re-voicing.
    filters = ["--root", "C", "--chromatic", "--text", "maj13♯11", "--keep", "E,B",
               "--avoid", "F", "--top", "81", "--bass", "E", "--color", "rich"]
    choices = run("find-chords", *filters)
    assert choices["total"] == 1
    hit = choices["matches"][0]
    assert hit["pitches"][-1] == 81 and hit["pitches"][0] % 12 == 4
    assert run("find-chords", *filters, "--max-voices", "6")["total"] == 0
    assert not run("find-chords", *filters, "--offset", "1")["matches"]
    for bad in [("--top", "128"), ("--root", "H"), ("--color", "invalid"), ("--track", "3"),
                ("--slot", "0"), ("--keep", "E,"), ("--limit", "129"), ("--key", "C", "--key", "D")]:
        assert "error" in run("find-chords", *bad, code=2)
    chosen = run("new", "Finder", "-", edit={
        "tracks": [{"track": 1, "engine": "plaits"}], "params": {"track1.plaits.poly": 8},
        "ops": [{"op": "slot", "action": "insert", "chord": {**hit["chord"], "rows": 5, "velocity": 79}}],
        "write_draft": {"track": 1, "pattern": "01", "row": 2}})
    assert chosen["draft"][0]["pitches"] == hit["pitches"]
    check = Path(chosen["path"]).read_bytes()
    again = run("find-chords", "Finder", *filters, "--slot", "0", "--at", "3.5", "--track", "1",
                "--revision", chosen["revision"])
    assert again["input"] == hit["pitches"] and again["context"]["replace"]
    assert again["matches"][0]["pitches"] == hit["pitches"]
    assert again["matches"][0]["chord"]["velocity"] == 79 and again["matches"][0]["chord"]["rows"] == 5
    assert "error" in run("find-chords", "Finder", "--at", "0", code=2)
    assert "error" in run("find-chords", "Finder", "--revision", "old", code=2)
    assert "error" in run("find-chords", "Finder", "--slot", "1", code=2)
    assert Path(chosen["path"]).read_bytes() == check
    midi = Path(root, "exchange file.mid")
    current = run("inspect", "Bridge")
    report = run("midi-export", "Bridge", str(midi), "--revision", current["revision"])
    assert midi.read_bytes()[:4] == b"MThd" and report["midi"]["rows"] == 16
    raw = midi.read_bytes()
    run("midi-export", "Bridge", str(midi), code=2)
    assert raw == midi.read_bytes()
    pending = run("midi-import", "Clock", str(midi), "--dry-run")
    assert not pending["written"] and pending["midi"]["notes"] == 0
    assert not Path(root, "projects", "Clock").exists()
    imported = run("midi-import", "Clock", str(midi))
    assert abs(imported["bpm"] - current["bpm"]) < .001 and imported["rows"] == 16
    run("midi-import", "Clock", str(midi), code=2)
    run("midi-import", "Clock", str(midi), "--append", "--revision", "old", code=2)
    again = run("midi-import", "Clock", str(midi), "--append", "--revision", imported["revision"])
    assert again["rows"] == 32 and again["midi"]["first_order"] == 1
    run("midi-import", "BadMidi", str(project), code=2)
    assert not Path(root, "projects", "BadMidi").exists()
    axes = run("new", "Wheels", "-", edit={
        "song": {"note_chase": "all"},
        "ops": [{"op": "point", "target": "track2.midi.bend", "row": 0, "value": -1271, "curve": "hold"},
                {"op": "point", "target": "track2.midi.pressure", "row": 0, "value": 75},
                {"op": "point", "target": "track2.midi.wheel", "row": 0, "value": 102}]})
    assert axes["note_chase"] == "all"
    wheels = Path(root, "wheels.mid")
    written = run("midi-export", "Wheels", str(wheels), "--revision", axes["revision"])["midi"]
    assert (written["bend_events"], written["pressure_events"], written["cc_events"], written["controls"]) == (2, 2, 2, 6)
    skip = run("midi-import", "WheelRead", str(wheels), "--no-expression", "--dry-run")["midi"]
    assert skip["controls"] == 0
    assert run("midi-import", "WheelRead", str(wheels))["midi"]["controls"] == 6
    assert len(run("song", "WheelRead")["automation"]) == 3
    assert run("midi-export", "Wheels", str(Path(root, "no-wheel.mid")), "--no-expression")["midi"]["controls"] == 0



if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        main(temp)
