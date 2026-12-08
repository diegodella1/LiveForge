#!/usr/bin/env python3
"""Record the installed HTML templates over a known Program background."""
import argparse
import json
from pathlib import Path
import subprocess

from verify_av import pixel, run
from verify_playlist import fixture, media_environment


WIDTH, HEIGHT = 480, 270
CAPTURE_SECONDS = 18
SAMPLE_START = 10
BACKGROUND_POINTS = ((30, 65), (450, 65), (30, 195), (450, 195), (240, 135))
TEMPLATES = {
    # Expected area in the downscaled recording, including room for font differences.
    "lower-third": ((15, 199, 215, 257), True),
    "ticker": ((15, 216, 465, 259), True),
    "clock": ((315, 12, 465, 64), True),
    "scoreboard": ((15, 12, 245, 64), False),
}


def record(binary, directory, background, name, graphic, environment):
    trace = directory / f"{name}.log"
    try:
        with trace.open("wb") as log:
            run(str(binary), "--smoke", str(CAPTURE_SECONDS), "--clip", str(background), "--overlay", str(graphic),
                "--record", str(directory / f"{name}.mkv"), env=environment,
                stdout=log, stderr=subprocess.STDOUT, timeout=CAPTURE_SECONDS + 25)
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        print(trace.read_text(encoding="utf-8", errors="replace"), end="", flush=True)
        raise
    return directory / f"{name}-00000.mkv"


def reduced_motion(binary, directory, background, environment):
    graphic = directory / "motion-preference.html"
    graphic.write_text("""<!doctype html><meta charset="utf-8">
<style>
html { background: blue; }
@media (prefers-reduced-motion: reduce) { html { background: lime; } }
</style>
""", encoding="utf-8")
    recording = record(binary, directory, background, "motion-preference", graphic, environment)
    color = pixel(recording, CAPTURE_SECONDS - 2)
    if len(color) == 3 and color[0] < 65:
        if color[1] > 180 and color[2] < 65:
            return True
        if color[2] > 180 and color[1] < 65:
            return False
    raise RuntimeError(f"The browser motion preference could not be read from the recording: {list(color)}")


def measure(recording, region):
    data = run(
        "ffmpeg", "-v", "error", "-ss", str(SAMPLE_START), "-i", str(recording),
        "-t", str(CAPTURE_SECONDS - SAMPLE_START - 0.5),
        "-an", "-vf", f"fps=4,scale={WIDTH}:{HEIGHT}", "-threads", "1",
        "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout
    stride = WIDTH * HEIGHT * 3
    if not data or len(data) % stride:
        raise RuntimeError(f"{recording.name} has no complete samples")
    x1, y1, x2, y2 = region
    graphic_frames = []
    for start in range(0, len(data), stride):
        frame = memoryview(data)[start:start + stride]
        for x, y in BACKGROUND_POINTS:
            offset = (y * WIDTH + x) * 3
            red, green, blue = frame[offset:offset + 3]
            if red < 180 or green > 55 or blue < 180:
                raise RuntimeError(f"{recording.name} obscured the background at {(x, y)}")
        # The magenta background has little green. Green and white graphics add it.
        patch = b"".join(frame[(y * WIDTH + x1) * 3 + 1:(y * WIDTH + x2) * 3:3].tobytes()
                         for y in range(y1, y2))
        if sum(value > 110 for value in patch) >= 32:
            graphic_frames.append(patch)
    largest_change = max(
        (sum(abs(left - right) > 32 for left, right in zip(first, second))
         for first, second in zip(graphic_frames, graphic_frames[1:])),
        default=0,
    )
    return {"samples": len(data) // stride, "visible_samples": len(graphic_frames),
            "largest_changed_pixels": largest_change}


def verify(binary, graphics, directory, runtime_path=None, qt_platform="offscreen"):
    directory.mkdir(parents=True, exist_ok=False)
    background = fixture(directory, "magenta", sound=False, duration=str(CAPTURE_SECONDS + 3))
    environment = media_environment()
    environment.update(QT_QPA_PLATFORM=qt_platform, QT_FORCE_STDERR_LOGGING="1")
    if runtime_path is not None:
        environment["PATH"] = runtime_path
    ticker_reduce = reduced_motion(binary, directory, background, environment)
    print(f"Browser reduced motion: {'on' if ticker_reduce else 'off'}", flush=True)
    report = {}
    for name, (region, animated) in TEMPLATES.items():
        graphic = graphics / f"{name}.html"
        if not graphic.is_file():
            raise FileNotFoundError(graphic)
        result = measure(record(binary, directory, background, name, graphic, environment), region)
        if name == "ticker":
            result["prefers_reduced_motion"] = ticker_reduce
            animated = not ticker_reduce
        report[name] = result
        (directory / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        if result["visible_samples"] < 6 or (result["largest_changed_pixels"] >= 14) != animated:
            raise RuntimeError(f"Unexpected visibility or motion in {name}: {result}")
        print(f"PASS {name}: {'animated' if animated else 'static'}, transparent outside the graphic", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("graphics", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--runtime-path", help="Set PATH for LiveForge only, leaving FFmpeg on the test PATH.")
    parser.add_argument("--qt-platform", default="offscreen", help="Select the Qt platform bundled with LiveForge.")
    args = parser.parse_args()
    verify(args.binary.resolve(), args.graphics.resolve(), args.directory.resolve(), args.runtime_path, args.qt_platform)
