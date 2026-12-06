#!/usr/bin/env python3
"""Exercise scheduled Channel playout, restart, fallback and RTMP recovery."""
import argparse
from collections import Counter
import json
from pathlib import Path
import socket
import subprocess
import time

from verify_av import run
from verify_base_profile import profile_environment
from verify_playlist import fixture, media_environment
from verify_rtmp_reconnect import receiver, wait_media
from verify_rundown import wait_for_marker
from verify_scene import frame, sample
from verify_sync import summarize_video_intervals


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def channel_video_timing(captures, fps):
    # The Channel encoder uses zero-latency H.264 without frame reordering.
    # A 72-hour capture has millions of packets, so keep an interval histogram.
    intervals = Counter()
    first = previous = None
    packets = backwards = 0
    for capture in captures:
        command = ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets",
                   "-show_entries", "packet=pts_time", "-of", "csv=p=0", str(capture)]
        with subprocess.Popen(command, stdout=subprocess.PIPE, text=True, encoding="utf-8") as probe:
            try:
                for line in probe.stdout:
                    pts = line.partition(",")[0].strip()
                    if pts in ("", "N/A"):
                        continue
                    current = float(pts)
                    packets += 1
                    if previous is None:
                        first = current
                    else:
                        interval = round((current - previous) * 1000, 3)
                        if interval < 0:
                            backwards += 1
                        else:
                            intervals[interval] += 1
                    previous = current
            finally:
                probe.stdout.close()
            if probe.wait():
                raise subprocess.CalledProcessError(probe.returncode, command)
    timing = summarize_video_intervals(packets, first, previous, intervals, fps)
    timing["non_monotonic_pts_packets"] = backwards
    if backwards:
        timing["observed_fps"] = None
    return timing


def report_channel_cadence(directory, manifest):
    if manifest["state"] != "closed" or not manifest["segments"]:
        raise ValueError("Channel cadence requires a finalized recording with closed segments.")
    fps = manifest["video"]["fps"]
    return {
        "program": channel_video_timing((directory / row["file"] for row in manifest["segments"]), fps),
        "rtmp_initial": channel_video_timing([directory / "initial" / "channel.mkv"], fps),
        "rtmp_reconnected": channel_video_timing([directory / "reconnected" / "channel.mkv"], fps),
    }


def channel_clips(directory, seconds):
    first = fixture(directory, "red", sound=True, duration="20")
    resume = fixture(directory, "blue", sound=True, duration="5")
    count = min(32, (seconds - 12) // 8)
    length = (seconds - 12) // count
    media = []
    for color in ("cyan", "yellow"):
        template = fixture(directory, color, sound=True, duration="5", name=f"{color}-template")
        target = directory / f"{color}.mp4"
        run("ffmpeg", "-v", "error", "-stream_loop", "-1", "-i", str(template),
            "-t", str(length), "-c", "copy", str(target))
        media.append(target)
    return [first, resume, directory / "missing-before.mp4",
            *(media[index % len(media)] for index in range(count)), directory / "missing-after.mp4"]


def verify(binary, directory, seconds):
    directory.mkdir(parents=True, exist_ok=False)
    system = profile_environment(directory)
    project = directory / "channel.lfproject"
    journal = project.with_suffix(".lfproject.rundown")
    recording = directory / "channel.mkv"
    slate, graphic = directory / "slate.png", directory / "graphic.png"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=lime:s=640x360", "-frames:v", "1", str(slate))
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i",
        "color=magenta:s=160x90,format=rgba,pad=640:360:0:0:color=black@0", "-frames:v", "1", str(graphic))
    clips = channel_clips(directory, seconds)
    command = [str(binary.resolve()), "--playlist-project", str(project), "--rundown-test"]
    prepare = [*command, "channel-prepare", "--library-image", str(slate), "--overlay", str(graphic)]
    for clip in clips:
        prepare.extend(("--playlist-clip", str(clip)))
    env = media_environment()
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    marker = directory / "prepare.out"
    with marker.open("w") as stdout, (directory / "prepare.log").open("w") as stderr, subprocess.Popen(
        prepare, env=env, stdout=stdout, stderr=stderr,
    ) as process:
        try:
            wait_for_marker(marker, "CHANNEL_READY_TO_RESTART", process)
            before = read_json(journal)
            saved = read_json(project)
            missed, confirmed = saved["rundown"]["starts"]
            assert before["decided"] == {missed["id"]: "missed", confirmed["id"]: "started"}, before
            assert before["nextClip"] == saved["playlist"][1]["id"], before
            (directory / "journal-before-restart.json").write_text(json.dumps(before, indent=2) + "\n")
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)

    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    original, recovered = directory / "initial" / "channel.mkv", directory / "reconnected" / "channel.mkv"
    original.parent.mkdir()
    recovered.parent.mkdir()
    endpoint = f"rtmp://127.0.0.1:{port}/live/channel"
    with (directory / "channel.log").open("w") as log:
        try:
            sender = None
            with receiver(port, original, None) as listener:
                time.sleep(0.5)
                sender = subprocess.Popen([
                    *command, "channel-resume", "--smoke", str(seconds), "--record", str(recording),
                    "--local-rtmp", endpoint,
                ], env=env, stdout=log, stderr=log)
                wait_media(original, sender, listener)
                time.sleep(1.2)
            time.sleep(1.6)
            with receiver(port, recovered, None) as listener:
                wait_media(recovered, sender, listener)
                deadline = time.monotonic() + seconds + 25
                progress_at = time.monotonic()
                size = recovered.stat().st_size
                while sender.poll() is None:
                    if listener.poll() is not None:
                        # RTMP closes before LiveForge finishes the local recording manifest.
                        sender.wait(timeout=20)
                        break
                    current = recovered.stat().st_size
                    if current > size:
                        size, progress_at = current, time.monotonic()
                    if time.monotonic() - progress_at > 15 or time.monotonic() > deadline:
                        raise RuntimeError("Channel receiver stopped advancing after reconnect")
                    time.sleep(0.5)
                if sender.returncode:
                    raise RuntimeError(f"Channel exited with {sender.returncode}. See {directory / 'channel.log'}")
                if listener.wait(timeout=10) != 0:
                    raise RuntimeError("Channel receiver did not finalize")
        finally:
            if sender is not None and sender.poll() is None:
                sender.kill()
                sender.wait(timeout=10)

    after = read_json(journal)
    assert after["decided"] == before["decided"] and after["nextClip"] == "", after
    manifest = read_json(recording.with_suffix(".timeline.json"))
    segments = manifest["segments"]
    assert manifest["state"] == "closed" and segments, manifest
    span = (segments[-1]["end_ns"] - segments[0]["start_ns"]) / 1e9
    assert span >= seconds - 1, span
    assert manifest["video"]["height"] == 1080 and manifest["video"]["fps"] == 30, manifest["video"]
    first_segment, last_segment = (directory / segment["file"] for segment in (segments[0], segments[-1]))
    durations = {}
    for capture in (original, recovered, first_segment, last_segment):
        data = json.loads(run("ffprobe", "-v", "error", "-show_entries",
                              "stream=codec_name,width,height:format=duration", "-of", "json",
                              str(capture), stdout=subprocess.PIPE).stdout)
        tracks = data["streams"]
        assert any(track == {"codec_name": "h264", "width": 1920, "height": 1080} for track in tracks), (capture, tracks)
        assert any(track["codec_name"] == "aac" for track in tracks), (capture, tracks)
        durations[capture] = float(data["format"]["duration"])
    assert durations[original] + durations[recovered] >= seconds - 20, durations
    final_segment_seconds = (segments[-1]["end_ns"] - segments[-1]["start_ns"]) / 1e9
    for capture, seconds_into_file in ((last_segment, max(final_segment_seconds / 2, final_segment_seconds - 0.5)),
                                       (recovered, durations[recovered] - 0.5)):
        picture = frame(capture, max(0, seconds_into_file))
        r, g, b = sample(picture, 160, 90)
        assert r < 80 and g > 160 and b < 80, (capture, "fallback slate", (r, g, b))
        r, g, b = sample(picture, 40, 22)
        assert r > 160 and g < 80 and b > 160, (capture, "overlay", (r, g, b))
    report = {"requested_seconds": seconds, "recorded_seconds": span, "segments": len(segments), **system,
              "journal_after_restart": after, "video": manifest["video"],
              "observed_program_fps": round(manifest["video"]["encoded_frames"] / span, 3),
              "video_cadence": report_channel_cadence(directory, manifest),
              "rtmp_seconds": {"initial": durations[original], "reconnected": durations[recovered]},
              "rtmp_initial_bytes": original.stat().st_size, "rtmp_reconnect_bytes": recovered.stat().st_size}
    (directory / "channel-report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"PASS Channel playout, overlay, fallback and RTMP reconnect for {span:.2f} seconds")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, nargs="?")
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, default=72 * 3600)
    parser.add_argument("--cadence-only", action="store_true", help="Read an existing finalized Channel recording.")
    args = parser.parse_args()
    if args.cadence_only:
        if args.binary is not None:
            parser.error("--cadence-only requires only the evidence directory")
        manifest = read_json(args.directory / "channel.timeline.json")
        print(json.dumps(report_channel_cadence(args.directory, manifest), indent=2))
    else:
        if args.binary is None:
            parser.error("a LiveForge executable is required to record a Channel run")
        if not 35 <= args.seconds <= 72 * 3600:
            parser.error("--seconds must be between 35 and 259200")
        verify(args.binary.resolve(), args.directory.resolve(), args.seconds)
