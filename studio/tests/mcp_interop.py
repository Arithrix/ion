"""Optional third-party interoperability check. Requires the Python MCP SDK 1.x and jsonschema."""
from __future__ import annotations

import asyncio
from datetime import timedelta
import importlib.metadata
import json
from pathlib import Path
import sys
import tempfile

from jsonschema import Draft7Validator, Draft202012Validator
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client


def check_refs(schema):
    def walk(key):
        if isinstance(key, list):
            for item in key:
                walk(item)
        elif isinstance(key, dict):
            if "$ref" in key:
                assert key["$ref"].startswith("#/definitions/")
                assert key["$ref"].split("/")[-1] in schema["definitions"], key["$ref"]
            for item in key.values():
                walk(item)
    walk(schema)


async def exercise(client):
    handshake = await client.initialize()
    assert handshake.serverInfo.name == "ion-studio"
    await client.send_ping()
    tools = {tool.name: tool for tool in (await client.list_tools()).tools}
    assert "ion_apply" not in tools and "ion_propose" in tools
    for tool in tools.values():
        Draft202012Validator.check_schema(tool.inputSchema)
        assert tool.annotations is not None
    guides = (await client.list_resources()).resources
    assert len(guides) >= 4
    for guide in guides:
        data = await client.read_resource(guide.uri)
        assert data.contents[0].mimeType == "text/markdown"
        assert data.contents[0].text.startswith("# ")

    async def call(name, error=False, **options):
        tool = tools["ion_" + name]
        Draft202012Validator(tool.inputSchema).validate(options)
        result = await client.call_tool(tool.name, options)
        assert result.isError == error, result.content[0].text[:256]
        assert result.structuredContent == json.loads(result.content[0].text)
        return result.structuredContent

    print(f"mcp {importlib.metadata.version('mcp')} negotiated {handshake.protocolVersion}, "
          f"{len(tools)} tools and {len(guides)} guides")
    index = await call("schema", index=True)
    for key in index["operations"]:
        contract = await call("schema", operation=key)
        Draft7Validator.check_schema(contract)
        check_refs(contract)
    for kind in ("edit", "project", "song"):
        contract = await call("schema", kind=kind)
        Draft7Validator.check_schema(contract)
        check_refs(contract)
    print(f"Resolved every reference in {len(index['operations'])} operation schemas and 3 full contracts")

    name = "Agent and Player"
    initial = {"song": {"bpm": 115}, "tracks": [{"track": 3, "name": "Keys", "engine": "plaits"}]}
    assert not (await call("check", project=name, revision="new", edit=initial))["written"]
    await call("new", project=name, edit=initial)
    assert (await call("workspace"))["projects"] == [name]
    token = (await call("inspect", project=name))["revision"]
    task = {"song":{"order":[{"pattern":"01","repeat":2}]},
            "ops":[{"op":"cue","action":"add","id":"spot","title":"Check a repeat","row":70,"track":3}]}
    section = await call("brief", project=name, revision=token, cue="spot", rows=4, edit=task)
    target = section["target"]
    assert section["cue"]["row"] == 70 and target["strategy"] == "isolate" and not section["written"]
    updated = {**task,"ops":[*task["ops"], *target["prepare"], {**target["lines"][0], "line":"!..."}]}
    follow = await call("brief", project=name, revision=token, cue="spot", edit=updated)
    assert follow["section"]["pattern"] == target["pattern"] and follow["target"]["strategy"] == "unique"
    assert follow["target"]["lines"][0]["line"].startswith("!")
    setup = (await call("setups", id="loft"))["setups"][0]
    test = await call("check", project=name, revision=token, edit=setup["edit"])
    assert not test["written"] and test["tracks"][2]["engine"] == "plaits"
    assert test["tracks"][0]["engine"] == "fm"
    drums = (await call("kits", id="wire"))["kits"][0]
    assign = {"tracks": [{"track": 4, "kit": "room", "samples": [{"pad": 1, "drum": drums["pads"][1]["drum"]}]}]}
    report = await call("check", project=name, revision=token, edit=assign)
    assert not report["written"] and report["tracks"][3]["pads"][0]["drum"] == "wire.rim"
    option = {"ops": [{"op": "pattern", "pattern": "Alt", "rows": 11},
                      {"op": "cell", "pattern": "Alt", "row": 3, "track": 2, "items": [{"note": -1}]}]}
    preview = dict(project=name, edit=option, revision=token, pattern="Alt")
    doctor = await call("doctor", **preview, code="unlinked_pattern")
    assert doctor["total"] == 1 and doctor["findings"][0]["location"]["pattern"] == "Alt"
    region = await call("timeline", **preview, kind="cut")
    assert region["total"] == 1 and region["isolated_pattern"] == "Alt"
    report = await call("analyze", **preview, tail=0, profile=8)
    assert len(report["profile"]) == 8 and report["profile"][-1]["end_frame"] == report["frames"]
    assert report["isolated_pattern"] == "Alt" and report["sample_peak_dbfs"] is None
    print("Inspected an unused pattern from a preview, diagnosed and measured it without saving")
    stack = {"ops": [{"op": "cell", "pattern": "01", "track": 2, "row": 4, "chord": {"symbol": "Dbmaj9(#11)/Ab"}}]}
    suggestion = await call("next_chords", project=name, revision=token, color="rich", direction="settle")
    selected = suggestion["choices"][0]
    with_slot = await call("check", project=name, revision=token, edit={"ops": [selected["operation"]]})
    assert with_slot["draft"][suggestion["index"]]["pitches"] == selected["pitches"]
    trial = {"song": {"harmony": {"draft": [{"symbol": "Dbmaj9(#11)/Ab"}]}}}
    chart = await call("chart", project=name, revision=token, edit=trial, mode="slot", at=0, line="| @0 |")
    assert chart["removed"] == 1 and chart["trial"] and chart["rows"] == chart["bar_rows"]
    played = await call("chart", project=name, revision=token, edit={**trial, "ops":[chart["op"]]})
    assert chart["slots"] == played["slots"] and played["preview"] and not played["written"]
    first = await call("parts", project=name, revision=token, track=3, layout="single", edit=trial, start=True)
    loop = await call("check", project=name, revision=token, edit={**trial, "ops":[first["op"]]})
    assert len(loop["order"]) == 1 and loop["rows"] == first["rows"]
    scenes = {"op":"scenes","order":0,"items":[{"label":"One","tracks":[3]},{"label":"Copy"}]}
    parts = await call("check", project=name, revision=token, edit={**trial, "ops":[first["op"], scenes]})
    assert len(parts["order"]) == 2 and parts["rows"] == first["rows"] * 2 and not parts["written"]
    split = await call("parts", project=name, revision=token, track=3, layout="split", edit=trial)
    assert split["notes"] == 7 and len(split["parts"]) == 2 and split["preview"]
    routed = await call("check", project=name, revision=token, edit={**trial, "ops": [split["op"]]})
    assert routed["patterns"][-1]["notes"] == split["notes"] and not routed["written"]
    compact = await call("steps", project=name, revision=token, order=0, track=2, edit=stack, midi=True)
    assert compact["preview"] and compact["ops"][0]["line"].count("+") > 4
    replay = await call("steps", project=name, revision=token, order=0, track=2, edit={"ops":compact["ops"]}, midi=True)
    assert replay["ops"] == compact["ops"]
    template = await call("groove", project=name, revision=token, track=2, pattern="01", cycle=4, edit=stack)
    assert template["observations"] == [1, 0, 0, 0] and template["preview"]
    groove = {"op": "groove", "pattern": "01", "track": 2, "offset": 5, "steps": template["steps"]}
    assert not (await call("check", project=name, revision=token, edit={"ops": stack["ops"] + [groove]}))["written"]
    reading = await call("read_chords", project=name, revision=token, track=2, order=0, edit=stack)
    assert reading["first"] == 4 and reading["exact"] and len(reading["stacks"][0]["pitches"]) > 5
    save = {"op": "read_chords", **reading["source"], "action": "store", "name": "Captured"}
    result = await call("check", project=name, revision=token, edit={"ops": stack["ops"] + [save]})
    assert not result["written"]
    print("Previewed a complex stack and checked a separate chord idea without changing the tracker")
    assert (await call("read", project=name, track=3, path="/engine"))["value"] == "plaits"
    movement = {"params": {"track3.pan": -.125}}
    request = dict(project=name, revision=token, edit=movement)
    first = await call("propose", **request, title="Try a narrower position")
    retry = await call("propose", **request, title="Try a narrower position")
    assert first["submitted"] and not retry["submitted"]
    proposal = first["proposal"]["id"]
    assert retry["proposal"]["id"] == proposal
    merged = await call("timeline", project=name, at=0, revision=token, proposal=proposal, params=["track3.pan"])
    assert merged["controls"]["track3.pan"]["value"] == -.125
    assert (await call("inspect", project=name))["revision"] == token
    reason = await call("read", error=True, project=name, path="/missing")
    assert reason["error"]
    print("Created, proposed, retried, read merged state and checked unchanged saved revision")


async def check_print(client):
    await client.initialize()
    tools = {tool.name: tool for tool in (await client.list_tools()).tools}
    name = "Agent and Player"
    for tool in tools.values():
        Draft202012Validator.check_schema(tool.inputSchema)

    async def call(tool, **options):
        key = "ion_" + tool
        options["project"] = name
        Draft202012Validator(tools[key].inputSchema).validate(options)
        result = await client.call_tool(key, options)
        assert not result.isError, result.content[0].text
        return result.structuredContent

    token = (await call("inspect"))["revision"]
    print_args = dict(source="track3", target="clip", end=2, revision=token,
                      edit={"ops": [{"op": "cell", "pattern": "01", "row": 0, "track": 3,
                                     "items": [{"note": 60, "gate": .25}]}]})
    dry = await call("print", **print_args, dry_run=True)
    assert not dry["written"] and "file" not in dry
    result = await call("print", **print_args)
    assert result["edit"]["revision"] == token and not result["project_written"]
    assert (await call("check", revision=token, edit=result["edit"]))["song_clips"] == 1
    assert (await call("inspect"))["revision"] == token
    print(f"Validated {len(tools)} edit tools and staged one clip without saving the project")


async def main(launch):
    with tempfile.TemporaryDirectory(prefix="studio-interop-") as root:
        server = StdioServerParameters(command=launch[0], args=[*launch[1:], "--workspace", root, "--mode", "review"])
        async with stdio_client(server) as streams:
            async with ClientSession(*streams, read_timeout_seconds=timedelta(seconds=45)) as client:
                await exercise(client)
        server = StdioServerParameters(command=launch[0], args=[*launch[1:], "--workspace", root, "--mode", "edit"])
        async with stdio_client(server) as streams:
            async with ClientSession(*streams, read_timeout_seconds=timedelta(seconds=45)) as client:
                await check_print(client)


if __name__ == "__main__":
    asyncio.run(main(sys.argv[1:] or [str(Path(__file__).resolve().parents[1] / "run"), "mcp"]))
