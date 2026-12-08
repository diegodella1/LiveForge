#!/usr/bin/env python3
"""Verify authored progressive and interlaced VOBs through Clip and Program recording."""
import argparse
import json
from pathlib import Path
import subprocess

from verify_av import run
from verify_input_audio import levels
from verify_playlist import media_environment
from verify_scene import frame, sample


def record(binary, directory, clip, name, runtime_environment):
    trace = directory / ("recording.log" if name == "program" else f"{name}.log")
    try:
        with trace.open("wb") as log:
            run(str(binary.resolve()), "--smoke", "8", "--clip", str(clip),
                "--record", str(directory / f"{name}.mkv"), env=runtime_environment,
                stdout=log, stderr=subprocess.STDOUT, timeout=30)
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        print(trace.read_text(encoding="utf-8", errors="replace"), end="")
        raise
    return directory / f"{name}-00000.mkv"


def has_combing(frame, row_width):
    rows = [sum(frame[start:start + row_width]) / row_width
            for start in range(0, len(frame), row_width)]
    changes = [after - before for before, after in zip(rows, rows[1:])]
    # The woven fixture leaves repeated light and dark rows even after scaling.
    # A startup frame can contain a few broad bands without that pattern.
    return min(sum(change > 20 for change in changes), sum(change < -20 for change in changes)) >= 4


def check_interlaced(binary, directory, mode, order, runtime_environment):
    clip = directory / f"{mode}.vob"
    pattern = ("nullsrc=size=720x576:rate=50:duration=10,"
               "geq=lum='if(eq(mod(N,2),0),203,62)':cb=128:cr=128,"
               f"tinterlace=mode={mode}")
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", pattern, "-pix_fmt", "yuv420p",
        "-c:v", "mpeg2video", "-flags", "+ilme+ildct", "-field_order", order,
        "-b:v", "5000k", "-f", "vob", str(clip))
    probe = run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                "stream=field_order", "-of", "json", str(clip), stdout=subprocess.PIPE).stdout
    fixture_order = json.loads(probe)["streams"][0]["field_order"]
    assert fixture_order == order, (mode, fixture_order)
    recording = record(binary, directory, clip, mode, runtime_environment)
    picture = run("ffmpeg", "-v", "error", "-ss", "2", "-i", str(recording), "-t", "2",
                  "-an", "-vf", "crop=16:48,format=gray", "-f", "rawvideo", "-",
                  stdout=subprocess.PIPE).stdout
    pixels = 16 * 48
    frames = [picture[index:index + pixels] for index in range(0, len(picture), pixels)]
    assert len(frames) >= 45 and len(picture) % pixels == 0, (mode, len(frames))
    combed = sum(has_combing(frame, 16) for frame in frames)
    dark = sum(40 < sum(frame) / pixels < 100 for frame in frames)
    bright = sum(150 < sum(frame) / pixels < 235 for frame in frames)
    assert combed == 0 and min(dark, bright) >= 10, (mode, combed, dark, bright)
    print(f"PASS {mode} VOB produced distinct dark and bright progressive fields ({dark} / {bright})")


def verify(binary, directory, runtime_path=None, qt_platform="offscreen"):
    directory.mkdir(parents=True, exist_ok=False)
    runtime_environment = media_environment()
    runtime_environment["QT_QPA_PLATFORM"] = qt_platform
    if runtime_path is not None:
        runtime_environment['PATH'] = runtime_path
    clip = directory / "authored.vob"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=720x480:r=30000/1001",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000", "-t", "12", "-target", "ntsc-dvd", str(clip))
    recording = record(binary, directory, clip, "program", runtime_environment)
    red, green, blue = sample(frame(recording, 4), 160, 90)
    tone, = levels(recording, 4, (750,), align_to_recording=True)
    assert min(red, blue) > 175 and green < 50 and tone > 800, (red, green, blue, tone)
    print("PASS authored DVD-format VOB picture and AC-3 tone recorded on Program")
    check_interlaced(binary, directory, "interleave_top", "tt", runtime_environment)
    check_interlaced(binary, directory, "interleave_bottom", "bb", runtime_environment)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--runtime-path", help="Set PATH for LiveForge only, leaving the test tools on PATH.")
    parser.add_argument("--qt-platform", default="offscreen", help="Select the Qt platform bundled with LiveForge.")
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve(), args.runtime_path, args.qt_platform)
