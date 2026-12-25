"""Sustained terminal playback and same-project revision exchange.

Accepts an install's bin/ directory or a CMake build tree. All state and exports
stay under a new temporary workspace. Run with -B to avoid Python bytecode.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

from terminal_test import Terminal


def exercise(path: Path, root: Path, seconds: int, interval: float):
    env = dict(os.environ, ION_STUDIO_HOME=str(root), HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    app = path / ("ion-studio" if (path / "ion-studio").exists() else "ion")
    launched = [str(app), "--project", "Shared", "--silent", "--no-midi"]
    calls = 0

    def agent(command, *args, edit=None, reject=False):
        nonlocal calls
        calls += 1
        result = subprocess.run([str(path / "ion-song"), "--compact", command, "Shared", *args],
                                input=json.dumps(edit) if edit is not None else None, env=env,
                                text=True, capture_output=True, timeout=30)
        if result.returncode != (2 if reject else 0):
            raise RuntimeError(result)
        return json.loads(result.stderr if reject else result.stdout)

    info = agent("new", "-", edit={"song": {"bpm": 110}, "ops": [{"op": "pattern", "pattern": "01", "rows": 12}]})
    terminal = None
    sizes = ((112, 34), (80, 24), (158, 40), (95, 28))
    start = time.monotonic()
    cycle = restarts = peak = last_report = 0
    try:
        while time.monotonic() - start < seconds or cycle == 0:
            since = time.monotonic()
            if terminal is None:
                terminal = Terminal(launched, env)
                terminal.expect("TRACKER")
                restarts += 1
            cycle += 1
            label = f"Strip {cycle}"
            bpm = 100 + (cycle % 50) + .5
            terminal.resize(*sizes[cycle % len(sizes)])
            terminal.pump(.1)
            terminal.send(b"\x1b[18~")  # F7, loop the silent pattern
            terminal.expect("▶")
            external = {"revision": info["revision"], "song": {"bpm": bpm}}
            proposed = agent("apply", "-", "--dry-run", edit=external)
            assert proposed["revision"] == info["revision"] and not proposed["written"]
            if cycle % 5 == 0:
                # Clean reload while playback is running
                agent("apply", "-", edit=external)
                terminal.expect("changed on disk")
                terminal.send(b"\x12")
                terminal.expect("Reloaded Shared")
            terminal.send("n")
            terminal.expect("Track name")
            terminal.send(b"\x15")
            terminal.send(label)
            terminal.send(b"\r")
            if cycle % 5 != 0:
                # A local label and a separate tempo edit should merge cleanly.
                result = agent("apply", "-", edit=external)
                assert proposed["changes"] == result["changes"]
                terminal.send(b"\x07")
                terminal.expect("External edits")
                terminal.expect("Merge")
                terminal.send(b"\r")
                terminal.expect("Merged external edits")
                if cycle % 3 == 0:
                    terminal.send(b"\x1a")
                    terminal.expect("undid merge external changes")
                    terminal.send(b"\x19")
                    terminal.expect("redid merge external changes")
            terminal.send(b"\x13")
            terminal.expect("saved Shared")
            agent("apply", "-", edit=external, reject=True)  # stale revision
            info = agent("inspect")
            assert info["tracks"][0]["name"] == label, info
            assert info["bpm"] == bpm and info["rows"] == 12, info
            if cycle % 20 == 1:
                # Always cross a saved_at second, even on a fast machine.
                project = root / "projects" / "Shared" / "project.json"
                original = project.read_bytes()
                terminal.pump(1.1)
                terminal.send("E")
                terminal.expect("EXPORT")
                terminal.send("a")
                terminal.expect("Analysis complete", 20)
                terminal.send("S")
                terminal.expect("TRACKER")
                assert project.read_bytes() == original, "analysis changed saved project"
                assert agent("validate")["revision"] == info["revision"]
                mid = root / "timing.mid"
                agent("midi-export", str(mid), "--revision", info["revision"])
                assert mid.read_bytes()[:4] == b"MThd"
                mid.unlink()
            terminal.send(b"\x1b[18~")
            terminal.expect("▶")
            status = Path(f"/proc/{terminal.process.pid}/status").read_text()
            rss = int(next(line.split()[1] for line in status.splitlines() if line.startswith("VmRSS:")))
            peak = max(peak, rss)
            if cycle == 1 or time.monotonic() - last_report >= 120:
                last_report = time.monotonic()
                print(f"elapsed={last_report-start:.1f}s cycles={cycle} calls={calls} launches={restarts} "
                      f"rssKiB={rss} peakKiB={peak}", flush=True)
            until = min(since + interval, start + seconds)
            while time.monotonic() < until:
                terminal.pump(min(1., until - time.monotonic()))
                assert terminal.process.poll() is None
            if cycle % 180 == 0 or time.monotonic() - start >= seconds:
                terminal.send(b"\x1b[19~")  # F8
                terminal.send("q")
                assert terminal.process.wait(timeout=5) == 0
                terminal.close()
                terminal = None
        assert agent("inspect")["revision"] == info["revision"]
        print(f"PASS elapsed={time.monotonic()-start:.1f}s cycles={cycle} calls={calls} launches={restarts} "
              f"peakKiB={peak}", flush=True)
    finally:
        if terminal is not None:
            terminal.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("--interval", type=float, default=5)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="studio-handoff-") as tmp:
        exercise(options.bin.resolve(), Path(tmp), options.seconds, options.interval)
