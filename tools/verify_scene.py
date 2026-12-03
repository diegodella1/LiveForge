#!/usr/bin/env python3
"""Inspect the recorded composition and verify the on-air editing lock."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from verify_av import run


def frame(file, seconds):
    return run(
        "ffmpeg", "-v", "error", "-ss", str(seconds), "-i", str(file),
        "-frames:v", "1", "-vf", "scale=320:180", "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout


def sample(image, x, y):
    start = (y * 320 + x) * 3
    pixel = tuple(image[start:start + 3])
    assert len(pixel) == 3
    return pixel


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "inset.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-c:v", "libx264", "-t", "7", str(clip))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    project = directory / "scene.lfproject"
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "program.mkv"),
        "--clip", str(clip), "--scene-test", str(project), env=env, timeout=28)
    recording = directory / "program-00000.mkv"
    before = frame(recording, .55)
    after = frame(recording, 5)
    assert min(sample(before, 40, 40)) > 190, "Program failed to hold the previous input before Take"
    assert max(sample(after, 40, 40)) < 15, "Inset covered the background"
    inset = sample(after, 250, 130)
    assert 160 < inset[0] < 215 and inset[1] < 25 and 160 < inset[2] < 215, inset
    saved = json.loads(project.read_text())
    assert saved["scene"] == {
        "background": 1, "inset": 2, "size": 40, "horizontal": 90,
        "vertical": 90, "opacity": 75,
    }, saved
    print("PASS recorded PiP placement and opacity, Preview isolation, and Program edit lock")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
