"""Black-box MCP protocol, project handoff and access tests. No network or devices."""
from __future__ import annotations

import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import wave

VERSION = "2025-11-25"


class Client:
    def __init__(self, argv, workspace, *options):
        self.argv, self.workspace = argv, workspace
        self.next_id = 1
        self.buffer = bytearray()
        self.proc = subprocess.Popen([*argv, "--workspace", workspace, *options],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                     env={**os.environ, "HOME": str(workspace), "ION_HOME": str(workspace)})
        self.version = None

    def send(self, message):
        payload = message if isinstance(message, bytes) else json.dumps(message).encode()
        self.proc.stdin.write(payload + b"\n")
        self.proc.stdin.flush()

    def get(self, timeout=45):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buffer:
            assert self.proc.poll() is None, (self.proc.returncode, self.proc.stderr.read())
            if time.monotonic() >= deadline:
                raise AssertionError(f"No reply to request {self.next_id - 1}")
            if select.select([self.proc.stdout], [], [], .2)[0]:
                self.buffer.extend(os.read(self.proc.stdout.fileno(), 65536))
        line, _, self.buffer = self.buffer.partition(b"\n")
        msg = json.loads(line)
        assert msg["jsonrpc"] == "2.0" and "id" in msg and ("result" in msg) != ("error" in msg), msg
        return msg

    def post(self, method, params=None, notify=False):
        packet = {"jsonrpc": "2.0", "method": method, "params": params or {}}
        if not notify:
            packet["id"] = self.next_id
            self.next_id += 1
        self.send(packet)
        return packet.get("id")

    def request(self, method, params=None, code=None):
        sent = self.post(method, params)
        result = self.get()
        assert sent == result["id"], result
        if code is not None:
            assert result["error"]["code"] == code, result
            return result["error"]
        assert "result" in result, result
        return result["result"]

    def initialize(self, version=VERSION):
        info = self.request("initialize", {"protocolVersion": version, "capabilities": {},
                            "clientInfo": {"name": "studio-tests", "version": "1.0"}})
        self.version = info["protocolVersion"]
        assert "tools" in info["capabilities"] and "resources" in info["capabilities"]
        self.post("notifications/initialized", notify=True)
        tools = self.request("tools/list")["tools"]
        assert all(t["inputSchema"]["type"] == "object" for t in tools)
        assert len(set(t["name"] for t in tools)) == len(tools)
        return {t["name"]: t for t in tools}

    def call(self, name, /, *, error=False, **args):
        result = self.request("tools/call", {"name": "ion_" + name, "arguments": args})
        assert result["isError"] == error, (name, result)
        data = json.loads(result["content"][0]["text"])
        assert "structuredContent" not in result  # the same thing twice
        self.pictures = [c for c in result["content"][1:] if c["type"] == "image"]
        if error:
            assert isinstance(data["error"], str) and data["error"]
        return data

    def __enter__(self):
        return self

    def __exit__(self, kind, *_):
        self.proc.stdin.close()
        try:
            status = self.proc.wait(timeout=6)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            raise
        if kind is None:
            assert status == 0, (status, self.proc.stderr.read())
            assert not self.buffer and not self.proc.stdout.read(), "Unexpected messages"
            stderr = self.proc.stderr.read().decode()
            assert "Traceback" not in stderr and "ERROR: AddressSanitizer" not in stderr, stderr


def exercise(argv, root):
    project = "Agent Desk"
    media = root / "permitted media"
    media.mkdir()
    audio = media / "calibration.wav"
    with wave.open(str(audio), "wb") as stream:
        stream.setparams((2, 2, 48000, 0, "NONE", ""))
        stream.writeframes(bytes(4800))
    unrelated = root / "other.wav"
    unrelated.write_bytes(audio.read_bytes())
    (media / "alias.wav").symlink_to(unrelated)
    song = os.environ.get("ION_SONG", str(Path(__file__).resolve().parents[1] / "build" / "ion-song"))
    def sample_command(*command):
        result = subprocess.run([song, *command], capture_output=True, text=True, check=True,
                                env={**os.environ, "ION_HOME":str(root)}, timeout=30)
        return json.loads(result.stdout)
    assert sample_command("scan-samples", media, unrelated)["added"] == 2
    sample_command("tag-sample", audio, "--star", "yes", "--tags", "Dry, bpm:123 key:Abm")

    with Client(argv, root, "--media-root", media) as c:
        c.send(b"{")
        assert c.get()["error"]["code"] == -32700
        c.send(b'{"jsonrpc":"2.0","method":"ping","id":7,"id":8}')
        assert c.get()["error"]["code"] == -32700
        c.send(b'{"jsonrpc":"2.0","method":"ping","params":{"value":1e999},"id":9}')
        assert c.get()["error"]["code"] == -32700
        c.send(b"x" * (8 * 1024 * 1024 + 5))
        assert c.get()["error"]["code"] == -32600
        c.send([])
        assert c.get()["error"]["code"] == -32600
        assert c.request("ping") == {}
        c.request("tools/list", code=-32002)
        tools = c.initialize()
        assert c.version == VERSION and len(tools) >= 15
        assert tools["ion_inspect"]["annotations"]["readOnlyHint"]
        assert tools["ion_apply"]["annotations"]["destructiveHint"]
        assert tools["ion_restore"]["annotations"]["destructiveHint"]
        assert tools["ion_history"]["annotations"]["readOnlyHint"]
        assert not tools["ion_checkpoint"]["annotations"]["readOnlyHint"]
        assert not tools["ion_propose"]["annotations"]["destructiveHint"]
        c.request("tools/call", {"name": "shell"}, -32602)
        c.request("initialize", {}, -32600)
        c.request("render", code=-32601)
        resources = c.request("resources/list")["resources"]
        assert "ion://guide/agents" in {r["uri"] for r in resources}
        resource = c.request("resources/read", {"uri": "ion://guide/agents"})["contents"][0]
        assert resource["mimeType"] == "text/markdown" and "ion-song" in resource["text"]
        c.request("resources/read", {"uri": "file:///not-a-resource"}, -32002)
        assert c.request("resources/templates/list")["resourceTemplates"] == []
        print("Handshake, framing, protocol errors and embedded guides passed")
        about = c.call("workspace")
        assert about["projects"] == [] and about["mode"] == "edit"
        assert about["capabilities"]["tracks"]["max"] == 256
        assert not about["personal_sounds"]
        assert tools["ion_setups"]["annotations"]["readOnlyHint"]
        setups = c.call("setups")["setups"]
        assert len(setups) == 6
        parts = c.call("setups", id="loft")["setups"][0]["parts"]
        assert parts[2]["kit"] == "room" and parts[0]["voices"] == 16
        setup = c.call("check", project="Starter", revision="new", edit=setups[0]["edit"])
        assert not setup["written"] and setup["tracks"][0]["engine"] == "fm"
        setup = c.call("check", project="Starter", revision="new",
                       edit={"setup":{"id":"prism", "tracks":[1,3], "variants":{"3":"pulse"}}})
        assert setup["tracks"][1]["engine"] == "none" and setup["tracks"][2]["pads"][0]["drum"] == "sub.kick"
        c.call("check", project="Starter", revision="new", edit={"setup":1}, error=True)
        c.call("setups", id="fake", error=True)
        assert tools["ion_kits"]["annotations"]["readOnlyHint"]
        assert len(c.call("kits")["kits"]) == 6
        pads = c.call("kits", id="room")["kits"][0]["pads"]
        assert len(pads) == 16 and pads[10]["drum"] == "room.open"
        c.call("kits", id="unknown", error=True)
        sounds = c.call("sounds", family="Keys", min_voices=12, engine="fm", limit=2)
        assert len(sounds["items"]) == 2 and sounds["next"] == 2
        assert all(row["engine"] == "fm" and row["voices"] >= 12 for row in sounds["items"])
        patch = c.call("sounds", id="felt_tines")
        assert patch["params"]["poly"] == 16 and patch["fm_algorithm"] == 5
        c.call("sounds", id="user:Personal", error=True)
        index = c.call("schema", index=True)
        assert "cell" in index["operations"] and "edit" in index["definitions"]
        play = c.call("schema", operation="play_chords")
        assert {"chordPlay", "playStep"} <= play["definitions"].keys()
        assert "bounce" in play["definitions"]["chordPlay"]["properties"]["mode"]["enum"]
        spec = c.call("schema", operation="cell")
        assert "chord" in spec["definitions"]
        variants = spec["oneOf"]
        assert len(variants) == 2
        assert all(v["properties"]["op"]["const"] == "cell" for v in variants)
        assert {tuple(sorted(v["required"])) for v in variants} == {
            tuple(sorted(("op", "pattern", "row", "track", choice))) for choice in ("items", "chord")}
        for kind in ("edit", "song", "project"):
            schema = c.call("schema", kind=kind)
            assert schema["$ref"] == "#/definitions/" + kind
        assert "tracks" in c.call("schema", kind="project", index=True)["fields"]
        assert c.call("schema", field="tracks")["type"] == "array"
        forms = c.call("schema", definition="chord")["anyOf"]
        assert all(f["type"] == "object" for f in forms)
        assert any("symbol" in f["properties"] for f in forms)
        c.call("schema", definition="missing", error=True)
        c.call("schema", operation="unknown", error=True)
        c.call("schema", operation="pattern", index=True, error=True)
        preview = {"song": {"bpm": 111}, "tracks": [{"track": 1, "engine": "plaits", "name": "Controller"}],
                   "ops": [{"op": "pattern", "pattern": "01", "rows": 8}]}
        checked = c.call("check", project=project, revision="new", edit=preview)
        assert not checked["written"] and checked["revision"] == "new"
        assert not (root / "projects" / project).exists()
        created = c.call("new", project=project, edit=preview)
        file = Path(created["path"])
        assert created["written"] and file.parent.name == project and file.exists()
        before = file.read_bytes()
        c.call("new", project=project, error=True)
        assert c.call("workspace")["projects"] == [project]
        info = c.call("inspect", project=project)
        assert c.call("takes", project=project, revision=info["revision"])["sets"] == []
        c.call("takes", project=project, file="../missing.wav", error=True)
        assert info["rows"] == 8 and info["tracks"][0]["name"] == "Controller"
        token = info["revision"]
        assign = {"tracks": [{"track": 7, "sound": "felt_tines"}]}
        applied = c.call("check", project=project, revision=token, edit=assign)
        assert applied["tracks"][6]["factory_sound"] == "felt_tines"
        assign["tracks"][0]["sound"] = "user:Personal"
        c.call("check", project=project, revision=token, edit=assign, error=True)
        assert tools["ion_doctor"]["annotations"]["readOnlyHint"]
        assert info["midi_out"]["track1"]["channel"] == 0
        routed = {"song":{"midi_out":{"track3":{"channel":5,"cc":[74]}}},
                  "params":{"track3.midi.out1":90}}
        output = c.call("timeline", project=project, revision=token, at=0, track=3, edit=routed)
        assert output["tracks"][0]["midi_out"]["cc"] == [{"slot":1,"cc":74,"value":90}]
        assert c.call("parameters",project=project,prefix="track1.midi.out")["total"] == 8
        scan = c.call("doctor", project=project, revision=token)
        assert not scan["preview"] and scan["findings"][0]["code"] == "no_events"
        assert scan["counts"]["error"] == 0 and scan["revision"] == token
        scan = c.call("doctor", project=project, revision=token, track=2, level="warning", pattern="01",
                      code="no_instrument", edit={"ops": [{"op": "cell", "row": 0, "pattern": "01",
                                                           "track": 2, "items": [{"note": 60}]}]})
        assert scan["preview"] and scan["total"] == 1 and scan["tracks"][1]["attacks"] == 1
        assert scan["findings"][0]["location"]["row"] == 0
        assert file.read_bytes() == before
        c.call("doctor", project=project, revision="f" * 16, error=True)
        c.call("doctor", project=project, limit=0, error=True)
        pool = {"ops": [{"op": "pattern", "pattern": "alt", "rows": 4},
                        {"op": "place_pattern", "action": "layers", "pattern": "alt", "index": 0,
                         "as": "candidate", "tracks": [2], "fit": True}]}
        preview_pattern = dict(project=project, pattern="alt", revision=token, edit=pool)
        at = c.call("timeline", at=1, **preview_pattern)
        assert at["isolated_pattern"] == "alt" and at["position"]["section_end"] == 4
        assert c.call("analyze", tail=0, **preview_pattern)["isolated_pattern"] == "alt"
        assert tools["ion_read_chords"]["annotations"]["readOnlyHint"]
        assert tools["ion_cues"]["annotations"]["readOnlyHint"]
        task = {"ops": [{"op":"cue","id":"pass","action":"add","title":"Check the return",
                         "row":1, "end":4, "track":3, "status":"open", "owner":"Player"},
                        {"op":"cue","id":"pass","action":"reply","by":"Agent","text":"Ready"}]}
        notes = c.call("cues", project=project, revision=token, at=2, owner="Player", query="ready", edit=task)
        assert notes["preview"] and notes["cues"][0]["replies"][0]["by"] == "Agent"
        assert c.call("cues", project=project, track=1, edit=task)["total"] == 0
        assert c.call("cues", project=project)["total"] == 0
        c.call("cues", project=project, revision="f"*16, error=True)
        stack = {"ops": [{"op": "cell", "pattern": "01", "track": 3, "row": 1,
                          "chord": {"symbol": "Dbmaj9(#11)/Ab", "rows": 3}}]}
        percussion = {"tracks": [{"track": 7, "kit": "glass", "samples": [{"pad": 1, "drum": "sub.kick"}]}],
                      "ops": [{"op": "steps", "pattern": "01", "track": 7, "line": "x", "hit": 36}]}
        preview = dict(project=project, revision=token, edit=percussion)
        drum = c.call("check", **preview)
        assert not drum["written"] and drum["tracks"][6]["pads"][0]["drum"] == "sub.kick"
        assert c.call("analyze", end=4, tail=0, **preview)["sample_peak_dbfs"] is not None
        assert tools["ion_groove"]["annotations"]["readOnlyHint"]
        assert tools["ion_steps"]["annotations"]["readOnlyHint"]
        lines = c.call("steps", project=project, revision=token, pattern="01", track=3, edit=stack, end=6)
        assert lines["preview"] and len(lines["ops"]) == 1 and "+" in lines["ops"][0]["line"]
        replay = c.call("steps", project=project, revision=token, order=0, track=3,
                        edit={"ops": lines["ops"]}, end=6)
        assert replay["ops"] == lines["ops"] and not replay["written"]
        key = c.call("steps", project=project, revision=token, order=0, track=3, pitch=60, end=6, midi=True)
        assert key["ops"][0]["mode"] == "hit" and key["ops"][0]["hit"] == 60
        c.call("steps", project=project, pitch=60, pattern="01", error=True)
        c.call("steps", project=project, pattern="01", order=0, error=True)
        c.call("steps", project=project, pattern="01", revision="0"*16, error=True)
        assert tools["ion_brief"]["annotations"]["readOnlyHint"]
        episode = {"song":{"order":[{"pattern":"01","repeat":3}]},
                   "ops":[{"op":"cue","action":"add","id":"take","title":"One repeat","row":1,"track":2}]}
        spot = c.call("brief", project=project, revision=token, edit=episode, cue="take", rows=5)
        assert spot["cue"]["row"] == 1 and not spot["written"]
        assert spot["target"]["strategy"] == "isolate" and spot["window"]["track"] == 2
        links = c.call("brief", project=project, revision=token, edit=episode, linked=True, at=1, midi=True)
        assert links["target"]["strategy"] == "linked"
        c.call("brief", project=project, revision=token, cue="unknown", error=True)
        c.call("brief", project=project, revision=token, rows=65, error=True)
        c.call("brief", project=project, revision="a"*16, error=True)
        assert tools["ion_chart"]["annotations"]["readOnlyHint"]
        chart = c.call("chart", project=project, revision=token, line="| 1 |", color=9)
        assert chart["trial"] and not chart["written"] and chart["rows"] == chart["bar_rows"]
        assert len(chart["slots"][0]["pitches"]) == 5
        kept = {"ops":[chart["op"]]}
        original = c.call("chart", project=project, revision=token, edit=kept)
        assert original["slots"] == chart["slots"] and original["preview"]
        edited = c.call("chart", project=project, revision=token, edit=kept, mode="slot", at=0, line="@0", rows=3)
        assert edited["removed"] == 1 and edited["added"] == 1 and edited["first"] == 0
        c.call("chart", project=project, revision=token, mode="insert", line="1", error=True)
        c.call("chart", project=project, revision=token, line="1", color=10, error=True)
        c.call("chart", project=project, revision="a"*16, error=True)
        assert tools["ion_parts"]["annotations"]["readOnlyHint"]
        idea = {"setup":"loft", "song":{"harmony":{"draft":[{"symbol":"Dbmaj9(#11)/Ab"}]}}}
        first = c.call("parts", project=project, revision=token, layout="split", track=1, edit=idea, start=True)
        assert first["start"] and first["op"]["start"] and first["order"] == 0
        started = c.call("check",project=project,revision=token,edit={**idea, "ops":[first["op"]]})
        assert started["rows"] == first["rows"] and not started["written"]
        scenes = {"op":"scenes","order":0,"link":True,"items":[{"tracks":[1]}, {}, {"tracks":[2]}]}
        shaped = c.call("check",project=project,revision=token,edit={**idea, "ops":[first["op"],scenes]})
        assert len(shaped["order"]) == 3 and shaped["rows"] == 3 * started["rows"] and not shaped["written"]
        assert c.call("schema", operation="scenes")
        layout = c.call("parts", project=project, revision=token, layout="split", track=1, edit=idea)
        assert layout["preview"] and layout["notes"] == 7 and layout["inserted"] == 1
        check = c.call("check", project=project, revision=token, edit={**idea, "ops":[layout["op"]]})
        assert not check["written"] and any(p["notes"] == 7 for p in check["patterns"])
        c.call("parts", project=project, revision=token, edit=idea, layout="bad", error=True)
        c.call("parts", project=project, revision=token, edit=idea, replace=True, error=True)
        c.call("parts", project=project, revision="a"*16, edit=idea, error=True)
        assert tools["ion_next_chords"]["annotations"]["readOnlyHint"]
        candidate = c.call("next_chords", project=project, revision=token, direction="float", limit=2)
        assert len(candidate["choices"]) == 2 and not candidate["written"]
        make = candidate["choices"][0]["operation"]
        branch = c.call("next_chords", project=project, revision=token, edit={"ops": [make]},
                        chromatic=True, keep_top=True, loop=True)
        assert branch["previous"]["pitches"] == candidate["choices"][0]["pitches"]
        assert branch["following"] == branch["previous"]
        assert branch["choices"] and branch["preview"]
        c.call("next_chords", project=project, slot=0, insert=0, error=True)
        c.call("next_chords", project=project, direction="unknown", error=True)
        c.call("next_chords", project=project, revision="a"*16, error=True)
        timing = c.call("groove", project=project, revision=token, pattern="01", track=3,
                        edit=stack, cycle=4, divisions=4, group=12.5)
        assert timing["preview"] and timing["observations"] == [0, 1, 0, 0] and timing["steps"][0] is None
        groove = {"op": "groove", "pattern": "01", "track": 3, "steps": timing["steps"], "offset": 3}
        assert not c.call("check", project=project, revision=token, edit={"ops": stack["ops"] + [groove]})["written"]
        c.call("groove", project=project, revision=token, pattern="01", track=3, error=True)
        c.call("groove", project=project, pattern="01", track=3, cycle=385, edit=stack, error=True)
        reading = c.call("read_chords", project=project, revision=token, order=0, track=3, edit=stack)
        assert reading["preview"] and reading["exact"] and reading["first"] == 1
        assert reading["stacks"][0]["chord"]["quality"] == "maj9#11"
        assert reading["stacks"][0]["chord"]["bass"] == 8
        lead = {"song": {"harmony": {"draft": [stack["ops"][0]["chord"]]}},
                "ops": [{"op": "lead", "action": "move", "index": 0, "voice": 7, "steps": 1}]}
        moved = c.call("check", project=project, revision=token, edit=lead)
        motion = {"op": "curve", "action": "draw", "target": "track2.pan", "from": 0, "through": 4,
                  "wave": "swell", "cycles": 2, "a": -.5, "b": .5}
        assert not c.call("check", project=project, revision=token, edit={"ops": [motion]})["written"]
        c.call("check", project=project, revision=token, edit={"ops": [motion, motion]}, error=True)
        assert moved["draft"][0]["pitches"] == [56, 61, 65, 68, 72, 75, 91]
        assert moved["voice_leading"] == {"transitions": [], "return": None}
        lead["ops"][0]["voice"] = 8
        c.call("check", project=project, revision=token, edit=lead, error=True)
        c.call("read_chords", project=project, pattern="01", track=1, order=0, error=True)
        c.call("read_chords", project=project, track=1, error=True)
        c.call("read_chords", project=project, order=0, revision="f"*16, track=1, error=True)
        assert file.read_bytes() == before
        assert c.call("read", project=project, path="/song/bpm", revision=token)["value"] == 111
        assert c.call("read", project=project, pattern="01", path="/rows")["value"] == 8
        assert c.call("read", project=project, track=1, keys=True, limit=2)["next"] == 2
        assert c.call("parameters", project=project, prefix="track1.pan")["items"][0]["key"] == "track1.pan"
        assert c.call("parameters", catalog="mixer", limit=3)["next"] == 3
        f = c.call("parameters", catalog="dynamic_eq", presets=True, prefix="de_")
        assert f["items"][0]["key"] == "de_ess" and f["items"][0]["params"]["range"] == -6
        assert c.call("mixes", project=project)["mixes"] == []
        print("Schemas, safe creation, parameter discovery and focused reads passed")
        assert c.call("media", project=project)["items"] == [
            {"kind": "audio", "file": str(audio), "bytes": audio.stat().st_size}]
        indexed = c.call("media", project=project, indexed=True)
        assert indexed["total"] == 1 and indexed["items"][0]["file"] == str(audio)
        hit = c.call("media", project=project, indexed=True, query="stereo #dry len:..1", starred=True)
        assert hit["items"][0]["bpm_hint"] == 123 and hit["items"][0]["key_hint"] == "G#m"
        assert c.call("media", project=project, indexed=True, query="other.wav")["total"] == 0
        c.call("media", project=project, query="#dry", error=True)
        swapped = media / "swapped.wav"
        swapped.write_bytes(audio.read_bytes())
        assert sample_command("scan-samples", media)["added"] == 1
        swapped.unlink()
        swapped.symlink_to(unrelated)
        assert c.call("media", project=project, indexed=True)["total"] == 1
        for path in (unrelated, media / "alias.wav", "../../other.wav", "missing.wav", "~/other.wav"):
            c.call("check", project=project, revision=token, error=True,
                   edit={"tracks": [{"track": 3, "engine": "sampler", "samples": [{"pad": 1, "file": str(path)}]}]})
        take = {"op": "clips", "scope": "song", "items": [
            {"file": str(audio), "track": 2, "row": 2, "length": 2, "mode": "fit"}]}
        audition = c.call("timeline", project=project, revision=token, at=3, edit={"ops": [take]})
        assert audition["clips"][0]["scope"] == "song" and audition["clips"][0]["carry_in"]
        second = {**take, "items":[{**take["items"][0], "row":3}]}
        fade = {"op":"clip","scope":"song","action":"crossfade","index":0,"with":1,"curve":"power"}
        overview = c.call("timeline", project=project, revision=token, overview=8, track=2,
                          edit={"ops":[take,second,fade]})
        assert overview["tracks"][0]["clips"] == "..sss..."
        assert overview["row_edges"] == list(range(9)) and overview["preview"]
        c.call("timeline", project=project, overview=257, error=True)
        c.call("timeline", project=project, overview=4, at=1, error=True)
        assert file.read_bytes() == before
        replacement = {"op": "clip", "scope": "song", "action": "update",
                       "index": 0, "changes": {"file": str(unrelated)}}
        c.call("check", project=project, revision=token, error=True, edit={"ops": [take, replacement]})
        assert file.read_bytes() == before
        assignment = {"tracks": [{"track": 3, "engine": "sampler", "samples": [{"pad": 1, "file": str(audio)}]}]}
        assert not c.call("check", project=project, revision=token, edit=assignment)["written"]
        assert tools["ion_files"]["annotations"]["readOnlyHint"]
        assert c.call("files", project=project, revision=token, missing=True)["files"] == 0
        local = file.parent / audio.name
        local.write_bytes(audio.read_bytes())
        outside = root / audio.name
        outside.write_bytes(audio.read_bytes())
        assert sample_command("scan-samples", local, outside)["added"] == 2
        assert tools["ion_compare"]["annotations"]["readOnlyHint"]
        for source in (local.name, str(audio)):
            compared = c.call("compare", project=project, file=source, revision=token, bars=1)
            assert compared["frames"] == 1200 and compared["file"] == source and not compared["written"]
        c.call("compare", project=project, file=str(outside), error=True)
        c.call("compare", project=project, file=local.name, revision="0"*16, error=True)
        c.call("compare", project=project, file=local.name, offset=5, error=True)
        ref = c.call("files", project=project, revision=token, edit=assignment, candidates=True,
                     file=str(audio))["asset"]
        assert ref["locations"] == [{"track": 3, "pad": 1}] and ref["uses"] == 1
        assert [match["file"] for match in ref["candidates"]] == [local.name]
        c.call("files", project=project, revision="0"*16, error=True)
        c.call("files", project=project, edit={"relink": [{"from":str(audio), "file":str(outside), "uses":1}]},
               error=True)
        outside.unlink()
        local.unlink()
        c.call("read", project="..", error=True)
        c.call("read", project=project, path="/missing", error=True)
        c.call("inspect", project=project, unknown=7, error=True)
        c.call("timeline", project=project, track=True, error=True)
        c.call("apply", project=project, error=True, edit={})
        c.call("apply", project=project, revision=token, edit={"revision": "stale"}, error=True)
        c.call("apply", project=project, revision=token, edit={"song": {"bpm": -3}}, error=True)
        assert file.read_bytes() == before
        assert not tools["ion_print"]["annotations"]["readOnlyHint"]
        assert not tools["ion_print"]["annotations"]["idempotentHint"]
        printing = dict(project=project, revision=token, source="track1", tap="instrument", target="clip",
                        to_track=8, edit={"ops": [{"op":"notes", "pattern":"01",
                        "items":[{"track":1, "row":0, "note":60, "gate":.1}]}]})
        trial = c.call("print", **printing, dry_run=True)
        assert trial["frames"] > 0 and not trial["written"] and "file" not in trial
        folder = file.parent / "prints"
        folder.symlink_to(media, target_is_directory=True)
        c.call("print", **printing, error=True)
        folder.unlink()
        sound = c.call("print", **printing)
        audio_path = file.parent / sound["file"]
        assert audio_path.is_file() and audio_path.parent == folder
        assert sound["revision"] == token and sound["written"] and not sound["project_written"]
        assert sound["edit"]["ops"][0]["items"][0]["file"] == sound["file"]
        assert c.call("check", project=project, revision=token, edit=sound["edit"])["song_clips"] == 1
        assert file.read_bytes() == before
        audio_path.unlink()
        print("Tool validation, media roots, symlink exclusion and failed writes passed")

        # Test an isolated chord, including a non-default bass and extension.
        harmony = c.call("harmony")
        assert len(harmony["qualities"]) >= 100
        chord = c.call("harmony", symbol="Dbmaj9(#11)/Ab")
        identified = c.call("harmony", notes=chord["pitches"])
        assert identified["matches"]
        assigned = {"op":"chord_pad", "action":"set", "pad":11, "chord":chord["chord"], "trigger":61}
        summary = c.call("check", project=project, revision=token, edit={"ops":[assigned]})["chord_pads"]
        assert summary["triggers"][10] == 61 and summary["assigned"][0]["pitches"] == chord["pitches"]
        c.call("check", project=project, revision=token, edit={"ops":[{**assigned, "pad":17}]}, error=True)
        assert not c.call("inspect", project=project)["chord_pads"]["assigned"]
        finder = c.call("find_chords", project=project, revision=token, keep=["C"], color="rich", limit=3)
        assert finder["total"] >= 3 and len(finder["matches"]) == 3
        assert finder["matches"][0]["chord"]["quality"]
        edit = {"params": {"track1.pan": .25, "group3.fader": -4}, "tracks": [{"track": 1, "output": "group3"}],
                "ops": [
            {"op": "slot", "action": "insert", "chord": chord["chord"]}]}
        trial = c.call("check", project=project, revision=token, edit=edit, for_proposal=True)
        assert not trial["submitted"]
        assert c.call("proposals", project=project)["total"] == 0
        candidate = c.call("propose", project=project, revision=token, title="Test voicing",
                           message="Check the bass and level", edit=edit)
        assert candidate["submitted"] and not candidate["written"]
        ref = candidate["proposal"]["id"]
        assert c.call("proposals", project=project)["items"][0]["id"] == ref
        review = c.call("proposals", project=project, id=ref, details=True, include_edit=True)
        assert review["ready"] and review["edit"]["revision"] == token
        state = c.call("inspect", project=project, proposal=ref)
        assert state["draft"][0]["pitches"] == chord["pitches"]
        assert state["tracks"][0]["output"] == "group3" and state["groups"][2]["tracks"] == [1]
        result = c.call("read", project=project, proposal=ref, track=1, path="/mixer/pan")
        assert result["value"] == .25
        at = c.call("timeline", project=project, revision=token, at=0, proposal=ref, params=["track1.pan"])
        assert at["controls"]["track1.pan"]["value"] == .25
        levels = c.call("analyze", project=project, tail=0, proposal=ref, revision=token, spectrum="master", profile=17)
        assert len(levels["profile"]) == 17 and levels["profile"][-1]["end_frame"] == levels["frames"]
        assert levels["spectrum"]["scope"] == "master" and len(levels["spectrum"]["bands"]) == 13
        assert levels["files"] == [] and levels["proposal_id"] == ref
        grouped = c.call("analyze", project=project, tail=0, proposal=ref, revision=token, spectrum="group3")
        assert grouped["spectrum"]["scope"] == "group3" and len(grouped["levels"]) == 14
        assert file.read_bytes() == before
        assert not c.call("check", project=project, revision=token, edit=edit)["written"]
        changed = c.call("apply", project=project, revision=token, edit=edit)
        assert changed["written"] and changed["revision"] != token
        c.call("apply", project=project, revision=token, edit=edit, error=True)
        c.call("read", project=project, revision=token, path="/song", error=True)
        assert not c.call("proposals", project=project, id=ref)["ready"]
        assert c.call("inspect", project=project)["draft"][0]["pitches"] == chord["pitches"]
        print("Complex chord, nonmutating proposal preview, metering and stale save protection passed")
        latest = changed["revision"]
        history = c.call("history", project=project, revision=latest)
        assert history["total"] == 1 and history["items"][0]["kind"] == "automatic"
        prior = history["items"][0]["id"]
        assert history["items"][0]["revision"] == token
        diff = c.call("history", project=project, id=prior, part="harmony", details=True)
        assert diff["changed"] and diff["details"] and not diff["written"]
        c.call("history", project=project, id=prior, part="pattern", error=True)
        c.call("history", project=project, id=prior, offset=0, error=True)
        c.call("history", project=project, part="song", error=True)
        c.call("history", project=project, id="../../project.json", error=True)
        c.call("checkpoint", project=project, title="Stale", revision=token, error=True)
        pinned = c.call("checkpoint", project=project, title="Before", revision=latest, version=prior)
        saved_id = pinned["version"]["id"]
        assert pinned["created"] and not pinned["written"] and pinned["version"]["kind"] == "named"
        assert c.call("history", project=project, limit=1)["next"] == 1
        assert c.call("inspect", project=project, version=saved_id)["draft"] == []
        prev = c.call("read", project=project, version=saved_id, track=1, path="/mixer/pan")
        assert prev["value"] == 0 and prev["version_id"] == saved_id
        c.call("read", project=project, version=saved_id, proposal=ref, error=True)
        c.call("analyze", project=project, version=saved_id, edit=edit, error=True)
        timeline = c.call("timeline", project=project, version=saved_id, at=0)
        assert timeline["preview"] and timeline["version_id"] == saved_id
        meter = c.call("analyze", project=project, version=saved_id, tail=0)
        assert meter["version_id"] == saved_id and not meter["files"]
        c.call("restore", project=project, revision=token, id=prior, error=True)
        check = c.call("restore", project=project, revision=latest, id=prior, part="harmony", dry_run=True)
        assert not check["written"] and check["changed"] and check["revision"] == latest
        assert c.call("inspect", project=project)["draft"]
        changed = c.call("restore", project=project, revision=latest, id=prior, part="harmony")
        assert changed["written"] and c.call("inspect", project=project)["draft"] == []
        assert c.call("read", project=project, track=1, path="/mixer/pan")["value"] == .25
        print("Previous saves, named checkpoints, version previews and selective restore passed")
        # Silent cuts exercise pipe back pressure in both directions.
        cuts = [{"row": i // 8, "track": 1 + i % 8, "note": -1} for i in range(4096)]
        other = c.call("new", project="Other", edit={"song": {"bpm": 20, "rows_per_beat": 1,
                       "patterns": [{"id": "full", "rows": 512, "notes": cuts}], "order": [{"pattern": "full"}]}})
        head = c.call("read", project="Other", pattern="full")
        entry = next(item for item in head["items"] if item["key"] == "notes")
        assert entry["count"] == 4096 and entry["expand"] and "value" not in entry
        notes = c.call("read", project="Other", path=entry["path"], limit=2048)
        assert 0 < len(notes["items"]) < 2048 and notes["next"] == len(notes["items"])
        assert len(json.dumps(notes["items"], separators=(",", ":")).encode()) <= 65536
        rest = c.call("read", project="Other", path=entry["path"], offset=notes["next"], limit=1)
        assert rest["items"][0]["key"] == notes["next"]
        events = c.call("timeline", project="Other", kind="cut", limit=2048, offset=2048)
        assert events["total"] == 4096 and len(events["events"]) == 2048
        assert events["events"][-1]["row"] == 511
        print("Large input, bounded expansion, page boundaries and large output passed")
        # Start a multi-minute analysis, ping and then cancel. The serialized
        # request after the cancellation must still complete promptly.
        rid = c.post("tools/call", {"name": "ion_analyze", "arguments": {"project": "Other"}})
        assert c.request("ping") == {}
        c.post("notifications/cancelled", {"requestId": rid}, notify=True)
        assert c.call("inspect", project="Other")["revision"] == other["revision"]
        print("Ping, cancellation and continued use passed")
    with Client(argv, root, "--media-root", media) as c:
        tools = c.initialize()
        assert tools["ion_listen"]["annotations"]["readOnlyHint"] and tools["ion_balance"]["annotations"]["destructiveHint"]
        found = c.call("samples", query="calib")
        assert found["total"] == 1 and found["files"][0].startswith("calibration.wav") and Path(found["folder"]) == media
        assert c.call("scan_samples")["unchanged"] == 1
        c.call("samples", like=str(unrelated), error=True)  # outside the folders
        assert c.call("patches", query="is:dark") ["total"] == 0  # an empty library
        c.call("patches", query="is:purple", error=True)
        beat = {"tracks": [{"track": 1, "name": "Kick", "kit": "sub"}],
                "ops": [{"op": "steps", "pattern": "01", "track": 1, "line": "x...*16", "hit": 36}]}
        c.call("new", project="Heard", edit=beat)
        heard = c.call("listen", project="Heard", picture=True, end=32)
        assert heard["tracks"][0]["role"] == "kick" and "picture" not in heard
        assert c.pictures[0]["mimeType"] == "image/png" and c.pictures[0]["data"].startswith("iVBOR")
        dry = c.call("balance", project="Heard", dry_run=True, roles={"1": "perc"})
        assert not dry["written"] and dry["faders"][0]["role"] == "perc"
        assert c.call("balance", project="Heard")["written"]
        first, second = (c.call("render", project="Heard", end=16) for _ in range(2))
        assert first["files"] != second["files"] and (root / "exports" / "Heard 2.wav").is_file()
        assert c.call("live", project="Heard") == {"project": "Heard", "open": False}
        c.call("fork", project="Heard", name="Heard again")
        assert "Heard again" in c.call("workspace")["projects"]
        assert c.call("collect", project="Heard again")["written"]
        print("Samples, voices, listening, balance, render and copies passed")
    with Client(argv, root, "--project", project, "--mode", "review") as c:
        tools = c.initialize("2025-06-18")
        assert c.version == "2025-06-18"
        assert "ion_apply" not in tools and "ion_new" in tools and "ion_propose" in tools
        assert "ion_restore" not in tools and "ion_checkpoint" not in tools and "ion_print" not in tools
        assert "ion_balance" not in tools and "ion_fork" not in tools and "ion_listen" in tools and "ion_live" in tools
        assert c.call("history", project=project, kind="named")["total"] == 1
        c.request("tools/call", {"name": "ion_restore"}, -32602)
        c.request("tools/call", {"name": "ion_apply"}, -32602)
        assert c.call("workspace")["projects"] == [project]
        c.call("inspect", project="Other", error=True)
        c.call("new", project="Third", error=True)
        c.call("media", project="Other", error=True)
        assert c.call("media", project=project)["total"] == 0
        assert c.call("media", project=project, indexed=True)["total"] == 0
    with Client(argv, root, "--mode", "read") as c:
        tools = c.initialize("2024-11-05")
        assert all(name not in tools for name in ("ion_new", "ion_propose", "ion_apply", "ion_checkpoint", "ion_restore", "ion_print"))
        assert c.call("history", project=project, id=saved_id)["changed"]
        assert "annotations" not in tools["ion_workspace"]
        assert set(c.call("workspace")["projects"]) == {project, "Other", "Heard", "Heard again"}
        assert c.call("inspect", project=project)["revision"] == changed["revision"]
    with Client(argv, root) as c:
        c.initialize("2010-01-01")
        assert c.version == VERSION
    print("Scope, read-only, review-only and earlier protocol versions passed")


if __name__ == "__main__":
    server = sys.argv[1:]
    if not server:
        server = [str(Path(__file__).resolve().parents[1] / "run"), "mcp"]
    with tempfile.TemporaryDirectory(prefix="studio-mcp-") as workspace:
        exercise(server, Path(workspace))
