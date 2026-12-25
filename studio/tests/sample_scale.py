"""Optional catalog scale test with a single silent WAV and many distinct paths."""
import argparse
import json
import os
from pathlib import Path
import resource
import subprocess
import tempfile
import time
import wave

from terminal_test import Terminal


def exercise(build, root, count):
    home = root / "home"
    env = dict(os.environ, ION_STUDIO_HOME=str(home), HOME=str(home), TERM="xterm-256color", LANG="C.UTF-8")
    pack = root / "pack"
    pack.mkdir()

    def run(*args):
        started = time.monotonic()
        result = subprocess.run([build / "ion-song", "--compact", *args], env=env, text=True,
                                capture_output=True, timeout=150, check=True)
        print(args[0], round(time.monotonic() - started, 3), "seconds", flush=True)
        return json.loads(result.stdout)

    for i in range(count):
        if i % 8000 == 0:
            seed = root / f"silent{i}.wav"
            with wave.open(str(seed), "wb") as stream:
                stream.setparams((1, 2, 48000, 0, "NONE", ""))
                stream.writeframes(bytes(256))
        if i % 256 == 0:
            folder = pack / f"Crate {i // 256}"
            folder.mkdir()
        os.link(seed, folder / f"Probe {i} 96bpm.wav")

    report = run("scan-samples", pack)
    assert report["added"] == count and report["examined"] == count
    report = run("scan-samples", pack)
    assert report["unchanged"] == count and report["examined"] == 0
    page = run("samples", "--query", "probe bpm:96 mono", "--offset", str(count-10), "--limit", "10")
    assert page["total"] == count == page["offset"] + len(page["items"])
    assert page["items"][-1]["name"] == f"Probe {count-1} 96bpm.wav"
    print("Max CLI RSS", resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss, "KiB")
    run("new", "Scale")
    t = Terminal([str(build / "ion"), "--project", "Scale", "--silent", "--no-midi"], env, 100, 30)
    try:
        t.expect("TRACKER")
        start = time.monotonic()
        t.send(b"\x02", pause=.01)
        t.expect(f"Files 1/{count}", 40)
        print("Opened index in", round(time.monotonic()-start, 3), "seconds")
        start = time.monotonic()
        t.send(f"/probe {count-1}\r", pause=.01)
        t.expect(f"Probe {count-1} 96bpm.wav", 40)
        print("Filtered to last item in", round(time.monotonic()-start, 3), "seconds")
        t.send("q")
        t.expect("TRACKER")
        t.send("q")
        assert t.process.wait(10) == 0
    finally:
        t.close()


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("build", type=Path)
    args.add_argument("--count", type=int, default=32768)
    parameters = args.parse_args()
    if not 10 <= parameters.count <= 500000:
        args.error("choose 10 through 500,000 paths")
    with tempfile.TemporaryDirectory(prefix="studio-scale-") as tmp:
        exercise(parameters.build.resolve(), Path(tmp), parameters.count)
