#!/usr/bin/env python3
"""Verify the project library and a transparent image layer in a recording."""
import argparse
import json
import os
from pathlib import Path

from verify_av import run
from verify_scene import frame, sample


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    red = directory / "background.mp4"
    before = directory / "original.png"
    after = directory / "relinked.png"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:s=640x360:r=30",
        "-t", "9", "-c:v", "libx264", str(red))
    for path, green, blue in ((before, 0, 255), (after, 255, 0)):
        pattern = f"nullsrc=s=640x360:r=1,format=rgba,geq=r=0:g={green}:b={blue}:a='if(lt(X,W/2),0,255)'"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", pattern, "-frames:v", "1",
            "-threads", "1", str(path))

    project = directory / "library.lfproject"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "program.mkv"),
        "--clip", str(red), "--library-test", str(project),
        "--library-image", str(before), "--library-image", str(after), env=env, timeout=30)
    document = json.loads(project.read_text())
    entries = document["inputs"]
    image = entries[0]
    assert (image["name"], image["path"], image["kind"], image["loaded"]) == (
        "Studio graphic", "relinked.png", "image", True,
    ), image
    assert len(entries) == len({entry["id"] for entry in entries}) == 6
    assert sum(entry["loaded"] for entry in entries) == 2
    assert document["extraLayers"][0]["inputId"] == image["id"]
    recording = directory / "program-00000.mkv"
    old_program = sample(frame(recording, 1.5), 240, 90)
    assert old_program[0] > 175 and max(old_program[1:]) < 35, old_program
    for second in (4.2, 6.2):
        picture = frame(recording, second)
        background = sample(picture, 80, 90)
        foreground = sample(picture, 240, 90)
        assert background[0] > 175 and max(background[1:]) < 35, ("transparent area", background)
        assert foreground[1] > 175 and max(foreground[0], foreground[2]) < 35, ("image layer", foreground)
    print("PASS add, rename, duplicate, reorder, relink, load/unload, remove, reopen, and transparent image on Program")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
