#!/usr/bin/env python3
"""Inspect an uninterrupted Program recording with three independent graphics."""

import argparse
from itertools import groupby
import json
import os
from pathlib import Path
import struct
import subprocess
import zlib

from verify_av import run


def write_graphic(path):
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data
                + struct.pack(">I", zlib.crc32(name + data)))

    empty = b"\0" * (1 + 640 * 4)
    yellow = b"\0" * (1 + 32 * 4) + b"\xff\xff\0\xff" * 158 + b"\0" * (450 * 4)
    pixels = empty * 32 + yellow * 64 + empty * 264
    path.write_bytes(b"\x89PNG\r\n\x1a\n"
                     + chunk(b"IHDR", struct.pack(">IIBBBBB", 640, 360, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def frame_at(recording, second):
    frame = run(
        "ffmpeg", "-v", "error", "-ss", str(second), "-i", str(recording),
        "-frames:v", "1", "-vf", "scale=640:360", "-pix_fmt", "rgb24",
        "-threads:v", "1", "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout
    assert len(frame) == 640 * 360 * 3, (second, len(frame))
    return frame


def pixel(frame, x, y):
    offset = (y * 640 + x) * 3
    return tuple(frame[offset:offset + 3])


def changed_title(before, after):
    return sum(
        abs(pixel(before, x, y)[0] - pixel(after, x, y)[0]) > 60
        for y in range(287, 319) for x in range(42, 232)
    )


def scoreboard_text_pixels(frame):
    # The exact score glyph positions vary with the platform's default font.
    return sum(
        min(pixel(frame, x, y)) > 175
        for y in range(29, 63) for x in range(488, 570)
    )


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    graphic = directory / "corner.png"
    write_graphic(graphic)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    result = subprocess.run([str(binary.resolve()), "--overlay-test", str(directory / "show.liveforge"),
                             "--record", str(directory / "show.mkv"), "--bank-file", str(graphic)],
                            env=env, timeout=40, capture_output=True)
    (directory / "native.log").write_bytes(result.stdout + result.stderr)
    assert result.returncode == 0, result.stderr.decode(errors="replace")
    recording = directory / "show-00000.mkv"
    opening, preview, edit, hidden, switch, blackout, restored = (
        frame_at(recording, time) for time in (0.8, 2.2, 3.7, 5.1, 6.5, 7.7, 8.8)
    )
    assert changed_title(opening, preview) < 15
    assert changed_title(preview, edit) > 140
    assert changed_title(edit, hidden) < 15 and changed_title(hidden, switch) < 15
    for frame in (opening, preview, edit):
        red, green, blue = pixel(frame, 480, 40)
        assert red > 195 and green > 145 and blue < 175, (red, green, blue)
        assert scoreboard_text_pixels(frame) > 12
    for frame in (opening, preview, edit, hidden, switch, restored):
        red, green, blue = pixel(frame, 460, 253)
        assert red > 195 and green > 195 and blue < 80, (red, green, blue)
    assert scoreboard_text_pixels(hidden) == 0 and pixel(hidden, 480, 40)[1] < 50
    assert max(pixel(hidden, 70, 60)) > 150 and max(pixel(switch, 70, 60)) < 12
    assert max(blackout) < 16
    assert changed_title(switch, restored) < 15
    data = json.loads(run(
        "ffprobe", "-v", "error", "-show_packets", "-show_entries", "packet=pts_time,codec_type",
        "-of", "json", str(recording), stdout=subprocess.PIPE,
    ).stdout)
    for kind in ("video", "audio"):
        points = sorted(float(packet["pts_time"]) for packet in data["packets"] if packet["codec_type"] == kind)
        assert points[-1] - points[0] >= 8.8, (kind, points[0], points[-1])
        gap = max(after - before for before, after in zip(points, points[1:]))
        assert gap < 0.20, (kind, gap)
    assert len(list(directory.glob("show-*.mkv"))) == 1
    print("PASS three independent graphics, preview isolation, title update, removal, cut and blackout in one recording")


def verify_telestrator(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    graphic = directory / "corner.png"
    write_graphic(graphic)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    with (directory / "native.log").open("wb") as log:
        run(str(binary.resolve()), "--telestrator-test", "--bank-file", str(graphic),
            "--record", str(directory / "drawing.mkv"), env=env, timeout=30,
            stdout=log, stderr=subprocess.STDOUT)
    footage = run(
        "ffmpeg", "-v", "error", "-i", str(directory / "drawing-00000.mkv"),
        "-vf", "fps=8,scale=640:360", "-pix_fmt", "rgb24", "-threads:v", "1",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout
    frame_size = 640 * 360 * 3
    assert len(footage) % frame_size == 0
    states = []
    widths = []
    for offset in range(0, len(footage), frame_size):
        frame = footage[offset:offset + frame_size]
        corner = pixel(frame, 70, 56)
        assert min(corner[:2]) > 175 and corner[2] < 65, corner
        left, center, dot = (pixel(frame, *point) for point in ((265, 180), (320, 180), (141, 237)))
        state = (left[0] > 175, center[0] > 175, dot[1] > 160)
        states.append(state)
        if all(state):
            widths.append(sum(pixel(frame, 265, row)[0] > 175 for row in range(165, 196)))
    stable = [state for state, group in groupby(states) if len(list(group)) >= 2]
    blank = (False, False, False)
    drawn = (True, True, True)
    erased = (True, False, True)
    assert stable == [blank, drawn, erased, blank, erased, blank], (stable, states)
    assert widths and all(6 <= width <= 12 for width in widths), widths
    print("PASS independent Program drawing, color and width, eraser, hide, restore and clear")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--telestrator-only", action="store_true")
    args = parser.parse_args()
    check = verify_telestrator if args.telestrator_only else verify
    check(args.binary, args.directory.resolve())
