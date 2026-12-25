#!/usr/bin/env python3
"""An agent example. Build an editable arrangement from a saved loop, with optional inbox delivery."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys


def launcher():
    root = Path(__file__).resolve().parents[1]
    if os.environ.get("ION_STUDIO_SONG"):
        return [os.environ["ION_STUDIO_SONG"]]
    bundled = root.parent.parent / "bin" / "ion-song"
    if root.parent.name == "source" and bundled.is_file():
        return [str(bundled)]
    if root.parent.name == "doc" and root.parent.parent.name == "share":
        installed = root.parent.parent.parent / "bin" / "ion-song"
        if installed.is_file():
            return [str(installed)]
    return [str(root / "run"), "song"]


def offer(project, order, occurrence, submit, command=None, env=None):
    cli = command or launcher()

    def call(action, *options, edit=None):
        # Keep project data out of shell commands and pass the exact same
        # revision-bound edit to the preview, measurement and proposal.
        result = subprocess.run([*cli, "--compact", action, project, *options],
                                input=None if edit is None else json.dumps(edit), env=env,
                                text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stderr.strip())
        return json.loads(result.stdout)

    session = call("inspect")
    sequence = session["order"]
    if not 0 <= order < len(sequence) or not 0 <= occurrence < sequence[order]["repeat"]:
        raise ValueError("Choose an order and occurrence from the saved project")
    patterns = {p["id"]: p for p in session["patterns"]}
    source = patterns[sequence[order]["pattern"]]
    tracks = source["tracks"]
    if len(tracks) < 2:
        raise ValueError("This example needs at least two layers in the source pattern")
    items = [{"label": "Open", "tracks": tracks[:1]}]
    if len(tracks) > 2:
        items.append({"label": "Lift", "tracks": tracks[:-1]})
    items.extend([{"label": "Full"}, {"label": "Close", "tracks": tracks[-1:]}])
    edit = {"revision": session["revision"], "ops": [
        {"op": "scenes", "order": order, "occurrence": occurrence, "ripple": True, "items": items}
    ]}
    checked = call("apply", "-", "--dry-run", edit=edit)
    findings = call("doctor", "--edit", "-", edit=edit)
    first = sum(patterns[s["pattern"]]["rows"] * s["repeat"] for s in sequence[:order])
    first += occurrence * source["rows"]
    stop = first + len(items) * source["rows"]
    meters = call("analyze", "--edit", "-", "--from", str(first), "--end", str(stop), "--profile", "12", edit=edit)
    result = {"project": project, "source": source["id"], "edit": edit,
              "song_rows": checked["rows"], "changed_range": [first, stop], "doctor": findings["counts"],
              "integrated_lufs": meters["integrated_lufs"], "estimated_dbtp": meters["estimated_dbtp"],
              "warnings": checked["warnings"] + meters["warnings"], "submitted": False}
    if submit:
        if findings["counts"]["error"] or meters["sample_peak_dbfs"] is None:
            raise ValueError("Fix project errors or a silent preview before proposing this edit")
        message = "Compare the layers in rows " + str(first) + " to " + str(stop - 1) + ". Each section is independent."
        reply = call("propose", "Build sections from the loop", "-", "--message", message, edit=edit)
        result.update(proposal=reply["proposal"]["id"], submitted=reply["submitted"])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", help="Saved project, for example Glass")
    parser.add_argument("--order", type=int, default=0, help="Source order index, starting at zero")
    parser.add_argument("--occurrence", type=int, default=0, help="Repetition to expand, starting at zero")
    parser.add_argument("--propose", action="store_true", help="Put the checked change in the player's local inbox")
    args = parser.parse_args()
    try:
        result = offer(args.project, args.order, args.occurrence, args.propose)
    except (ValueError, RuntimeError, OSError) as error:
        print(error, file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
