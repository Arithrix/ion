"""Capture real FTXUI truecolor frames for the manual. No sound devices required."""
import argparse
from html import escape
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unicodedata

from terminal_test import Terminal

COLS, ROWS = 112, 32
FG, BG = "#d8dee9", "#0f1218"
SGR = re.compile(r"\x1b\[([0-9;?]*)[a-zA-Z]")
PROJECT = "Glass"
EXAMPLES = Path(__file__).resolve().parents[1] / "examples"


def frame(data, title, rows):
    """Decode FTXUI's full-frame, truecolor SGR runs. Retain exact cell positions."""
    fg, bg, bold = FG, BG, False
    dx, dy = 9, 18
    width, height = (COLS+2)*dx, (rows+1)*dy
    content = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}"'
        ' role="img" xml:space="preserve">',
        f'<title>{escape(title)}</title>',
        f'<rect width="{width}" height="{height}" fill="{BG}"/>',
        '<g font-family="DejaVu Sans Mono, Liberation Mono, monospace" font-size="15">',
    ]
    lines = data.decode("utf-8").replace("\r", "").split("\n")
    assert len(lines) == rows, (len(lines), title)
    for y, row in enumerate(lines):
        col, start = 0, 0
        for token in SGR.finditer(row + "\x1b[0m"):
            part = row[start:token.start()]
            if part:
                size = sum(0 if unicodedata.combining(c) else 2 if unicodedata.east_asian_width(c) in "FW" else 1
                           for c in part)
                x = (col+1)*dx
                top = y*dy+dy//2
                if bg != BG:
                    content.append(f'<rect x="{x}" y="{top}" width="{size*dx}" height="{dy}" fill="{bg}"/>')
                if part.strip():
                    weight = ' font-weight="bold"' if bold else ""
                    content.append(f'<text x="{x}" y="{top+14}" fill="{fg}"{weight} textLength="{size*dx}" '
                                   f'lengthAdjust="spacingAndGlyphs">{escape(part)}</text>')
                col += size
            start = token.end()
            if token[0][-1] != "m":
                continue
            codes = [int(n) for n in (token[1] or "0").split(";")]
            if codes == [0]:
                fg, bg, bold = FG, BG, False
            elif codes in ([1], [22]):
                bold = codes == [1]
            elif codes == [39]:
                fg = FG
            elif codes == [49]:
                bg = BG
            elif codes[:2] == [38,2]:
                fg = "#%02x%02x%02x" % tuple(codes[2:])
            elif codes[:2] == [48,2]:
                bg = "#%02x%02x%02x" % tuple(codes[2:])
            else:
                raise ValueError(f"Unexpected SGR in {title}: {codes}")
        assert col == COLS, (y, col, SGR.sub("", row))
    content.extend(["</g>", "</svg>"])
    return "\n".join(content) + "\n"


def capture(build, output, home):
    env = dict(os.environ, LANG="C.UTF-8", LC_ALL="C.UTF-8", TERM="xterm-256color", COLORTERM="truecolor",
               ION_HOME=str(home), HOME=str(home))
    env.pop("NO_COLOR", None)

    def cli(cmd, *args, edit):
        run = subprocess.run([str(build / "ion-song"), "--compact", cmd, PROJECT, *args], env=env,
                             input=json.dumps(edit), capture_output=True, text=True, timeout=30)
        if run.returncode:
            raise RuntimeError(run.stderr)
        return json.loads(run.stdout)

    cli("new", "-", edit=json.loads((EXAMPLES / "first-loop.json").read_text(encoding="utf-8")))
    subprocess.run([sys.executable, "-B", str(EXAMPLES / "offer_sections.py"), PROJECT, "--propose"],
                   env=dict(env, ION_SONG=str(build / "ion-song")), stdout=subprocess.DEVNULL,
                   check=True, timeout=40)
    for args in (["new", "After Rain", str(EXAMPLES / "song.json")], ["balance", "After Rain", "--loud", "-14"]):
        subprocess.run([str(build / "ion-song"), *args], env=env, stdout=subprocess.DEVNULL, check=True, timeout=90)
    output.mkdir(parents=True, exist_ok=True)

    def take(key, title, screen, keys=(), rows=ROWS, project=PROJECT):
        term = Terminal([str(build / "ion"), "--project", project, "--screen", screen, "--silent", "--no-midi"],
                        env, COLS, rows)
        try:
            term.expect(project)
            term.pump(.15)
            for item in keys:
                term.send(item)
                if item == "a" and screen == "export":
                    term.expect("Analysis complete", 15)
            term.pump(.17)
            runs = term.buffer.split(b"\x00")[:-1]
            complete = [item for item in runs if item.count(b"\n") == rows-1]
            if not complete:
                raise RuntimeError(f"No complete frame for {key}")
            svg = frame(complete[-1], title, rows)
            (output / (key + ".svg")).write_text(svg, encoding="utf-8")
            plain = SGR.sub("", complete[-1].decode().replace("\r", "")).split("\n")
            print(f"{key:<12} {plain[1][:40]} {len(svg)} bytes", flush=True)
        finally:
            term.close()

    take("song", "A whole song seen from above: sections, and what every track plays", "arrange", ("H",), 27, "After Rain")
    take("drop", "The tracker in the drop: drums by name, bass, chords and a lead", "tracker", (">", ">", b"\x1bOS"), 30, "After Rain")
    take("tracks", "The tracks of a song with their instruments, levels and channel", "tracks", (), 24, "After Rain")
    take("instruments", "Instrument picker with Sampler and Drum Sampler", "tracker", ("e", "s"), 25, "Workshop")
    take("tracker", "Tracker with the selected strip, note stack and pattern activity", "tracker", (b"\x1bOS",), 27)
    take("choices", "Try a chord by ear and inspect its individual notes", "chords", ("w", "t", "t", "t"))
    take("parts", "Divide the draft between three instruments", "chords", ("Q", "3"), 25)
    take("scenes", "Build sections from the layers of one loop", "arrange", ("f",), 25)
    take("curve", "An editable automation curve", "automation", rows=27)
    take("mixer", "Faders, pan, equalization, sends and group routing", "mixer", rows=30)
    take("profile", "Measured sample peak and RMS across the mixdown", "export", ("a", "h"), 28)
    take("inbox", "Review an arrangement proposal alongside the original loop", "tracker", (b"\x10",), 25)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="studio-gallery-") as folder:
        capture(args.build.resolve(), args.output, Path(folder))
