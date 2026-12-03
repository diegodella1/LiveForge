#!/usr/bin/env python3
"""Replace one loaded input with a still, a local page, and a clip."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from verify_av import run


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    video = directory / "red.mp4"
    still = directory / "blue.png"
    page = directory / "green.html"
    corrupt = directory / "broken.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:s=640x360:r=30",
        "-t", "12", "-c:v", "libx264", str(video))
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=blue:s=640x360",
        "-frames:v", "1", "-threads", "1", str(still))
    page.write_text('<style>html{background:#00ee00}</style>')
    corrupt.write_text("file without decodable video")
    project = directory / "switch.lfproject"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    run(str(binary.resolve()), "--source-change-test", str(project), "--record", str(directory / "switch.mkv"),
        *(arg for path in (video, still, page, corrupt) for arg in ("--bank-file", str(path))),
        env=env, timeout=40)
    document = json.loads(project.read_text())
    entry = document["inputs"][0]
    assert (entry["kind"], entry["path"], entry["name"]) == ("web", "green.html", "Changing source"), entry
    assert document["extraLayers"][0]["inputId"] == entry["id"]
    assert document["secondScene"]["scene"]["insetInputId"] == entry["id"]
    frames = run("ffmpeg", "-v", "error", "-i", str(directory / "switch-00000.mkv"), "-an",
                 "-vf", "fps=5,scale=16:16", "-pix_fmt", "rgb24", "-f", "rawvideo", "-",
                 stdout=subprocess.PIPE).stdout
    samples = [frames[offset:offset + 3] for offset in range(408, len(frames), 16 * 16 * 3)]
    colors = set()
    for red, green, blue in samples:
        if blue > 170 and green < 35 and red < 35:
            colors.add("blue")
        if green > 170 and blue < 35 and red < 35:
            colors.add("green")
    assert colors == {"blue", "green"}, "The replaced image and web layer did not both reach Program"
    print("PASS replacements preserve the input identity and both scenes; image and web observed in Program")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
