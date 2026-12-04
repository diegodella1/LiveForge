#!/usr/bin/env python3
"""Exercise file video/audio and a transparent graphic on Program."""
import argparse
import os
from pathlib import Path
import subprocess

from verify_av import run


def frame(file, seconds):
    return run(
        "ffmpeg", "-v", "error", "-i", str(file), "-ss", str(seconds),
        "-frames:v", "1", "-vf", "scale=320:180", "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip, graphic = directory / "clip.mp4", directory / "graphic.png"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=c=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000",
        "-t", "8", "-c:v", "libx264", "-c:a", "aac", str(clip))
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i",
        "color=c=black@0:s=640x360,format=rgba,drawbox=x=160:y=90:w=320:h=180:color=yellow:t=fill:replace=1",
        "-frames:v", "1", str(graphic))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "media.mkv"),
        "--clip", str(clip), "--overlay", str(graphic), env=env, timeout=28)
    media = directory / "media-00000.mkv"
    image = frame(media, 5)
    for x, y, expected in [(80, 15, (255, 0, 255)), (160, 90, (255, 255, 0))]:
        index = (y * 320 + x) * 3
        rgb = image[index:index + 3]
        assert len(rgb) == 3 and all(abs(a - b) < 20 for a, b in zip(rgb, expected)), rgb
    import array
    pcm = run("ffmpeg", "-v", "error", "-i", str(media), "-ss", "4",
              "-t", "1", "-vn", "-ar", "48000", "-ac", "1", "-f", "s16le", "-",
              stdout=subprocess.PIPE).stdout
    samples = array.array("h", pcm)
    assert len(samples) == 48000 and max(abs(sample) for sample in samples) > 100, "Clip audio missing"
    print("PASS decoded clip with sound and a PNG with preserved transparency")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
