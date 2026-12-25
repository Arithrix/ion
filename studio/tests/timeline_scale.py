"""Exercise the maximum trigger count without generating any sound.

Use cuts only. Keep this memory and time test separate from ordinary CTest.
"""
import json
import os
from pathlib import Path
import resource
import subprocess
import sys
import tempfile
import time


def stress(root, binary):
    env = dict(os.environ, ION_STUDIO_HOME=root)
    start = time.monotonic()

    def run(command, *args, data=None, reject=False):
        result = subprocess.run([binary, "--compact", command, "Limit", *args], env=env,
                                input=json.dumps(data) if data else None, text=True, capture_output=True, timeout=120)
        assert result.returncode == (2 if reject else 0), result.stderr[:2000]
        return json.loads(result.stderr if reject else result.stdout)

    def pattern(name, rows):
        return {"id": name, "rows": rows, "notes": [
            {"row": row, "track": track, "note": -1} for row in range(rows) for track in range(1, 9)]}

    data = {"song": {"patterns": [pattern("full", 512), pattern("tail", 72)],
                     "order": [{"pattern": "full", "repeat": n} for n in (64, 64, 64, 52)] +
                              [{"pattern": "tail"}]}}
    info = run("new", "-", data=data)
    assert info["rows"] == 125000
    original = Path(info["path"]).read_bytes()
    last = run("timeline", "--kind", "cut", "--offset", "999999", "--limit", "1")
    assert last["returned"] == 1 and last["next_offset"] is None and last["total"] == 1000000
    entry = last["events"][0]
    assert entry["row"] == 124999 and entry["pattern"] == "tail" and entry["track"] == 8
    end = run("timeline", "--from", "124990", "--track", "4", "--limit", "5")
    assert end["total"] == 11 and end["returned"] == 5 and end["events"][0]["carry_in"]
    overview = run("timeline", "--overview", "256")
    assert overview["columns"] == 256 and all(t["cuts"] == 125000 and t["notes"] == "x" * 256
                                               for t in overview["tracks"])
    assert len(overview["row_edges"]) == 257 and overview["row_edges"][-1] == 125000
    current = run("timeline", "--at", "124999.5")
    assert not current["notes"] and current["position"]["local_row"] == 71.5
    scan = run("doctor", "--limit", "1")
    assert scan["total"] == 1 and scan["findings"][0]["code"] == "no_events"
    assert not any(t["attacks"] or t["clips"] for t in scan["tracks"])
    # One test pitch per lane, no instruments, no audio render. Query the
    # diagnosis at the expansion limit and check that repeated misses collapse.
    for p in data["song"]["patterns"]:
        for n in p["notes"]:
            n["note"] = 60
    overview = run("timeline", "--overview", "128", "--edit", "-", data=data)
    assert all(t["attacks"] == sum(t["density"]) == 125000 and t["notes"] == "*" * 128 for t in overview["tracks"])
    scan = run("doctor", "--edit", "-", data=data)
    assert len(scan["findings"]) == 16 and scan["counts"]["warning"] == 16
    assert all(t["attacks"] == 125000 for t in scan["tracks"])
    assert sum(i["count"] for i in scan["findings"]) == 1000000 and not scan["written"]
    excessive = {"ops": [{"op": "notes", "pattern": "tail", "items": [
        {"track": 8, "note": -1, "row": 71, "delay": .1}]}]}
    error = run("timeline", "--edit", "-", data=excessive, reject=True)
    assert "expanded arrangement" in error["error"] and Path(info["path"]).read_bytes() == original
    rss = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
    print(f"PASS 1,000,000 cuts and 1,000,000 doctor attacks, {info['rows']} rows, "
          f"peak {rss} KiB, {time.monotonic()-start:.2f} s")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-limit-") as tmp:
        stress(tmp, sys.argv[1])
