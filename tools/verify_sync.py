#!/usr/bin/env python3
"""Measure flash/beep alignment through the real Program recorder."""

import argparse
from collections import Counter
import heapq
from itertools import pairwise
import json
import math
import os
from pathlib import Path
import re
import subprocess

from verify_av import run


def log(source, *arguments):
    return run("ffmpeg", "-hide_banner", *source, *arguments,
               "-f", "null", "-", stderr=subprocess.PIPE, text=True).stderr


def match_events(flashes, beeps, window, expected_delay=0.0):
    offsets, unmatched_flashes, unmatched_beeps = [], [], []
    video, audio = iter(flashes), iter(beeps)
    flash, beep = next(video, None), next(audio, None)
    while flash is not None and beep is not None:
        error = beep - flash - expected_delay
        if abs(error) <= window:
            offsets.append(round(1000 * (beep - flash), 2))
            flash, beep = next(video, None), next(audio, None)
        elif error > 0:
            unmatched_flashes.append(flash)
            flash = next(video, None)
        else:
            unmatched_beeps.append(beep)
            beep = next(audio, None)
    if flash is not None:
        unmatched_flashes.extend([flash, *video])
    if beep is not None:
        unmatched_beeps.extend([beep, *audio])
    return offsets, unmatched_flashes, unmatched_beeps


def white_frames(source):
    scan = log(source, "-an", "-vf",
               "scale=1:1,signalstats,metadata=select:key=lavfi.signalstats.YAVG:value=220:function=greater,showinfo")
    return [float(value) for value in re.findall(r"pts_time:([\d.]+)", scan)]


def flash_times(frames):
    return [current for previous, current in zip([-10.0, *frames], frames) if current - previous > 0.25]


def beep_times(source):
    audio = log(source, "-vn", "-af", "silencedetect=n=-25dB:d=0.3")
    events = re.findall(r"silence_(start|end): ([\d.]+)", audio)
    # silencedetect also closes its final silent interval at EOF.
    return [float(value) for (event, value), (next_event, _) in pairwise(events)
            if event == "end" and next_event == "start"]


def record_video_interval(intervals, discontinuities, before, after, gap_threshold_ms):
    duration = round((after - before) * 1000, 3)
    if duration < 0:
        return False
    intervals[duration] += 1
    if duration < gap_threshold_ms:
        return True
    event = (duration, before, after)
    if len(discontinuities) < 10:
        heapq.heappush(discontinuities, event)
    elif event > discontinuities[0]:
        heapq.heapreplace(discontinuities, event)
    return True


def inspect_video_packets(segments, fps):
    timestamps = []
    starts = []
    for segment in segments:
        output = run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets",
                     "-show_entries", "packet=pts_time:format=start_time", "-of", "json", str(segment),
                     stdout=subprocess.PIPE).stdout
        probe = json.loads(output)
        start = probe.get("format", {}).get("start_time")
        starts.append(float(start) if start not in (None, "N/A") else None)
        timestamps.extend(float(packet["pts_time"]) for packet in probe.get("packets", [])
                          if "pts_time" in packet)
    timestamps.sort()
    # Segment timestamps stay on the recorder clock. Sorting also accounts for encoded frame reordering.
    intervals = Counter()
    discontinuities = []
    gap_threshold_ms = 1500 / fps
    for before, after in pairwise(timestamps):
        record_video_interval(intervals, discontinuities, before, after, gap_threshold_ms)
    first = timestamps[0] if timestamps else None
    last = timestamps[-1] if timestamps else None
    return summarize_video_intervals(len(timestamps), first, last, intervals, discontinuities, fps), starts


def summarize_video_intervals(packets, first, last, intervals, discontinuities, fps):
    gap_percentiles = {}
    gap_count = sum(intervals.values())
    cumulative_count = 0
    percentile_ranks = [(p, math.ceil(gap_count * p / 100)) for p in (50, 95, 99)]
    for interval, count in sorted(intervals.items()):
        cumulative_count += count
        for percentile, rank in percentile_ranks:
            if cumulative_count >= rank:
                gap_percentiles.setdefault(f"p{percentile}", interval)
    span = last - first if packets else 0
    return {
        "packets_with_pts": packets,
        "nominal_fps": fps,
        "observed_fps": round((packets - 1) / span, 3) if span > 0 else None,
        "first_pts_seconds": first,
        "last_pts_seconds": last,
        "largest_interval_ms": max(intervals) if intervals else None,
        "interval_percentiles_ms": gap_percentiles,
        "intervals_over_1_5_frames": sum(count for interval, count in intervals.items() if interval > 1500 / fps),
        "largest_discontinuities": [
            {"previous_pts_seconds": before, "next_pts_seconds": after, "duration_ms": duration,
             "estimated_missing_frames": math.floor(duration * fps / 1000 + 0.5) - 1}
            for duration, before, after in sorted(discontinuities, reverse=True)
        ],
        "estimated_missing_frames": sum(count * (math.floor(interval * fps / 1000 + 0.5) - 1)
                                        for interval, count in intervals.items() if interval >= 1500 / fps),
        "duplicate_pts_packets": intervals[0],
    }


def video_packet_metrics(segments, fps):
    metrics, _ = inspect_video_packets(segments, fps)
    return metrics


def ordered_video_packet_metrics(segments, fps):
    """Measure zero-latency streams without retaining every packet timestamp."""
    intervals = Counter()
    discontinuities = []
    gap_threshold_ms = 1500 / fps
    first = previous = None
    packets = backwards = 0
    for segment in segments:
        command = ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets",
                   "-show_entries", "packet=pts_time", "-of", "csv=p=0", str(segment)]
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
                    elif not record_video_interval(intervals, discontinuities, previous, current, gap_threshold_ms):
                        backwards += 1
                    previous = current
            finally:
                probe.stdout.close()
            if probe.wait():
                raise subprocess.CalledProcessError(probe.returncode, command)
    timing = summarize_video_intervals(packets, first, previous, intervals, discontinuities, fps)
    timing["non_monotonic_pts_packets"] = backwards
    if backwards:
        timing["observed_fps"] = None
    return timing


def verify(binary, directory, seconds=9, period=10, first_pulse=3.0, compare_iso=False, audio_delay_ms=0,
           fixture=None, fps=30, bank_route=None, iso_audio=False, bank_aux=False):
    directory.mkdir(parents=True, exist_ok=False)
    clip = fixture.resolve() if fixture else directory / "flash-beep.mp4"
    if fixture is None:
        flash = f"gte(t,{first_pulse})*lt(mod(t-{first_pulse},{period}),0.13)"
        beep = f"gte(t\\,{first_pulse})*lt(mod(t-{first_pulse}\\,{period})\\,0.13)"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i",
            f"color=c=black:s=640x360:r={fps},"
            f"drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='{flash}'",
            "-f", "lavfi", "-i", f"aevalsrc=({beep})*0.65*sin(2*PI*1000*t):s=48000",
            "-t", str(seconds - 1), "-c:v", "libx264", "-c:a", "aac", str(clip))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    iso_options = ["--iso", str(directory / "clip-iso.mkv"), "--iso-throughout"] if compare_iso else []
    if iso_audio and not bank_route:
        iso_options.append("--iso-audio")
    delay_options = ["--program-audio-delay", str(audio_delay_ms)] if audio_delay_ms else []
    rate_options = ["--video-rate", str(fps)] if fps != 30 else []
    source_options = ["--bank-file", str(clip), "--bank-sync-route", bank_route] if bank_route else ["--clip", str(clip)]
    if bank_aux:
        source_options.append("--bank-sync-aux")
    run(str(binary.resolve()), *rate_options, "--smoke", str(seconds), "--record", str(directory / "sync.mkv"),
        *source_options, *iso_options, *delay_options, env=env, timeout=seconds + 35)
    if bank_aux:
        manifest = json.loads((directory / "sync.timeline.json").read_text(encoding="utf-8"))
        assert manifest["audio"] == "aux1", manifest
    if rate_options:
        for stem in ("sync", "clip-iso") if compare_iso else ("sync",):
            manifest = json.loads((directory / f"{stem}.timeline.json").read_text(encoding="utf-8"))
            assert manifest["video"]["fps"] == fps, manifest
    return analyze(directory, seconds, period, first_pulse, compare_iso, audio_delay_ms, iso_audio)


def write_segment_concat(listing, segments, starts=None):
    with listing.open("w") as concat:
        concat.write("ffconcat version 1.0\n")
        for index, path in enumerate(segments):
            concat.write(f"file {path.name}\n")
            if starts and index + 1 < len(starts):
                # Use the recording clock interval; container duration includes audio padding.
                concat.write(f"duration {starts[index + 1] - starts[index]:.6f}\n")


def analyze(directory, seconds, period, first_pulse, compare_iso, audio_delay_ms, iso_audio=False):
    segments = sorted(directory.glob("sync-*.mkv"))
    if not segments:
        raise RuntimeError("No Program recording")
    manifest = directory / "sync.timeline.json"
    metadata = None
    marker_gaps_ms = []
    invalid_markers = []
    out_of_order_markers = []
    if manifest.exists():
        metadata = json.loads(manifest.read_text())
        assert metadata["state"] == "closed", metadata
        markers = metadata["segments"]
        assert [segment["file"] for segment in markers] == [path.name for path in segments], markers
        for segment in markers:
            start, end = segment.get("start_ns"), segment.get("end_ns")
            if not isinstance(start, int) or not isinstance(end, int) or not 0 <= start < end:
                invalid_markers.append(segment)
        for before, after in zip(markers, markers[1:]):
            before_start, after_start = before.get("start_ns"), after.get("start_ns")
            if isinstance(before_start, int) and isinstance(after_start, int) and before_start >= after_start:
                out_of_order_markers.append([before["file"], after["file"]])
            if isinstance(before.get("end_ns"), int) and isinstance(after_start, int):
                marker_gaps_ms.append((after_start - before["end_ns"]) / 1_000_000)
    program_video = metadata.get("video", {}) if metadata else {}
    program_packets, starts = inspect_video_packets(segments, program_video.get("fps", 30))
    shared_timestamps = all(start is not None for start in starts) and all(
        before < after for before, after in zip(starts, starts[1:])
    )
    event_origin = starts[0] if shared_timestamps else 0.0
    listing = directory / "segments.ffconcat"
    write_segment_concat(listing, segments, starts if shared_timestamps else None)
    source = ["-f", "concat", "-i", str(listing)]
    flashes = [event_origin + flash for flash in flash_times(white_frames(source))]
    beeps = [event_origin + time for time in beep_times(source)]
    expected_delay = audio_delay_ms / 1000
    offsets, unmatched_flashes, unmatched_beeps = match_events(flashes, beeps, min(period / 2, 0.5), expected_delay)
    expected = 1 + int((seconds - first_pulse - 3) // period)
    absolute_offsets = sorted(map(abs, offsets))
    p95_index = (95 * len(absolute_offsets) + 99) // 100 - 1
    result = {"seconds": seconds, "period": period, "segments": len(segments), "program_audio_delay_ms": audio_delay_ms,
              "first_pulse_seconds": first_pulse,
              "flashes": len(flashes), "beeps": len(beeps), "expected_at_least": expected,
              "program_flash_seconds": flashes, "program_beep_seconds": beeps,
              "unmatched_video_seconds": unmatched_flashes, "unmatched_audio_seconds": unmatched_beeps,
              "audio_minus_video_ms": offsets,
              "absolute_av_offset_p95_ms": absolute_offsets[p95_index] if offsets else None,
              "absolute_av_offset_max_ms": absolute_offsets[-1] if offsets else None,
              "program_segment_marker_gaps_ms": marker_gaps_ms,
              "program_invalid_segment_markers": invalid_markers,
              "program_out_of_order_segment_markers": out_of_order_markers,
              "program_events_use_recorded_timestamps": shared_timestamps}
    if metadata:
        result["recorded_audio_bus"] = metadata.get("audio", "program")
        result["program_video"] = program_video
        result["program_video_tail_gap_ns"] = metadata.get("video_tail_gap_ns")
    result["program_video_packets"] = program_packets
    iso_missing = []
    if compare_iso:
        iso = json.loads((directory / "clip-iso.timeline.json").read_text())
        if not metadata or iso["clock_id"] != metadata["clock_id"] or iso["state"] != "closed":
            raise RuntimeError("Program and ISO did not finalize on the same recording clock")
        result["iso_video"] = iso.get("video", {})
        result["iso_video_tail_gap_ns"] = iso.get("video_tail_gap_ns")
        delay = (iso["offset_ns"] - metadata["offset_ns"]) / 1e9
        iso_segments = [directory / marker["file"] for marker in iso["segments"]]
        result["iso_video_packets"] = video_packet_metrics(iso_segments, result["iso_video"].get("fps", 30))
        iso_frames = sorted(delay + frame for segment in iso_segments for frame in
                            white_frames(["-copyts", "-i", str(segment)]))
        iso_flashes = flash_times(iso_frames)
        iso_offsets, _, iso_missing = match_events(iso_flashes, beeps, 0.5, expected_delay)
        video_path_offsets, _, _ = match_events(iso_flashes, flashes, 0.5)
        result["iso_flashes_on_program_clock_seconds"] = iso_flashes
        result["program_audio_minus_iso_video_ms"] = iso_offsets
        result["program_video_minus_iso_video_ms"] = video_path_offsets
        result["audio_pulses_missing_from_iso_seconds"] = iso_missing
        result["audio_pulses_visible_only_in_iso_seconds"] = [
            beep for beep in unmatched_beeps if any(abs(beep - flash - expected_delay) <= 0.5 for flash in iso_flashes)
        ]
        if iso.get("audio") == "source":
            iso_beeps = sorted(delay + time for segment in iso_segments for time in
                               beep_times(["-copyts", "-i", str(segment)]))
            offsets_iso, iso_flashes_only, iso_beeps_only = match_events(iso_flashes, iso_beeps, 0.5)
            audio_path_offsets, _, _ = match_events(iso_beeps, beeps, 0.5, expected_delay)
            result.update(iso_beeps_on_program_clock_seconds=iso_beeps, iso_audio_minus_video_ms=offsets_iso,
                          program_audio_minus_iso_audio_ms=audio_path_offsets,
                          iso_unmatched_video_seconds=iso_flashes_only, iso_unmatched_audio_seconds=iso_beeps_only)
    report = directory / "sync-report.json"
    report.write_text(json.dumps(result, indent=2) + "\n")
    if iso_audio and (len(result.get("iso_audio_minus_video_ms", [])) < expected
                      or result.get("iso_unmatched_video_seconds") or result.get("iso_unmatched_audio_seconds")):
        raise RuntimeError(f"ISO source audio did not match all expected video pulses. See {report}")

    for name in ("program", "iso"):
        packets = result.get(f"{name}_video_packets")
        if packets is None:
            continue
        tail = result.get(f"{name}_video_tail_gap_ns")
        tail_summary = "unavailable" if tail is None else f"{tail / 1e6:.1f} ms"
        label = name.upper()
        if name == "program" and result.get("recorded_audio_bus") == "aux1":
            label = "PROGRAM PICTURE / AUX 1 AUDIO"
        print(f"{label}: {packets['packets_with_pts']} video packets, "
              f"observed fps {packets['observed_fps']}, "
              f"final timestamp {packets['last_pts_seconds']} s, "
              f"largest interval {packets['largest_interval_ms']} ms, stop gap {tail_summary}")
    print(f"Matched A/V events: {len(offsets)} of at least {expected}; "
          f"unpaired video {len(unmatched_flashes)}, unpaired audio {len(unmatched_beeps)}, "
          f"audio pulses missing from ISO {len(iso_missing)}")
    if invalid_markers or out_of_order_markers:
        raise RuntimeError(f"Program segment markers are invalid or out of order in {report}")
    if any(abs(gap) >= 100 for gap in marker_gaps_ms):
        raise RuntimeError(f"Program segment marker gap or overlap reached 100 ms in {report}")
    if len(offsets) < expected or unmatched_flashes or unmatched_beeps or iso_missing:
        raise RuntimeError(f"Unpaired or missing events in {report}")
    print(f"A/V across {len(offsets)} events: {min(offsets):+.1f} to {max(offsets):+.1f} ms")
    if iso_offsets := result.get("iso_audio_minus_video_ms"):
        print(f"ISO A/V across {len(iso_offsets)} events: {min(iso_offsets):+.1f} to {max(iso_offsets):+.1f} ms")
    return result


def measure_delay_increase(report, baseline):
    parameters = ("seconds", "period", "first_pulse_seconds", "expected_at_least")
    if (baseline.get("program_audio_delay_ms") != 0
            or any(baseline.get(name) != report[name] for name in parameters)
            or baseline.get("program_video", {}).get("fps") != report.get("program_video", {}).get("fps")):
        raise ValueError("Use a zero-delay source ISO baseline from the same pulse fixture and video rate.")
    reference = baseline.get("program_audio_minus_iso_audio_ms", [])
    delayed = report.get("program_audio_minus_iso_audio_ms", [])
    if len(reference) != len(delayed) or len(reference) < report["expected_at_least"]:
        raise ValueError("The source ISO must match each Program audio pulse in both recordings.")
    return [round(after - before, 2) for before, after in zip(reference, delayed)]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, nargs="?")
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, default=9)
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30, help="Set the clip and engine rate when recording.")
    parser.add_argument("--period", type=int, default=10)
    parser.add_argument("--first-pulse", type=float, default=3.0,
                        help="First flash/beep in the input, to position pulses near a segment boundary.")
    parser.add_argument("--tolerance-ms", type=float, default=40,
                        help="Maximum A/V error from the configured Program delay or zero delay in the source ISO.")
    parser.add_argument("--program-audio-delay", type=int, default=0, metavar="MS")
    parser.add_argument("--audio-delay-baseline", type=Path,
                        help="Zero-delay sync-report.json with source ISO audio from the same fixture.")
    parser.add_argument("--compare-iso", action="store_true",
                        help="Record the input in parallel to locate flashes missing from Program.")
    parser.add_argument("--compare-iso-audio", action="store_true",
                        help="Record isolated video and source audio to compare playback with Program.")
    parser.add_argument("--fixture", type=Path, help="Reuse a generated clip with the same duration and pulse settings.")
    parser.add_argument("--bank-route", choices=("direct", "canvas"), help="Measure a media-bank input with or without an input canvas.")
    parser.add_argument("--bank-aux", action="store_true", help="Record Aux 1 audio for a media-bank input.")
    parser.add_argument("--analyze-only", action="store_true", help="Analyze recordings already saved in the directory.")
    args = parser.parse_args()
    if not 9 <= args.seconds <= 7200 or args.period < 2:
        parser.error("duration must be 9–7200 seconds and period at least 2 seconds")
    if not 3 <= args.first_pulse <= args.seconds - 3:
        parser.error("first pulse must fall between second 3 and three seconds before the end")
    if not 0 <= args.program_audio_delay <= 500:
        parser.error("Program audio delay must be between 0 and 500 ms")
    if args.audio_delay_baseline and (not args.compare_iso_audio or not args.program_audio_delay
                                     or not (args.analyze_only or args.fixture)):
        parser.error("A delay baseline requires a positive Program delay, source ISO audio and the baseline fixture.")
    if args.audio_delay_baseline and not args.audio_delay_baseline.is_file():
        parser.error("the delay baseline report does not exist")
    if args.fixture is not None and not args.fixture.is_file():
        parser.error("the fixture file does not exist")
    if args.bank_aux and (not args.bank_route or args.analyze_only):
        parser.error("--bank-aux requires recording with --bank-route")
    compare_iso = args.compare_iso or args.compare_iso_audio
    if args.analyze_only:
        report = analyze(args.directory.resolve(), args.seconds, args.period, args.first_pulse,
                         compare_iso, args.program_audio_delay, args.compare_iso_audio)
    else:
        if args.binary is None:
            parser.error("a LiveForge binary is required to record a session")
        report = verify(args.binary, args.directory.resolve(), args.seconds, args.period, args.first_pulse,
                        compare_iso, args.program_audio_delay, args.fixture, args.video_rate, args.bank_route,
                        args.compare_iso_audio, args.bank_aux)
    errors = [abs(offset - args.program_audio_delay) for offset in report["audio_minus_video_ms"]]
    if args.compare_iso_audio:
        errors.extend(abs(offset) for offset in report["iso_audio_minus_video_ms"])
    if args.audio_delay_baseline:
        baseline = json.loads(args.audio_delay_baseline.read_text(encoding="utf-8"))
        increases = measure_delay_increase(report, baseline)
        report["program_audio_delay_increase_ms"] = increases
        (args.directory / "sync-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"Program audio delay increase against source ISO: {min(increases):+.1f} to {max(increases):+.1f} ms")
        errors.extend(abs(increase - args.program_audio_delay) for increase in increases)
    raise SystemExit(max(errors) > args.tolerance_ms)
