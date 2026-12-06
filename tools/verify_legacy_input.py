#!/usr/bin/env python3
"""Verify an authored MPEG-2/AC-3 VOB through a normal Clip take and Program recording."""
import argparse
from pathlib import Path
import subprocess

from verify_av import run
from verify_input_audio import levels
from verify_playlist import media_environment
from verify_scene import frame, sample


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "authored.vob"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=720x480:r=30000/1001",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000", "-t", "12", "-target", "ntsc-dvd", str(clip))
    trace = directory / "recording.log"
    try:
        with trace.open("wb") as log:
            run(str(binary.resolve()), "--smoke", "8", "--clip", str(clip),
                "--record", str(directory / "program.mkv"), env=media_environment(),
                stdout=log, stderr=subprocess.STDOUT, timeout=30)
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        print(trace.read_text(encoding="utf-8", errors="replace"), end="")
        raise
    recording = directory / "program-00000.mkv"
    red, green, blue = sample(frame(recording, 4), 160, 90)
    tone, = levels(recording, 4, (750,), align_to_recording=True)
    assert min(red, blue) > 175 and green < 50 and tone > 800, (red, green, blue, tone)
    print("PASS authored DVD-format VOB picture and AC-3 tone recorded on Program")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
