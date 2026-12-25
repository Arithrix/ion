"""Try the illustrated guide in a source checkout or a freshly extracted bundle."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from terminal_test import Terminal


def walkthrough(root, home):
    env = dict(os.environ, ION_STUDIO_HOME=str(home), HOME=str(home),
               LANG="C.UTF-8", TERM="xterm-256color", COLORTERM="truecolor")
    for key in ("ION_STUDIO_SONG", "ION_STUDIO_PRESET", "ION_STUDIO_REBUILD", "NO_COLOR"):
        env.pop(key, None)
    if (root / "bin/ion-studio").exists():
        app, cli = ["./bin/ion-studio"], ["./bin/ion-song"]
        examples = Path("source/studio/examples")
    else:
        app, cli = ["./studio/run"], ["./studio/run", "song"]
        examples = Path("studio/examples")

    def run(args):
        data = subprocess.run(args, env=env, capture_output=True, text=True, timeout=60, cwd=root)
        if data.returncode != 0:
            raise RuntimeError((data.args, data.stderr[:600]))
        return json.loads(data.stdout)

    initial = run([*cli, "new", "Glass", str(examples / "first-loop.json")])
    assert initial["rows"] == 16 and initial["patterns"][0]["notes"] == 7
    saved = Path(initial["path"])
    before = saved.read_bytes()
    term = Terminal([str(root / app[0]), "--project", "Glass", "--silent", "--no-midi"], env, 112, 32)

    def send(event, label=None):
        term.send(event, .14)
        if label:
            term.expect(label, 12)

    try:
        term.expect("TRACKER")
        send(b"\x1bOS", "Pattern activity")
        send(b"\x1b[B", "Attack at 000")
        send("'", "Gate from")
        send("C", "CHORDS")
        send("w", "NEXT CHORD")
        send(b"\x1b")
        send("Q", "CHORD PARTS")
        send("3", "Trio")
        send(b"\x1b")
        send("A", "ARRANGE")
        send("f", "SCENES")
        send(b"\x1b", "ARRANGE")
        send("S", "TRACKER")
        agent = [sys.executable, "-B", str(examples / "offer_sections.py"), "Glass"]
        dry = run(agent)
        assert not dry["submitted"] and dry["song_rows"] == 64
        assert run([*cli,"proposals","Glass"])["proposals"] == []
        submitted = run([*agent, "--propose"])
        assert submitted["submitted"] and submitted["edit"] == dry["edit"]
        assert not run([*agent,"--propose"])["submitted"]
        assert saved.read_bytes() == before
        send(b"\x10", "Ready to apply")
        send(" ")
        term.expect("LUFS", 30)
        send("m", "LUFS")
        send("a", "LUFS")
        send("b", "LUFS")
        send(b"\x1b[19~")
        send(b"\r", "Applied proposal")
        assert saved.read_bytes() == before
        send(b"\x13", "saved Glass")
        built = run([*cli, "inspect", "Glass"])
        assert built["rows"] == 64 and [x["label"] for x in built["order"]] == ["Open","Lift","Full","Close"]
        # Edit a tracker voice in the terminal, then reread it in the agent's process.
        send(b"\x1b[H")
        send("1")
        send(b"\t")
        send("-")
        send(b"\x13","saved Glass")
        changed = run([*cli, "song", "Glass"])
        p = {item["id"]: item for item in changed["patterns"]}
        assert any(n.get("velocity",96) == 95 for n in p["02"]["notes"]), p["02"]["notes"]
        assert p["01"]["notes"] == json.loads(before)["song"]["patterns"][0]["notes"]
        send("U","AUTOMATION")
        send("M","Routing")
        send("E", "EXPORT")
        send("a")
        term.expect("Analysis complete", 30)
        send("h", "PROFILE")
        send("q")
        assert term.process.wait(timeout=8) == 0
    finally:
        term.close()
    out = home / "test.wav"
    report = run([*cli, "render", "Glass", str(out), "--profile", "12", "--bits", "24"])
    assert report["frames"] == 480000 and report["sample_peak_dbfs"] is not None
    assert out.stat().st_size == 44 + 6*report["frames"] and len(report["profile"]) == 12
    print("PASS · new, draft, voices, local audition, 4 sections, agent retry, manual edit, readback and 24-bit export")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-tour-") as folder:
        project = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
        walkthrough(project, Path(folder))
