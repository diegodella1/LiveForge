#!/usr/bin/env python3
"""Measure the guest and Program mixes while muting and removing input feeds."""
import argparse
from array import array
import json
import os
from pathlib import Path
from statistics import median
import subprocess

from verify_av import run
from verify_input_audio import recording_pcm, tone, tone_levels, tone_spectrum


FREQUENCIES = (600, 850, 1100, 1350)


def capture_levels(file, second):
    output = run("ffmpeg", "-v", "error", "-f", "s16le", "-ar", "48000", "-ac", "2",
                 "-ss", str(second), "-i", str(file), "-t", "0.2", "-ac", "1", "-f", "s16le", "-",
                 stdout=subprocess.PIPE).stdout
    assert len(output) == 9600 * 2, (file, second, len(output))
    samples = array("h", output)
    # Each tone has an integer number of cycles in 20 ms. A timing slip can
    # invert the phase halfway through the capture and cancel the full-window
    # measurement even though the tone is present on both sides of the slip.
    slices = [tuple(amplitude for amplitude, _ in tone_spectrum(samples[start:start + 960], FREQUENCIES))
              for start in range(0, len(samples), 960)]
    return [max(whole, median(levels)) for whole, levels in zip(tone_levels(output, FREQUENCIES), zip(*slices))]


def check_levels(values, audible):
    for i, value in enumerate(values):
        if i in audible:
            assert value > 400, (values, audible)
        else:
            assert value < 50, (values, audible)


def program_report(directory):
    file = directory / "program-00000.mkv"
    report = {"frequencies_hz": FREQUENCIES, "window_seconds": 0.2, "slice_seconds": 0.02, "windows": []}
    for second in (0.8, 4.8):
        pcm = recording_pcm(file, second)
        samples = array("h", pcm)
        slices = []
        # Each selected tone completes an integer number of cycles in 20 ms.
        # Keep the existing 200 ms level check and record phase changes inside it.
        for start in range(0, len(samples), 960):
            window = samples[start:start + 960]
            amplitude, phase = zip(*tone_spectrum(window, FREQUENCIES))
            slices.append({"seconds_since_audio_start": round(second + start / 48000, 2),
                           "amplitudes": amplitude, "phase_degrees": phase})
        report["windows"].append({"seconds_since_audio_start": second, "amplitudes": tone_levels(pcm, FREQUENCIES),
                                  "slices": slices})
    (directory / "program-audio.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return [window["amplitudes"] for window in report["windows"]]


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
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    log = directory / "routing.log"
    try:
        with log.open("wb") as output:
            run(str(binary.resolve()), "--guest-returns-test", str(directory), *args, env=env, timeout=30,
                stdout=output, stderr=subprocess.STDOUT)
    finally:
        print(log.read_text(encoding="utf-8", errors="replace"), end="")

    before, after = program_report(directory)

    every_source = set(range(4))
    check_levels(capture_levels(directory / "self-only.pcm", 0.2), set())
    for guest in range(4):
        output = directory / f"guest-{guest}.pcm"
        exclusions = {guest, 2} if guest == 3 else {guest}
        check_levels(capture_levels(output, 1.2), every_source - exclusions)
        live_exclusions = exclusions | ({0} if guest == 1 else set())
        check_levels(capture_levels(output, 3.2), every_source - live_exclusions - {1})
        if guest in (2, 3):
            assert 3.7 < output.stat().st_size / (48000 * 4) < 4.3, output.stat().st_size
        else:
            check_levels(capture_levels(output, 5.2), every_source - {guest, 1, 2})
    check_levels(before, every_source)
    check_levels(after, every_source - {1, 2})
    print("PASS four simultaneous mix-minus outputs, live screen-share audio exclusion, Program recording, mute and removal isolation")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
