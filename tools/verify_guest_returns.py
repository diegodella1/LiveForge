#!/usr/bin/env python3
"""Measure the guest and Program mixes while muting and removing input feeds."""
import argparse
import os
from pathlib import Path
import subprocess

from verify_av import run
from verify_input_audio import levels, tone, tone_levels


FREQUENCIES = (600, 850, 1100, 1350)


def capture_levels(file, second):
    output = run("ffmpeg", "-v", "error", "-f", "s16le", "-ar", "48000", "-ac", "2",
                 "-ss", str(second), "-i", str(file), "-t", "0.2", "-ac", "1", "-f", "s16le", "-",
                 stdout=subprocess.PIPE).stdout
    return tone_levels(output, FREQUENCIES)


def check_levels(values, audible):
    for i, value in enumerate(values):
        if i in audible:
            assert value > 400, (values, audible)
        else:
            assert value < 50, (values, audible)


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    colors = ("red", "blue", "lime", "yellow")
    args = []
    for color, frequency in zip(colors, FREQUENCIES):
        file = directory / f"{color}.mp4"
        tone(file, color, frequency)
        args += ["--bank-file", str(file)]
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--guest-returns-test", str(directory), *args, env=env, timeout=30)

    every_source = set(range(4))
    check_levels(capture_levels(directory / "self-only.pcm", 0.2), set())
    for guest in range(4):
        output = directory / f"guest-{guest}.pcm"
        check_levels(capture_levels(output, 1.2), every_source - {guest})
        check_levels(capture_levels(output, 3.2), every_source - {guest, 1})
        if guest == 2:
            assert 3.7 < output.stat().st_size / (48000 * 4) < 4.3, output.stat().st_size
        else:
            check_levels(capture_levels(output, 5.2), every_source - {guest, 1, 2})
    program = directory / "program-00000.mkv"
    check_levels(levels(program, 0.8, FREQUENCIES), every_source)
    check_levels(levels(program, 4.8, FREQUENCIES), every_source - {1, 2})
    print("PASS four simultaneous mix-minus outputs, independent Program recording, mute and removal isolation")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
