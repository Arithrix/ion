"""Navigate the tracker map and audition an exact row range without writing notes."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

from terminal_test import Terminal


def exercise(build, root):
    env = dict(os.environ, HOME=str(root), ION_STUDIO_HOME=str(root), TERM="xterm-256color", LANG="C.UTF-8")
    wave_path = root / "Blank.wav"
    with wave.open(str(wave_path), "wb") as w:
        w.setparams((1,2,48000,0,"NONE",""))
        w.writeframes(bytes(2400))
    clip = {"track":1,"row":9.5,"file":str(wave_path),"length":4}
    source = {"setup":"loft","song":{"patterns":[{"id":"01","rows":32,"clips":[clip]}],
              "clips":[{**clip,"row":21.25}], "order":[{"pattern":"01","transpose":1,"repeat":2}]},
              "ops":[{"op":"cell","pattern":"01","track":1,"row":18,"chord":{"symbol":"Dbmaj9(#11)/Ab","rows":6}},
                     {"op":"cell","pattern":"01","track":1,"row":27,"items":[{"note":-1}]}]}
    created = subprocess.run([str(build/"ion-song"),"--compact","new","Map","-"],env=env,input=json.dumps(source),
                             text=True,capture_output=True,timeout=30,check=True)
    file = Path(json.loads(created.stdout)["path"])
    before = file.read_bytes()
    cmd=[str(build/"ion"),"--silent","--no-midi","--project"]
    t = Terminal(cmd+["Map"],env,80,24)
    def send(key,label=None):
        t.send(key,.15)
        if label:
            t.expect(label,6)
    f3, f4 = b"\x1bOR",b"\x1bOS"
    try:
        t.expect("TRACKER")
        send(f4,"Pattern activity")
        send("}","009/32")
        send("}","018/32")
        send(f3,"Hear all strips · row 018")
        send(b"\x1b[B","Attack at 018")
        send(";","Gate marks hidden")
        send(";","Written gates")
        send("'","Gate from")
        t.expect("018/32")
        send("}","021/32")
        send("}","027/32")
        send("}","009/32")
        send("{","027/32")
        send("b")
        send(b"\x1b[B")
        send(f3,"Hear all strips · rows 027–028")
        send(b"\x1b")
        send(b"\x1b[21~","MIDI sync armed")
        send(f3,"disengage MIDI sync")
        send(b"\x1b[21~","Internal transport")
        send(f4,"F4 shows")
        send("q")
        assert t.process.wait(7)==0
    finally:
        t.close()
    assert before == file.read_bytes()
    print("Map, event navigation, row and block audition, external clock protection and unchanged project passed")
    t = Terminal(cmd+["Fresh"],env,112,32)
    try:
        t.expect("Start here")
        t.expect("Choose instrument")
        t.expect("Studio setups")
        t.expect("Try chords")
        send("i","STUDIO SETUPS")
        send(b"\x1b","Start here")
        t.resize(80,24)
        t.expect("e Instrument")
        t.expect("i Setups")
        send("q")
        assert t.process.wait(7)==0
    finally:
        t.close()
    print("New session setup and compact toolbar passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(sys.argv[1]).resolve(),Path(tmp))
