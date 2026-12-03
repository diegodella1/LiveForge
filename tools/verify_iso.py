#!/usr/bin/env python3
"""Check that an isolated video survives Program cuts and stops independently."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from verify_av import pixel, run


def inspect(path):
    return json.loads(run(
        "ffprobe", "-v", "error", "-show_entries", "stream=codec_type:format=duration",
        "-of", "json", str(path), stdout=subprocess.PIPE,
    ).stdout)


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "clip.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-c:v", "libx264", "-t", "6", str(clip))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "program.mkv"),
        "--clip", str(clip), "--iso", str(directory / "isolated.mkv"), env=env, timeout=28)
    program = directory / "program-00000.mkv"
    isolated = directory / "isolated-00000.mkv"
    main = inspect(program)
    iso = inspect(isolated)
    assert float(main["format"]["duration"]) >= 6.5, main
    assert 2 <= float(iso["format"]["duration"]) <= 4.5, iso
    assert {entry["codec_type"] for entry in main["streams"]} == {"video", "audio"}, main
    assert [entry["codec_type"] for entry in iso["streams"]] == ["video"], iso
    red, green, blue = pixel(isolated, 2)
    assert red > 190 and blue > 190 and green < 30, (red, green, blue)
    late = pixel(program, 6)
    assert len(late) == 3 and max(late) < 12, late
    print("PASS independent ISO video and Program recording")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
