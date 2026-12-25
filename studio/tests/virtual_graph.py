"""Manual integration test. Private PipeWire socket, virtual silence in/out, no device access."""
import fcntl
import json
import os
from pathlib import Path
import pty
import select
import struct
import subprocess
import sys
import tempfile
import termios
import time


def wait_until(condition, seconds=5):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.05)
    return False


def scenario(root, build):
    conf = root / "config" / "pipewire" / "pipewire.conf.d"
    conf.mkdir(parents=True)
    nodes = [{"factory":"adapter", "args": {"factory.name":"support.null-audio-sink",
              "node.name": "ion-test-" + label, "media.class": kind, "audio.position":"FL,FR",
              "monitor.passthrough": True}}
             for label, kind in [("output","Audio/Sink"),("input","Audio/Source/Virtual")]]
    for i, node in enumerate(nodes):
        (conf / f"ion-{i}.conf").write_text("context.objects = " + json.dumps([node]))
    procs = []
    capture = bytearray()
    with (root / "graph.log").open("w") as log:
        def start(args, **kw):
            procs.append(subprocess.Popen(args, stderr=log, **kw))
            return procs[-1]

        try:
            start(["pipewire"], stdout=log)
            assert wait_until(lambda: (root / "pipewire-0").exists()), "no private socket"
            start(["wireplumber", "-p", "policy"], stdout=log)
            time.sleep(0.6)
            graph = json.loads(subprocess.check_output(["pw-dump"], timeout=4))
            audio = {n["info"]["props"]["node.name"] for n in graph
                     if n["type"] == "PipeWire:Interface:Node" and
                     n["info"]["props"].get("media.class", "").startswith("Audio/")}
            assert audio == {"ion-test-input", "ion-test-output"}, audio
            master, slave = pty.openpty()
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 36, 130, 0, 0))
            app = start([str(build / "ion"), "--project", "Virtual", "--screen", "rec", "--no-midi"],
                        stdin=slave, stdout=slave)
            os.close(slave)

            def pump(seconds):
                end = time.monotonic() + seconds
                while time.monotonic() < end and app.poll() is None:
                    if select.select([master], [], [], .02)[0]:
                        try:
                            data = os.read(master, 65536)
                        except OSError:
                            break
                        capture.extend(data)
                        if b"\x1b[6n" in data:
                            os.write(master, b"\x1b[1;1R")

            def key(data):
                os.write(master, data)
                pump(.11)

            pump(1.2)
            assert app.poll() is None
            assert b"READY" in capture, "terminal didn't enter Rec"
            right, down = b"\x1b[C", b"\x1b[B"
            for press in [right, right, down, down, right, down, right, right, right]:
                key(press)
            assert b"PipeWire input" in capture, "wrong source"
            key(b"r")
            pump(2.4)
            assert b"RECORDING" in capture, "never started"
            key(b"r")
            pump(.6)
            key(b"w")
            key(b"q")
            pump(.5)
            assert app.wait(timeout=3) == 0
            files = root / "studio" / "projects" / "Virtual"
            takes = list((files / "recordings").glob("*.wav"))
            assert len(takes) == 1, takes
            project = json.loads((files / "project.json").read_text())
            clip = project["song"]["patterns"][0]["clips"][0]
            assert files / clip["file"] == takes[0]
            side = json.loads(takes[0].with_suffix(".json").read_text())
            assert side["sources"] == "input"
            assert side["frames"] >= 48000
            print("Virtual input → take → tracker clip", side["frames"], "frames, gaps", side["input_gap_frames"])
        except Exception:
            print((root / "graph.log").read_text()[-1800:])
            import re
            print(re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", capture)[-1100:].decode(errors="ignore"))
            raise
        finally:
            for proc in reversed(procs):
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()


if __name__ == "__main__":
    if len(sys.argv) == 2:
        with tempfile.TemporaryDirectory(prefix="ion-graph-") as tmp:
            env = {"PATH": os.environ["PATH"], "LANG": "C.UTF-8", "GIO_USE_VFS":"local", "HOME": tmp, "TERM": "xterm-256color",
                   "XDG_RUNTIME_DIR": tmp, "PIPEWIRE_RUNTIME_DIR": tmp, "XDG_CONFIG_HOME": tmp + "/config",
                   "ION_STUDIO_HOME": tmp + "/studio"}
            sys.exit(subprocess.call(["dbus-run-session", "--", sys.executable, __file__, tmp,
                                      str(Path(sys.argv[1]).resolve())], env=env))
    if len(sys.argv) == 3:
        scenario(Path(sys.argv[1]), Path(sys.argv[2]))
