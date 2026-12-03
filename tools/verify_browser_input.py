#!/usr/bin/env python3
"""Record a saved HTML input with an independent transparent foreground."""

import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import time

from verify_scene import frame, sample


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    page = directory / "source.html"
    page.write_text("""<!doctype html><meta charset="utf-8">
<style>
div { position: absolute; inset: 22% 12% 22% 60%; background: #f00080; }
</style><div></div>""")
    project = directory / "browser.lfproject"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    with subprocess.Popen([
        str(binary.resolve()), "--smoke", "10", "--record", str(directory / "program.mkv"),
        "--browser-source", str(page), "--browser-project", str(project),
    ], env=env) as app:
        try:
            time.sleep(6.5)
            workers = []
            for pid in Path(f"/proc/{app.pid}/task/{app.pid}/children").read_text().split():
                try:
                    arguments = Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")
                except FileNotFoundError:
                    continue
                if arguments[-2:-1] == [os.fsencode(page)]:
                    workers.append(int(pid))
            assert len(workers) == 1, workers
            os.kill(workers[0], signal.SIGTERM)
            assert app.wait(timeout=15) == 0
        finally:
            if app.poll() is None:
                app.kill()
    document = json.loads(project.read_text())
    entry = document["inputs"][0]
    assert (entry["kind"], entry["path"], entry["loaded"]) == ("web", "source.html", True)
    assert document["extraLayers"][0]["inputId"] == entry["id"]
    recording = directory / "program-00000.mkv"
    before = frame(recording, 2)
    on_air = frame(recording, 5.4)
    recovered = frame(recording, 8)
    assert all(abs(a - b) <= 15 for a, b in zip(sample(before, 35, 75), sample(on_air, 35, 75))), (
        "HTML obscured the transparent area"
    )
    red, green, blue = sample(on_air, 220, 75)
    assert red > 190 and green < 35 and 80 < blue < 165, (red, green, blue)
    after = sample(recovered, 220, 75)
    assert after[0] > 225 and after[1] < 25 and after[2] > 220, ("Failed layer covered the scene", after)
    print("PASS local HTML input, project round trip, transparent layer, and recording after worker loss")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
