#!/usr/bin/env python3
"""Verify real Program output for playlist order, fallbacks, and project persistence."""
import argparse
from array import array
import json
import os
from pathlib import Path
import subprocess

from verify_av import run
from verify_input_audio import levels, tone_levels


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


def trim_fixture(directory):
    path = directory / "trim.mp4"
    inputs = []
    for color, seconds, frequency in (("red", "1.4", 600), ("lime", "2.9", 1000), ("red", "1.5", 1300)):
        inputs += ["-f", "lavfi", "-i", f"color={color}:s=640x360:r=30:d={seconds}", "-f", "lavfi",
                   "-i", f"sine=frequency={frequency}:sample_rate=48000:duration={seconds}"]
    run("ffmpeg", "-v", "error", *inputs, "-filter_complex",
        "[0:v][1:a][2:v][3:a][4:v][5:a]concat=n=3:v=1:a=1[v][a]", "-map", "[v]", "-map", "[a]",
        "-c:v", "libx264", "-c:a", "aac", str(path))
    return path


def check_trim_audio(recording, next_frame):
    pcm = run("ffmpeg", "-v", "error", "-i", str(recording), "-vn", "-af", "aresample=async=1:first_pts=0",
              "-ar", "48000", "-ac", "1", "-f", "s16le", "-", stdout=subprocess.PIPE).stdout
    bytes_per_frame = 48000 * 2 // 10
    for frame in range(next_frame):
        start = bytes_per_frame * frame
        values = tone_levels(pcm[start:start + 2 * bytes_per_frame], (600, 1300))
        assert max(values) < 120, (frame, values)


def record(binary, directory, name, clips, *options):
    args = [str(binary.resolve()), "--smoke", "8", "--record", str(directory / (name + ".mkv"))]
    for clip in clips:
        args += ["--playlist-clip", str(clip)]
    run(*args, *options, env=media_environment(), timeout=28)
    return directory / (name + "-00000.mkv")


def media_environment():
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    return env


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
    assert saved["schemaVersion"] == 1, saved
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
    source = trim_fixture(directory)
    trim_project = directory / "trimmed.lfproject"
    trimmed = record(binary, directory, "trimmed", [source, blue],
                     "--playlist-trim", "--playlist-project", str(trim_project))
    frames = classes(trimmed)
    assert "red" not in frames and 21 <= frames.count("lime") <= 26, frames
    assert frames.index("lime") < frames.index("blue"), frames
    assert set(frames[-10:]) == {"black"}, frames
    first, middle, last = levels(trimmed, frames.index("lime") / 10 + 0.6, (600, 1000, 1300))
    assert middle > 500 and max(first, last) < 50, (first, middle, last)
    check_trim_audio(trimmed, frames.index("blue"))
    trimmed_project = json.loads(trim_project.read_text())
    assert trimmed_project["schemaVersion"] == 2, trimmed_project
    saved_trim = trimmed_project["playlist"]
    assert saved_trim == [{"path": source.name, "inMs": 1550, "outMs": 3980}, blue.name], saved_trim
    silent = classes(record(binary, directory, "trimmed-video-only", [extended, blue], "--playlist-trim"))
    assert 21 <= silent.count("red") <= 27 and silent.index("red") < silent.index("blue"), silent
    incoming = fixture(directory, "blue", sound=True, duration="2.8", name="preload-first")
    seamless = record(binary, directory, "preload", [incoming, source], "--playlist-preload")
    frames = classes(seamless)
    first_end = len(frames) - 1 - list(reversed(frames)).index("blue")
    second_start = frames.index("lime")
    assert 1 <= second_start - first_end <= 2 and "red" not in frames, frames
    current = levels(seamless, 1.3, (750, 1000))
    upcoming = levels(seamless, second_start / 10 + 0.4, (750, 1000))
    assert current[0] > 500 and current[1] < 50, current
    assert upcoming[0] < 50 and upcoming[1] > 500, upcoming
    timing = [str(binary.resolve()), "--playlist-timing-test"]
    for file in (red, missing, corrupt, incoming):
        timing += ["--playlist-clip", str(file)]
    run(*timing, env=media_environment(), timeout=22)
    return_project = directory / "return.lfproject"
    returned = classes(record(binary, directory, "return", [blue, missing],
                              "--playlist-return", "--playlist-project", str(return_project)))
    assert returned.count("blue") >= 10 and set(returned[-12:]) == {"unknown"}, returned
    assert json.loads(return_project.read_text())["playlistRestoreProgram"] is True
    print("PASS rehearsal, live edit, trim and project reload, manual advance, repeat, fallback, isolated preload, timing and end action")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
