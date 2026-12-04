#!/usr/bin/env python3
"""Verify real Program output for playlist order, fallbacks, and project persistence."""
import argparse
from array import array
import json
import os
from pathlib import Path
import subprocess

from verify_av import run


def fixture(directory, color, sound, duration="1.8", name=None):
    path = directory / ((name or color) + ".mp4")
    command = ["ffmpeg", "-v", "error", "-f", "lavfi", "-i",
               f"color={color}:s=640x360:r=30"]
    if sound:
        command += ["-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000", "-c:a", "aac"]
    run(*command, "-c:v", "libx264", "-t", duration, str(path))
    return path


def classes(recording):
    data = run(
        "ffmpeg", "-v", "error", "-i", str(recording), "-vf", "fps=10,scale=1:1",
        "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout
    assert len(data) % 3 == 0
    result = []
    for r, g, b in zip(data[::3], data[1::3], data[2::3]):
        if r > 180 and g < 35 and b < 35:
            result.append("red")
        elif b > 180 and g < 35 and r < 35:
            result.append("blue")
        elif g > 180 and r < 35 and b < 35:
            result.append("lime")
        elif max(r, g, b) < 15:
            result.append("black")
        else:
            result.append("unknown")
    return result


def record(binary, directory, name, clips, *options):
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    args = [str(binary.resolve()), "--smoke", "8", "--record", str(directory / (name + ".mkv"))]
    for clip in clips:
        args += ["--playlist-clip", str(clip)]
    run(*args, *options, env=env, timeout=28)
    return directory / (name + "-00000.mkv")


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    red = fixture(directory, "red", sound=False)
    blue = fixture(directory, "blue", sound=True)
    missing = directory / "missing.mp4"
    corrupt = directory / "corrupt.mp4"
    corrupt.write_text("invalid clip")
    project = directory / "playlist.lfproject"
    ordered = record(binary, directory, "ordered", [red, missing, corrupt, blue],
                     "--playlist-project", str(project))
    frames = classes(ordered)
    assert frames.count("red") >= 10 and frames.count("blue") >= 10, frames
    assert frames.index("red") < frames.index("blue"), frames
    assert set(frames[-10:]) == {"black"}, frames
    audio = run(
        "ffmpeg", "-v", "error", "-i", str(ordered), "-ss", str(frames.index("blue") / 10 + 0.3),
        "-vn", "-t", "0.45", "-ac", "1", "-f", "s16le", "-",
        stdout=subprocess.PIPE,
    ).stdout
    assert max(abs(sample) for sample in array("h", audio)) > 200, "Missing audio in blue clip"
    saved = json.loads(project.read_text())
    assert saved["playlist"] == [path.name for path in (red, missing, corrupt, blue)], saved
    assert not saved["playlistRepeat"], saved
    repeated = classes(record(binary, directory, "repeat", [red, blue], "--playlist-repeat"))
    first_blue = repeated.index("blue")
    second_red = repeated.index("red", first_blue)
    assert repeated.index("blue", second_red) > second_red, repeated
    unavailable = classes(record(binary, directory, "unavailable", [missing, corrupt], "--playlist-repeat"))
    assert len(unavailable) >= 60 and set(unavailable) == {"black"}, unavailable
    lime = fixture(directory, "lime", sound=False)
    edited = classes(record(binary, directory, "live-edit", [red, blue, lime], "--playlist-live-edit"))
    assert edited.index("red") < edited.index("lime") < edited.index("blue"), edited
    extended = fixture(directory, "red", sound=False, duration="4.8", name="long-red")
    advanced = classes(record(binary, directory, "next", [extended, missing, blue], "--playlist-next"))
    assert 5 <= advanced.count("red") <= 24 and advanced.count("blue") >= 10, advanced
    assert advanced.index("red") < advanced.index("blue") < 34, advanced
    assert set(advanced[-10:]) == {"black"}, advanced
    print("PASS rehearsal, live edit, manual advance, ordered and repeated playback, fallback and project round trip")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
