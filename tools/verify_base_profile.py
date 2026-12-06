#!/usr/bin/env python3
"""Verify the Base workload with four sources and simultaneous recording and streaming."""

import argparse
import json
import os
from pathlib import Path
import platform
import socket
import subprocess

from verify_av import run
from verify_playlist import media_environment
from verify_scene import frame, sample
from verify_sync import video_packet_metrics


def make_sources(directory, seconds):
    videos = []
    for color, tone in (("red", 650), ("lime", 1250)):
        fixture = directory / f"{color}-template.mp4"
        video = directory / f"{color}.mp4"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:size=640x360:rate=30",
            "-f", "lavfi", "-i", f"sine=frequency={tone}:sample_rate=48000",
            "-vf", "drawbox=x=20:y=20:w=80:h=20:color=white:t=fill:enable='lt(mod(t,2),1)'",
            "-t", "8", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac", str(fixture))
        run("ffmpeg", "-v", "error", "-stream_loop", "-1", "-i", str(fixture),
            "-t", str(seconds + 60), "-c", "copy", str(video))
        videos.append(video)

    pages = []
    for name, color in (("blue", "#0000ff"), ("yellow", "#ffff00")):
        page = directory / f"{name}.html"
        page.write_text(f"""<!doctype html><meta charset="utf-8">
<style>
html {{ background: {color}; }}
span {{ display: block; width: 12vw; height: 8vh; background: white; animation: slide 4s infinite alternate; }}
@keyframes slide {{ to {{ transform: translateX(70vw); }} }}
</style><span></span>
""", encoding="utf-8")
        pages.append(page)
    return videos, pages


def check_picture(path):
    output = run("ffprobe", "-v", "error", "-show_entries", "format=duration",
                 "-of", "csv=p=0", str(path), text=True, stdout=subprocess.PIPE).stdout
    picture = frame(path, min(2.0, float(output) / 3))
    for point, expected in (
        ((80, 45), (True, False, False)), ((240, 45), (False, True, False)),
        ((80, 135), (False, False, True)), ((240, 135), (True, True, False)),
    ):
        rgb = sample(picture, *point)
        assert all(value > 160 if bright else value < 80 for value, bright in zip(rgb, expected)), (path, point, rgb)


def browser_motion(path):
    pictures = run("ffmpeg", "-v", "error", "-i", str(path), "-t", "8",
                   "-vf", "fps=2,scale=320:180", "-pix_fmt", "rgb24",
                   "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    frame_size = 320 * 180 * 3
    positions = {"blue": [], "yellow": []}
    for offset in range(0, len(pictures), frame_size):
        picture = memoryview(pictures)[offset:offset + frame_size]
        for page, left, right in (("blue", 0, 144), ("yellow", 176, 320)):
            # Each local page moves a white bar near the top of its inset.
            marker = next((x for x in range(left, right)
                           if any(min(sample(picture, x, y)) > 210 for y in range(99, 113))), None)
            if marker is not None:
                positions[page].append(marker)
    markers = {
        page: {"samples_with_marker": len(samples),
               "horizontal_span_pixels": max(samples) - min(samples) if samples else None}
        for page, samples in positions.items()
    }
    return {"sampled_frames": len(pictures) // frame_size, "markers": markers}


def check_browser_motion(timing):
    # Very short final segments still undergo the picture check. They cannot
    # show enough of the animation cycle to measure its motion.
    samples = [result for result in timing["browser_motion"].values() if result["sampled_frames"] >= 8]
    assert samples, "No browser motion sample covered at least four seconds"
    for result in samples:
        for page, marker in result["markers"].items():
            assert (marker["samples_with_marker"] >= 3 and marker["horizontal_span_pixels"] >= 8), (page, result)


def summarize(segments, seconds):
    assert segments, "No finalized video segments"
    sampled_segments = [segments[index] for index in sorted({0, len(segments) // 2, len(segments) - 1})]
    for segment in sampled_segments:
        check_picture(segment)
    tracks = json.loads(run(
        "ffprobe", "-v", "error", "-show_entries", "stream=codec_type,codec_name,width,height,r_frame_rate",
        "-of", "json", str(segments[0]), stdout=subprocess.PIPE,
    ).stdout)["streams"]
    video = next(track for track in tracks if track["codec_type"] == "video")
    assert (video["width"], video["height"], video["r_frame_rate"]) == (1920, 1080, "30/1"), video
    assert video["codec_name"] == "h264" and any(track["codec_name"] == "aac" for track in tracks), tracks
    timing = video_packet_metrics(segments, 30)
    span = timing["last_pts_seconds"] - timing["first_pts_seconds"]
    assert span >= seconds - 1, timing
    timing["observed_fps"] = round((timing["packets_with_pts"] - 1) / span, 3)
    timing["browser_motion"] = {segment.name: browser_motion(segment) for segment in sampled_segments}
    return timing


def verify(binary, directory, seconds):
    directory.mkdir(parents=True, exist_ok=False)
    env = media_environment()
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    runtime = run(str(binary.resolve()), "--system-check", env=env, timeout=15, stdout=subprocess.PIPE).stdout
    (directory / "system-check.json").write_bytes(runtime)
    videos, pages = make_sources(directory, seconds)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    url = f"rtmp://127.0.0.1:{port}/live/base"
    recording = directory / "base.mkv"
    with (directory / "receiver.log").open("wb") as receiver_log, (directory / "liveforge.log").open("wb") as app_log:
        receiver = subprocess.Popen([
            "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", "-i", url, "-c", "copy",
            "-f", "segment", "-segment_time", "60", str(directory / "stream-%03d.mkv"),
        ], stderr=receiver_log)
        try:
            command = [str(binary.resolve()), "--base-profile", str(seconds), "--record", str(recording), "--local-rtmp", url]
            for video in videos:
                command += ["--bank-file", str(video)]
            for page in pages:
                command += ["--browser-source", str(page)]
            try:
                run(*command, env=env, timeout=seconds + 65, stdout=app_log, stderr=app_log)
            except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
                print((directory / "liveforge.log").read_text(encoding="utf-8", errors="replace"), end="", flush=True)
                raise
            assert receiver.wait(timeout=10) == 0, "RTMP receiver did not finalize"
        finally:
            if receiver.poll() is None:
                receiver.kill()
                receiver.wait()

    manifest = json.loads(recording.with_suffix(".timeline.json").read_text())
    assert manifest["state"] == "closed", manifest
    report = {
        "requested_seconds": seconds,
        "system": platform.platform(),
        "available_cpus": len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else os.cpu_count(),
        "program": summarize([directory / item["file"] for item in manifest["segments"]], seconds),
        "rtmp": summarize(sorted(directory.glob("stream-*.mkv")), seconds),
        "program_video": manifest["video"],
        "program_video_tail_gap_ns": manifest["video_tail_gap_ns"],
    }
    (directory / "base-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2), flush=True)
    for name in ("program", "rtmp"):
        check_browser_motion(report[name])
    print(f"PASS four-source recording and RTMP availability for {seconds} seconds")
    for name in ("program", "rtmp"):
        timing = report[name]
        print(f"{name}: {timing['observed_fps']:.2f} fps, "
              f"{timing['estimated_missing_frames']} estimated missing frames, "
              f"{timing['largest_interval_ms']:.1f} ms maximum frame interval")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, default=7200)
    args = parser.parse_args()
    if not 10 <= args.seconds <= 7200:
        parser.error("--seconds must be between 10 and 7200")
    verify(args.binary, args.directory.resolve(), args.seconds)
