#!/usr/bin/env python3
"""Verify the Base or Production workload through real recordings and loopback streams."""

import argparse
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import socket
import subprocess
import time

from verify_av import run
from verify_input_audio import measure_audio_continuity
from verify_playlist import media_environment
from verify_rtmp_reconnect import receiver as rtmp_receiver
from verify_scene import frame, sample
from verify_sync import inspect_video_packets, match_events, ordered_video_packet_metrics, video_packet_metrics, write_segment_concat


PRODUCTION_SECONDS = 8 * 3600
PRODUCTION_MIN_OBSERVED_FPS = 59.5
# Leave room for two four-second pulses after excluding the window edges.
AV_SAMPLE_SECONDS = 9
AV_PULSE_PERIOD = 4
AV_LIMIT_MS = 40


def profile_environment(directory):
    def read(path):
        try:
            return path.read_text(encoding="utf-8").strip()
        except OSError:
            return None

    cpu_info = read(Path("/proc/cpuinfo")) or ""
    cpu_model = next((line.partition(":")[2].strip() for line in cpu_info.splitlines()
                      if line.split(":", 1)[0].strip() == "model name"), platform.processor())
    memory_info = read(Path("/proc/meminfo")) or ""
    total_kib = next((int(line.split()[1]) for line in memory_info.splitlines() if line.startswith("MemTotal:")), None)
    gpu_devices = []
    for card in sorted(Path("/sys/class/drm").glob("card*")):
        if not card.name[4:].isdigit():
            continue
        device = card / "device"
        driver = device / "driver"
        gpu_devices.append({"vendor_id": read(device / "vendor"), "device_id": read(device / "device"),
                            "driver": driver.resolve().name if driver.is_symlink() else None,
                            "vram_bytes": read(device / "mem_info_vram_total")})
    disk = shutil.disk_usage(directory)
    rotational = None
    if platform.system() == "Linux":
        device_id = directory.stat().st_dev
        block = Path(f"/sys/dev/block/{os.major(device_id)}:{os.minor(device_id)}").resolve()
        rotational = read(block / "queue/rotational") or read(block.parent / "queue/rotational")
    return {
        "system": platform.platform(),
        "available_cpus": len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else os.cpu_count(),
        "cpu_model": cpu_model or None,
        "memory_total_bytes": total_kib * 1024 if total_kib is not None else None,
        "gpus": gpu_devices,
        "storage": {"total_bytes": disk.total, "available_bytes_at_start": disk.free,
                    "rotational": rotational == "1" if rotational in ("0", "1") else None},
        "transport": "loopback",
        "ffmpeg": run("ffmpeg", "-version", text=True, stdout=subprocess.PIPE).stdout.splitlines()[0],
    }


def make_sources(directory, seconds, production=False, measure_av=False):
    fps = 60 if production else 30
    video_sources = [("red", 650), ("lime", 1250)]
    html_sources = [("blue", "#0000ff"), ("yellow", "#ffff00")]
    if production:
        video_sources.extend((('magenta', 850), ('cyan', 1500)))
        html_sources.extend((('orange', '#ff8000'), ('purple', '#8000ff')))
    videos = []
    for color, tone in video_sources:
        fixture = directory / f"{color}-template.mp4"
        video = directory / f"{color}.mp4"
        audio = f"sine=frequency={tone}:sample_rate=48000"
        marker = "drawbox=x=20:y=20:w=80:h=20:color=white:t=fill:enable='lt(mod(t,2),1)'"
        if measure_av and color == "red":
            pulse = f"gte(t,1.5)*lt(mod(t-1.5,{AV_PULSE_PERIOD}),0.20)"
            marker = f"drawbox=x=24:y=24:w=96:h=56:color=white:t=fill:enable='{pulse}'"
            audio_pulse = pulse.replace(",", r"\,")
            audio = (f"aevalsrc=0.125*sin(2*PI*{tone}*t)+0.35*({audio_pulse})"
                     "*sin(2*PI*3000*t):sample_rate=48000")
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:size=640x360:rate={fps}",
            "-f", "lavfi", "-i", audio, "-vf", marker,
            "-t", "8", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac", str(fixture))
        run("ffmpeg", "-v", "error", "-stream_loop", "-1", "-i", str(fixture),
            "-t", str(seconds + (100 if production else 60)), "-c", "copy", str(video))
        videos.append(video)

    pages = []
    for name, color in html_sources:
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


def segment_duration(path):
    output = run("ffprobe", "-v", "error", "-show_entries", "format=start_time,duration:format_tags=encoder",
                 "-of", "json", str(path), text=True, stdout=subprocess.PIPE).stdout
    info = json.loads(output)["format"]
    duration = float(info["duration"])
    # FFmpeg's Matroska receiver segments report the end on the continuous clock.
    # GStreamer's Matroska recorders report the segment's own elapsed duration.
    if info.get("tags", {}).get("ENCODER", "").startswith("Lavf"):
        duration -= float(info.get("start_time", 0))
    return duration


def check_picture(path, production=False, timestamp=None):
    if timestamp is None:
        timestamp = min(2.0, segment_duration(path) / 3)
    picture = frame(path, timestamp)
    assert len(picture) == 320 * 180 * 3, f"No complete video frame in {path.name} at {timestamp:.3f} s"
    if production:
        for point, expected in (
            ((40, 22), (255, 0, 0)), ((120, 22), (0, 255, 0)),
            ((40, 67), (0, 0, 255)), ((120, 67), (255, 255, 0)),
            ((200, 112), (255, 0, 255)), ((280, 112), (0, 255, 255)),
            ((200, 157), (255, 128, 0)), ((280, 157), (128, 0, 255)),
        ):
            rgb = sample(picture, *point)
            assert max(abs(value - reference) for value, reference in zip(rgb, expected)) < 65, (path, point, rgb)
        return
    for point, expected in (
        ((80, 45), (True, False, False)), ((240, 45), (False, True, False)),
        ((80, 135), (False, False, True)), ((240, 135), (True, True, False)),
    ):
        rgb = sample(picture, *point)
        assert all(value > 160 if bright else value < 80 for value, bright in zip(rgb, expected)), (path, point, rgb)


def browser_motion(path, production=False, timestamp=0):
    pictures = run("ffmpeg", "-v", "error", "-ss", str(timestamp), "-i", str(path), "-t", "8",
                   "-vf", "fps=2,scale=320:180", "-pix_fmt", "rgb24",
                   "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    frame_size = 320 * 180 * 3
    regions = (("blue", 0, 144, 99, 113), ("yellow", 176, 320, 99, 113))
    if production:
        regions = (("blue", 0, 72, 49, 57), ("yellow", 88, 160, 49, 57),
                   ("orange", 160, 232, 139, 147), ("purple", 248, 320, 139, 147))
    positions = {page: [] for page, *_ in regions}
    for offset in range(0, len(pictures), frame_size):
        picture = memoryview(pictures)[offset:offset + frame_size]
        for page, left, right, top, bottom in regions:
            # Each local page moves a white bar near the top of its inset.
            marker = next((x for x in range(left, right)
                           if any(min(sample(picture, x, y)) > 210 for y in range(top, bottom))), None)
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


def production_packet_metrics(segments):
    timing = ordered_video_packet_metrics(segments, 60)
    if timing["non_monotonic_pts_packets"]:
        timing.update(video_packet_metrics(segments, 60))
    observed_fps = timing["observed_fps"]
    timing["minimum_observed_fps"] = PRODUCTION_MIN_OBSERVED_FPS
    timing["cadence_meets_target"] = observed_fps is not None and observed_fps >= PRODUCTION_MIN_OBSERVED_FPS
    return timing


def production_av_sample(segment, start, duration):
    # The red tile's flash box occupies this area of the 1080p output.
    scan = run("ffmpeg", "-hide_banner", "-nostats", "-ss", str(start), "-t", str(duration), "-i", str(segment),
               "-vf", "crop=32:16:24:24,scale=1:1,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-",
               "-af", "bandpass=f=3000:width_type=h:w=300,bandpass=f=3000:width_type=h:w=300,"
                      "silencedetect=n=-27dB:d=0.3", "-f", "null", "-",
               text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    luma = [(float(timestamp), float(level)) for timestamp, level in re.findall(
        r"pts_time:([\d.]+)\s*\n\s*lavfi\.signalstats\.YAVG=([\d.]+)", scan.stdout)]
    # Count only a visible rising edge. A stalled white frame can persist across many packet timestamps.
    flashes = [timestamp for (_, previous), (timestamp, current) in zip(luma, luma[1:]) if previous <= 220 < current]
    beeps = [float(value) for value in re.findall(r"silence_end: ([\d.]+)", scan.stderr)]
    offsets, video_only, audio_only = match_events([time for time in flashes if 0.1 < time < duration - 0.1],
                                                   [time for time in beeps if 0.1 < time < duration - 0.1], 0.5)
    return {
        "sample_start_seconds": start, "sample_seconds": duration, "audio_minus_video_ms": offsets,
        "video_frames_sampled": len(luma),
        "minimum_flash_region_luma": min((level for _, level in luma), default=None),
        "maximum_flash_region_luma": max((level for _, level in luma), default=None),
        "unmatched_video_seconds": [time for time in video_only if 0.4 < time < duration - 0.4],
        "unmatched_audio_seconds": [time for time in audio_only if 0.4 < time < duration - 0.4],
    }


def production_av_alignment(segments):
    samples = {}
    last_sample = None
    for segment in segments:
        total = segment_duration(segment)
        duration = min(total, AV_SAMPLE_SECONDS)
        if duration < AV_PULSE_PERIOD + 1:
            continue
        samples[segment.name] = production_av_sample(segment, 0, duration)
        last_sample = segment, total
    if last_sample:
        segment, total = last_sample
        if total >= 2 * AV_SAMPLE_SECONDS:
            start = total - AV_SAMPLE_SECONDS
            samples[f"{segment.name} late window"] = production_av_sample(segment, start, AV_SAMPLE_SECONDS)
    offsets = sorted(abs(offset) for sample in samples.values() for offset in sample["audio_minus_video_ms"])
    return {"samples": samples, "matched_pulses": len(offsets), "limit_ms": AV_LIMIT_MS,
            "absolute_offset_p95_ms": offsets[math.ceil(len(offsets) * 0.95) - 1] if offsets else None,
            "absolute_offset_max_ms": offsets[-1] if offsets else None}


def check_production_av(alignment):
    assert alignment["matched_pulses"], "No matched flash/beep pulses in the sampled captures"
    incomplete = [name for name, sample in alignment["samples"].items()
                  if len(sample["audio_minus_video_ms"]) < (2 if sample["sample_seconds"] >= AV_SAMPLE_SECONDS else 1)
                  or sample["unmatched_video_seconds"]
                  or sample["unmatched_audio_seconds"]]
    assert not incomplete, f"Missing flash/beep pulses in {len(incomplete)} capture samples"
    assert alignment["absolute_offset_max_ms"] <= AV_LIMIT_MS, (
        f"A/V offset reached {alignment['absolute_offset_max_ms']:.2f} ms (limit {AV_LIMIT_MS} ms)")


def summarize(segments, seconds, production=False):
    assert segments, "No finalized video segments"
    sampled_segments = [segments[index] for index in sorted({0, len(segments) // 2, len(segments) - 1})]
    for segment in sampled_segments:
        check_picture(segment, production)
    tracks = json.loads(run(
        "ffprobe", "-v", "error", "-show_entries", "stream=codec_type,codec_name,width,height,r_frame_rate",
        "-of", "json", str(segments[0]), stdout=subprocess.PIPE,
    ).stdout)["streams"]
    video = next(track for track in tracks if track["codec_type"] == "video")
    fps = 60 if production else 30
    assert (video["width"], video["height"], video["r_frame_rate"]) == (1920, 1080, f"{fps}/1"), video
    assert video["codec_name"] == "h264" and any(track["codec_name"] == "aac" for track in tracks), tracks
    timing = production_packet_metrics(segments) if production else video_packet_metrics(segments, fps)
    assert timing["observed_fps"] is not None, timing
    span = timing["last_pts_seconds"] - timing["first_pts_seconds"]
    assert span >= seconds - 1, f"Video covers {span:.3f} seconds of the requested {seconds}"
    if production:
        timing["recorded_bytes"] = sum(segment.stat().st_size for segment in segments)
        timing["mean_recorded_bytes_per_second"] = round(timing["recorded_bytes"] / span)
    motion = {segment.name: browser_motion(segment, production) for segment in sampled_segments}
    # A recorder can open a short final segment just before the stop request.
    # Use the latest segment long enough to measure motion as well as that tail.
    for segment in reversed(segments):
        if segment.name not in motion:
            motion[segment.name] = browser_motion(segment, production)
        if motion[segment.name]["sampled_frames"] >= 8:
            break
    if not production and len(segments) == 1 and seconds >= 60:
        segment = segments[0]
        duration = segment_duration(segment)
        for label, timestamp in (("middle", duration / 2), ("end", duration - 9)):
            check_picture(segment, timestamp=timestamp)
            motion[f"{segment.name} {label}"] = browser_motion(segment, timestamp=timestamp)
    timing["browser_motion"] = motion
    return timing


def wait_for_mediamtx_recording(process, log, deadline):
    while True:
        if "[recorder] recording stopped" in log.read_text(encoding="utf-8", errors="replace"):
            return True
        if process.poll() is not None or time.monotonic() >= deadline:
            return False
        time.sleep(0.1)


def stop_process(process):
    if process.poll() is None:
        process.kill()
        process.wait()


def verify(binary, directory, seconds, mediamtx=None):
    directory.mkdir(parents=True, exist_ok=False)
    system = profile_environment(directory)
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
    with ExitStack() as cleanup:
        if mediamtx:
            target = directory / "base.flv"
            # MediaMTX rebases each file to zero. One file preserves transport PTS across the full run.
            receiver = cleanup.enter_context(rtmp_receiver(port, target, None, mediamtx, segment_duration="3h"))
            capture_pattern = "live/base/*.mp4"
            system["rtmp_recording_backend"] = "MediaMTX fragmented MP4"
        else:
            receiver_log = cleanup.enter_context((directory / "receiver.log").open("wb"))
            receiver = cleanup.enter_context(subprocess.Popen([
                "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", "-i", url, "-c", "copy",
                "-f", "segment", "-segment_time", "60", str(directory / "stream-%03d.mkv"),
            ], stderr=receiver_log))
            cleanup.callback(stop_process, receiver)
            capture_pattern = "stream-*.mkv"
        app_log = cleanup.enter_context((directory / "liveforge.log").open("wb"))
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
        finalized = (wait_for_mediamtx_recording(receiver, target.with_suffix(".log"), time.monotonic() + 10)
                     if mediamtx else receiver.wait(timeout=10) == 0)
        assert finalized, "RTMP receiver did not finalize"

    manifest = json.loads(recording.with_suffix(".timeline.json").read_text())
    assert manifest["state"] == "closed", manifest
    report = {
        "requested_seconds": seconds,
        **system,
        "program": summarize([directory / item["file"] for item in manifest["segments"]], seconds),
        "rtmp": summarize(sorted(directory.glob(capture_pattern)), seconds),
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


def read_cpu_time(stat):
    try:
        name, _, fields = stat.read_text(encoding="utf-8", errors="replace").rpartition(")")
        values = fields.split()
        return (stat.parent.name, int(values[19])), (name.split("(", 1)[1], int(values[11]) + int(values[12]))
    except (OSError, ValueError, IndexError):
        return None


def production_cpu_snapshot(pid):
    root = Path("/proc")
    threads = dict(sample for stat in (root / str(pid) / "task").glob("*/stat") if (sample := read_cpu_time(stat)))
    processes = {}
    pending = [str(pid)]
    while pending:
        process_id = pending.pop()
        process = root / process_id
        sample = read_cpu_time(process / "stat")
        if sample is None:
            continue
        key, value = sample
        processes[key] = value
        try:
            pending.extend((process / "task" / process_id / "children").read_text().split())
        except OSError:
            continue
    return {"threads": threads, "processes": processes}


def production_resources(directory, engine_processes, receivers):
    def memory(processes):
        totals = {"rss_kib": 0, "pss_kib": 0, "processes": len(processes), "processes_read": 0}
        for pid in processes:
            try:
                lines = (Path("/proc") / str(pid) / "smaps_rollup").read_text().splitlines()
            except OSError:
                continue
            fields = {line.split(":", 1)[0]: int(line.split()[1]) for line in lines
                      if line.startswith(("Rss:", "Pss:"))}
            if "Rss" in fields and "Pss" in fields:
                totals["rss_kib"] += fields["Rss"]
                totals["pss_kib"] += fields["Pss"]
                totals["processes_read"] += 1
        if not totals["processes_read"]:
            totals.update(rss_kib=None, pss_kib=None)
        return totals

    return {"engine_and_workers_memory": memory(engine_processes),
            "receivers_memory": memory(receivers),
            "storage_available_bytes": shutil.disk_usage(directory).free}


def wait_for_production(process, directory, timeout, receivers):
    if platform.system() != "Linux":
        return process.wait(timeout=timeout)

    interval = 5
    ticks_per_second = os.sysconf("SC_CLK_TCK")
    started = previous_time = time.monotonic()
    deadline = started + timeout
    previous = production_cpu_snapshot(process.pid)
    samples = []
    resource_samples = []
    last_resource_time = None
    try:
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0 and process.poll() is None:
                raise subprocess.TimeoutExpired(process.args, timeout)
            try:
                return process.wait(timeout=max(0, min(interval, remaining)))
            except subprocess.TimeoutExpired:
                now = time.monotonic()
                current = production_cpu_snapshot(process.pid)
                tick_scale = ticks_per_second * (now - previous_time)
                sample = {"seconds_since_launch": round(now - started, 2)}
                for kind, entries in current.items():
                    ranked = []
                    for key, (name, ticks) in entries.items():
                        if key in previous[kind]:
                            used = ticks - previous[kind][key][1]
                            if used > 0:
                                ranked.append({"name": name, "id": int(key[0]), "cpu_cores": round(used / tick_scale, 3)})
                    ranked.sort(key=lambda entry: entry["cpu_cores"], reverse=True)
                    sample[kind] = ranked[:12]
                samples.append(sample)
                previous, previous_time = current, now
                if last_resource_time is None or now - last_resource_time >= 60:
                    engine_pids = [pid for pid, _ in current["processes"]]
                    receiver_pids = [receiver.pid for receiver in receivers.values() if receiver.poll() is None]
                    resources = production_resources(directory, engine_pids, receiver_pids)
                    resource_samples.append({"seconds_since_launch": sample["seconds_since_launch"], **resources})
                    last_resource_time = now
    finally:
        trace = {"interval_seconds": interval, "samples": samples, "resource_samples": resource_samples}
        (directory / "production-cpu-profile.json").write_text(json.dumps(trace, indent=2) + "\n", encoding="utf-8")


def partial_production_timing(segments, measure_av=False):
    if not segments:
        return {"error": "No video segments were written."}
    try:
        timing = production_packet_metrics(segments)
    except (OSError, subprocess.SubprocessError, ValueError) as error:
        timing = {"error": str(error)}
    if measure_av:
        try:
            timing["av_alignment"] = production_av_alignment(segments)
        except (OSError, subprocess.SubprocessError, ValueError) as error:
            timing["av_alignment"] = {"error": str(error)}
    return timing


def production_audio_continuity(segments, seconds, label):
    capture = segments[0]
    continuity = {"file": capture.name, "files": [segment.name for segment in segments]}
    observation_seconds = min(seconds, 60)
    required_ms = (observation_seconds - 1) * 1000
    try:
        duration = segment_duration(segments[-1])
        if len(segments) > 1:
            _, starts = inspect_video_packets(segments, 60)
            shared_timestamps = all(start is not None for start in starts) and all(
                before < after for before, after in zip(starts, starts[1:]))
            duration += (starts[-1] - starts[0] if shared_timestamps
                         else sum(segment_duration(segment) for segment in segments[:-1]))
            capture = capture.with_name(f"{label}-audio.ffconcat")
            write_segment_concat(capture, segments, starts if shared_timestamps else None)
        end = min(duration - 0.5, observation_seconds + 0.5)
        if end > 0.5:
            continuity.update(measure_audio_continuity(capture, 0.5, end))
        if continuity.get("measured_ms", 0) < required_ms:
            continuity["error"] = f"The capture did not cover at least {required_ms} ms of the audio observation window."
    except (OSError, subprocess.SubprocessError, ValueError) as error:
        continuity["error"] = str(error)
    continuity["meets_target"] = "error" not in continuity and continuity.get("quiet_ms") == 0
    return continuity


def analyze_production_outputs(directory, seconds, system, streams, measure_av=False, run_failure=None):
    report = {"requested_seconds": seconds, **system, "outputs": {}}
    if run_failure is not None:
        report["failure"] = str(run_failure)
    validation_errors = {}
    for name in ("program-a", "program-b", *streams):
        segments = sorted(directory.glob(streams.get(name, f"{name}-*.mkv")))
        try:
            manifest = None
            if name not in streams:
                manifest = json.loads((directory / f"{name}.timeline.json").read_text(encoding="utf-8"))
                assert manifest["state"] == "closed" and manifest["video"]["fps"] == 60, manifest
                segments = [directory / item["file"] for item in manifest["segments"]]
            timing = summarize(segments, seconds, production=True)
            if manifest:
                timing["recorder_video"] = manifest["video"]
                timing["recorder_video_tail_gap_ns"] = manifest["video_tail_gap_ns"]
            report["outputs"][name] = timing
            if measure_av:
                timing["av_alignment"] = production_av_alignment(segments)
            check_browser_motion(timing)
            if measure_av:
                check_production_av(timing["av_alignment"])
            assert timing["cadence_meets_target"], (
                f"Measured {timing['observed_fps']:.3f} fps (minimum {PRODUCTION_MIN_OBSERVED_FPS:g} fps)")
        except (AssertionError, KeyError, OSError, subprocess.SubprocessError, ValueError) as error:
            validation_errors[name] = str(error)
            if name not in report["outputs"]:
                report["outputs"][name] = partial_production_timing(segments, measure_av)
        if segments and name in ("program-a", "srt"):
            # Compare the same continuous Program mix before and after SRT transport.
            # Keep this measurement even when the picture or A/V pulse checks fail.
            continuity = production_audio_continuity(segments, seconds, name)
            report["outputs"][name]["audio_continuity"] = continuity
            if not continuity["meets_target"]:
                message = continuity.get("error") or (
                    f"Continuous test tones had {continuity['quiet_ms']} ms of quiet audio "
                    f"(longest interval {continuity['longest_quiet_ms']} ms)")
                validation_errors.setdefault(name, message)
    if validation_errors:
        report["validation_errors"] = validation_errors
    path = directory / "production-report.json"
    path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2), flush=True)
    if run_failure is not None:
        raise run_failure
    if validation_errors:
        raise RuntimeError(f"Production capture validation failed for {', '.join(validation_errors)}. See {path}")
    return report


def verify_production(binary, directory, seconds, measure_av=False, mediamtx=None):
    directory.mkdir(parents=True, exist_ok=False)
    system = profile_environment(directory)
    env = media_environment()
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    env["GST_DEBUG_DUMP_DOT_DIR"] = str(directory)
    if measure_av:
        env["LIVEFORGE_TRACE_PRODUCTION_FLASH"] = "1"
        env["LIVEFORGE_TRACE_PRODUCTION_RTMP"] = "1"
    runtime = run(str(binary.resolve()), "--system-check", env=env, timeout=15, stdout=subprocess.PIPE).stdout
    (directory / "system-check.json").write_bytes(runtime)
    videos, pages = make_sources(directory, seconds, production=True, measure_av=measure_av)
    with ExitStack() as sockets:
        rtmp_urls = []
        rtmp_ports = []
        for index in (1, 2):
            probe = sockets.enter_context(socket.socket())
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
            rtmp_ports.append(port)
            rtmp_urls.append(f"rtmp://127.0.0.1:{port}/live/production-{index}")
        udp = sockets.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        udp.bind(("127.0.0.1", 0))
        srt_url = f"srt://127.0.0.1:{udp.getsockname()[1]}"
    command = [str(binary.resolve()), "--video-rate", "60", "--production-profile", str(seconds),
               "--record", str(directory / "program-a.mkv"), "--record-backup", str(directory / "program-b.mkv"),
               "--local-rtmp", rtmp_urls[0], "--extra-local-rtmp", rtmp_urls[1], "--local-srt", srt_url]
    for video in videos:
        command += ["--bank-file", str(video)]
    for page in pages:
        command += ["--browser-source", str(page)]

    capture_inputs = {
        "rtmp-1": ["-listen", "1", "-i", rtmp_urls[0]],
        "rtmp-2": ["-listen", "1", "-i", rtmp_urls[1]],
        "srt": ["-f", "mpegts", "-i", srt_url + "?mode=listener"],
    }
    capture_patterns = {output: f"{output}-*.mkv" for output in capture_inputs}
    if mediamtx:
        system["rtmp_recording_backend"] = "MediaMTX fragmented MP4"
    failure = None
    with ExitStack() as cleanup:
        receivers = {}
        media_mtx_logs = {}
        if mediamtx:
            for index, port in enumerate(rtmp_ports, start=1):
                output = f"rtmp-{index}"
                target = directory / f"production-{index}.flv"
                receivers[output] = cleanup.enter_context(rtmp_receiver(port, target, None, mediamtx))
                media_mtx_logs[output] = target.with_suffix(".log")
                capture_patterns[output] = f"live/{target.stem}/*.mp4"
        for output, arguments in capture_inputs.items():
            if output in media_mtx_logs:
                continue
            log = cleanup.enter_context((directory / f"{output}.log").open("wb"))
            receiver = cleanup.enter_context(subprocess.Popen([
                "ffmpeg", "-hide_banner", "-nostdin", *arguments, "-map", "0:v:0", "-map", "0:a:0", "-c", "copy",
                "-f", "segment", "-segment_time", "60", str(directory / f"{output}-%03d.mkv"),
            ], stderr=log))
            cleanup.callback(stop_process, receiver)
            receivers[output] = receiver
        app_log = cleanup.enter_context((directory / "liveforge.log").open("wb"))
        try:
            app = cleanup.enter_context(subprocess.Popen(command, env=env, stdout=app_log, stderr=app_log))
            cleanup.callback(stop_process, app)
            status = wait_for_production(app, directory, seconds + 130, receivers)
            receiver_failures = []
            deadline = time.monotonic() + 15
            for output, receiver in receivers.items():
                # A failed start can leave listeners waiting for their first connection.
                if status != 0 and receiver.poll() is None and not any(directory.glob(capture_patterns[output])):
                    continue
                if output in media_mtx_logs:
                    finalized = wait_for_mediamtx_recording(receiver, media_mtx_logs[output], deadline)
                else:
                    try:
                        finalized = receiver.wait(timeout=max(0, deadline - time.monotonic())) == 0
                    except subprocess.TimeoutExpired:
                        finalized = False
                if not finalized:
                    receiver_failures.append(output)
            if status != 0:
                raise subprocess.CalledProcessError(status, command)
            if receiver_failures:
                raise RuntimeError(f"Capture receivers did not finalize ({', '.join(receiver_failures)}). See {directory}")
        except (subprocess.SubprocessError, RuntimeError) as error:
            failure = error
    if failure is not None:
        print((directory / "liveforge.log").read_text(encoding="utf-8", errors="replace"), end="", flush=True)
    report = analyze_production_outputs(directory, seconds, system, capture_patterns, measure_av, run_failure=failure)
    print(f"PASS eight sources, two recorders and three streams for {seconds} seconds at nominal 1080p60")
    for name, timing in report["outputs"].items():
        print(f"{name}: {timing['observed_fps']:.2f} fps, "
              f"{timing['estimated_missing_frames']} estimated missing frames, "
              f"{timing['largest_interval_ms']:.1f} ms maximum frame interval")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, help="Capture duration. Defaults to 60 for Production and 7200 for Base.")
    parser.add_argument("--production", action="store_true", help="Use the eight-source Production workload at 1080p60.")
    parser.add_argument("--measure-av", action="store_true", help="Measure flash/beep alignment in a short Production run.")
    parser.add_argument("--mediamtx", type=Path, help="Use MediaMTX to receive and record RTMP streams.")
    args = parser.parse_args()
    maximum = PRODUCTION_SECONDS if args.production else 7200
    default_seconds = 60 if args.production else maximum
    seconds = args.seconds if args.seconds is not None else default_seconds
    if not 10 <= seconds <= maximum:
        parser.error(f"--seconds must be between 10 and {maximum} for the selected workload")
    if args.measure_av and not args.production:
        parser.error("--measure-av requires --production")
    if args.mediamtx and not args.mediamtx.is_file():
        parser.error("--mediamtx requires a MediaMTX executable")
    if args.production:
        verify_production(args.binary, args.directory.resolve(), seconds,
                          args.measure_av or seconds == PRODUCTION_SECONDS, args.mediamtx)
    else:
        verify(args.binary, args.directory.resolve(), seconds, args.mediamtx)
