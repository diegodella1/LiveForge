#!/usr/bin/env python3
"""Exercise the 1080p Program graph offscreen and inspect its recording."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def run(*args, **kwargs):
    return subprocess.run(args, check=True, **kwargs)


def trace_hang(process, log):
    try:
        with log.open('wb') as output:
            subprocess.run(["sudo", "-n", "gdb", "--batch", "--nx", "-p", str(process.pid),
                            "-ex", "set debuginfod enabled off", "-ex", "thread apply all bt 20"],
                           stdout=output, stderr=subprocess.STDOUT, timeout=20, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f"Could not collect the backtrace: {error}", file=sys.stderr)


def pixel(file, second):
    return run(
        "ffmpeg", "-v", "error", "-i", str(file), "-ss", str(second),
        "-frames:v", "1", "-vf", "scale=1:1", "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout


def verify(binary, directory, seconds, fps=30):
    directory.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    rate_options = ["--video-rate", str(fps)] if fps != 30 else []
    run(str(binary), *rate_options, "--smoke", str(seconds), "--record", str(directory / "session.mkv"),
        env=env, timeout=seconds + 20)
    recording = directory / "session-00000.mkv"
    manifest = json.loads((directory / "session.timeline.json").read_text(encoding="utf-8"))
    assert manifest["state"] == "closed" and manifest["segments"][0]["file"] == recording.name, manifest
    counts = manifest["video"]
    assert counts["fps"] == fps, counts
    assert 0 < counts["program_encoder_input_accepted"] <= counts["program_raw_at_tap"], counts
    assert 0 < counts["program_output_input_accepted"] <= counts["program_encoded_at_tap"], counts
    assert 0 < counts["encoded_frames"] <= counts["program_output_input_accepted"], counts
    data = json.loads(run(
        "ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json",
        str(recording), stdout=subprocess.PIPE,
    ).stdout)
    video = next(stream for stream in data["streams"] if stream["codec_type"] == "video")
    audio = next(stream for stream in data["streams"] if stream["codec_type"] == "audio")
    assert (video["codec_name"], video["width"], video["height"], video["avg_frame_rate"]) == (
        "h264", 1920, 1080, f"{fps}/1",
    )
    assert (audio["codec_name"], audio["sample_rate"], audio["channels"]) == ("aac", "48000", 2)
    duration = float(data["format"]["duration"])
    for segment in sorted(directory.glob("session-*.mkv"))[1:]:
        duration += float(run(
            "ffprobe", "-v", "error", "-show_entries", "format=duration",
            "-of", "default=noprint_wrappers=1:nokey=1", str(segment),
            stdout=subprocess.PIPE,
        ).stdout)
    assert duration >= seconds - 1.5, duration
    assert len(before := pixel(recording, 1.25)) == 3 and max(before) > 30, before
    assert len(after := pixel(recording, 3.5)) == 3 and max(after) < 5, after
    levels = run(
        "ffmpeg", "-hide_banner", "-i", str(recording), "-vn",
        "-af", "volumedetect", "-f", "null", "-", stderr=subprocess.PIPE, text=True,
    ).stderr
    peak = re.search(r"max_volume: (-?[\d.]+) dB", levels)
    assert peak and -35 < float(peak.group(1)) < -8, levels
    print(f"PASS {recording} · {duration:.3f} s · preview isolated · fade to black · AAC with test tone")
    print(f"Program video counters: {counts}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--directory", type=Path)
    parser.add_argument("--seconds", type=int, default=6)
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30)
    args = parser.parse_args()
    if args.directory:
        verify(args.binary.resolve(), args.directory.resolve(), args.seconds, args.video_rate)
    else:
        with tempfile.TemporaryDirectory(prefix="liveforge-av-") as temporary:
            verify(args.binary.resolve(), Path(temporary), args.seconds, args.video_rate)
