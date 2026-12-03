#!/usr/bin/env python3
"""Measure flash/beep alignment through the real Program recorder."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess

from verify_av import run


def log(source, *arguments):
    return run("ffmpeg", "-hide_banner", *source, *arguments,
               "-f", "null", "-", stderr=subprocess.PIPE, text=True).stderr


def verify(binary, directory, seconds=9, period=10):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "flash-beep.mp4"
    flash = f"gte(t,3)*lt(mod(t-3,{period}),0.13)"
    beep = f"gte(t\\,3)*lt(mod(t-3\\,{period})\\,0.13)"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i",
        "color=c=black:s=640x360:r=30,"
        f"drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='{flash}'",
        "-f", "lavfi", "-i", f"aevalsrc=({beep})*0.65*sin(2*PI*1000*t):s=48000",
        "-t", str(seconds - 1), "-c:v", "libx264", "-c:a", "aac", str(clip))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", str(seconds), "--record", str(directory / "sync.mkv"),
        "--clip", str(clip), env=env, timeout=seconds + 25)
    segments = sorted(directory.glob("sync-*.mkv"))
    if not segments:
        raise RuntimeError("No Program recording")
    listing = directory / "segments.ffconcat"
    listing.write_text("ffconcat version 1.0\n" + "".join(f"file {path.name}\n" for path in segments))
    source = ["-f", "concat", "-i", str(listing)]
    video = log(source, "-an", "-vf",
                "scale=1:1,signalstats,metadata=select:key=lavfi.signalstats.YAVG:value=220:function=greater,showinfo")
    audio = log(source, "-vn", "-af", "silencedetect=n=-25dB:d=0.3")
    white_frames = [float(value) for value in re.findall(r"pts_time:([\d.]+)", video)]
    flashes = [current for previous, current in zip([-10.0] + white_frames, white_frames)
               if current - previous > 0.25]
    audio_events = re.findall(r"silence_(start|end): ([\d.]+)", audio)
    # silencedetect also closes its final silent interval at EOF.
    beeps = [float(value) for (event, value), (next_event, _) in zip(audio_events, audio_events[1:])
             if event == "end" and next_event == "start"]
    offsets = [round(1000 * (beep - flash), 2) for flash, beep in zip(flashes, beeps)]
    expected = 1 + (seconds - 6) // period
    result = {"seconds": seconds, "period": period, "segments": len(segments),
              "flashes": len(flashes), "beeps": len(beeps), "expected_at_least": expected,
              "audio_minus_video_ms": offsets}
    (directory / "sync-report.json").write_text(json.dumps(result, indent=2) + "\n")
    if len(flashes) < expected or len(flashes) != len(beeps):
        raise RuntimeError(f"Unpaired or missing events in {directory / 'sync-report.json'}")
    print(f"A/V across {len(offsets)} events: {min(offsets):+.1f} to {max(offsets):+.1f} ms")
    return offsets


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, default=9)
    parser.add_argument("--period", type=int, default=10)
    parser.add_argument("--tolerance-ms", type=float, default=40)
    args = parser.parse_args()
    if not 9 <= args.seconds <= 7200 or args.period < 2:
        parser.error("duration must be 9–7200 seconds and period at least 2 seconds")
    offsets = verify(args.binary, args.directory.resolve(), args.seconds, args.period)
    raise SystemExit(max(map(abs, offsets)) > args.tolerance_ms)
