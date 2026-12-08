#!/usr/bin/env python3
"""Exercise the 1080p Program graph offscreen and inspect its recording."""
import argparse
from datetime import datetime, timedelta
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
                            "-ex", "set debuginfod enabled off", "-ex", "thread 1", "-ex", "bt 60",
                            "-ex", "thread apply all bt 20"],
                           stdout=output, stderr=subprocess.STDOUT, timeout=20, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f"Could not collect the backtrace: {error}", file=sys.stderr)


def pixel(file, second):
    return run(
        "ffmpeg", "-v", "error", "-i", str(file), "-ss", str(second),
        "-frames:v", "1", "-vf", "scale=1:1", "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout


def offscreen_environment():
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    return env


def verify(binary, directory, seconds, fps=30):
    directory.mkdir(parents=True, exist_ok=True)
    env = offscreen_environment()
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


def verify_segments(binary, directory):
    directory.mkdir(parents=True, exist_ok=True)
    env = offscreen_environment()
    env.update(LIVEFORGE_TEST_RECORDING_MESSAGE_LOSS='0', LIVEFORGE_TEST_RECORDING_STALE_CLOSE='0')
    clip = directory / 'motion.mp4'
    run('ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30',
        '-c:v', 'libx264', '-preset', 'ultrafast', '-t', '12', str(clip))
    cases = (('time', 7, 2, 0, {}), ('size', 10, 0, 1, {}),
             ('size-forwarded', 10, 0, 1, {'LIVEFORGE_TEST_RECORDING_MESSAGE_LOSS': '1'}),
             ('size-stale-close', 10, 0, 1, {'LIVEFORGE_TEST_RECORDING_STALE_CLOSE': '1'}))
    for name, seconds, limit_seconds, limit_mib, faults in cases:
        test_env = {**env, **faults}
        run(str(binary), '--smoke', str(seconds), '--clip', str(clip), '--record', str(directory / f'{name}.mkv'),
            '--segment-seconds', str(limit_seconds), '--segment-mib', str(limit_mib), env=test_env, timeout=seconds + 20)
        manifest = json.loads((directory / f'{name}.timeline.json').read_text(encoding='utf-8'))
        assert manifest['state'] == 'closed' and len(manifest['segments']) > 1, manifest
        assert manifest['segment_limits'] == {'time_ns': limit_seconds * 10**9, 'bytes': limit_mib * 1024**2}, manifest
        epoch = datetime.fromisoformat(manifest['clock_utc'])
        for segment in manifest['segments']:
            file = directory / segment['file']
            assert segment['bytes'] == file.stat().st_size > 0, segment
            assert segment['end_ns'] > segment['start_ns'], segment
            started = datetime.fromisoformat(segment['start_utc'])
            position = (manifest['offset_ns'] + segment['start_ns']) / 1000
            assert abs(started - (epoch + timedelta(microseconds=position))) < timedelta(milliseconds=2), segment
            assert segment['utc_offset_seconds'] == started.astimezone().utcoffset().total_seconds(), segment
            if name == 'size-stale-close':
                packets = json.loads(run('ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_packets',
                                         '-show_entries', 'packet=pts_time,duration_time', '-of', 'json', str(file),
                                         stdout=subprocess.PIPE).stdout)['packets']
                starts = [float(packet['pts_time']) for packet in packets]
                ends = [start + float(packet.get('duration_time', 1 / 30)) for start, packet in zip(starts, packets)]
                recorded_ns = round((max(ends) - min(starts)) * 1e9)
                assert abs(recorded_ns - (segment['end_ns'] - segment['start_ns'])) <= 67_000_000, (segment, recorded_ns)
        for left, right in zip(manifest['segments'], manifest['segments'][1:]):
            assert abs(right['start_ns'] - left['end_ns']) <= 67_000_000, (left, right)
        print(f"PASS {name}-limited rollover, continuity, UTC and file sizes across {len(manifest['segments'])} segments")
    incomplete = directory / 'unconfirmed.mkv'
    result = subprocess.run((str(binary), '--smoke', '4', '--clip', str(clip), '--record', str(incomplete)),
                            env={**env, 'LIVEFORGE_TEST_RECORDING_MESSAGE_LOSS': '2'},
                            capture_output=True, timeout=22)
    manifest = json.loads(incomplete.with_suffix('.timeline.json').read_text(encoding='utf-8'))
    assert result.returncode == 4 and manifest['state'] == 'error', (result, manifest)
    assert any('end_ns' not in segment for segment in manifest['segments']), manifest
    print('PASS recording remains in error when a segment lacks its close confirmation')


def verify_mezzanine(binary, directory):
    directory.mkdir(parents=True, exist_ok=True)
    clip = directory / "source.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30", "-f", "lavfi", "-i",
        "sine=frequency=600:sample_rate=48000", "-t", "8", "-c:v", "libx264", "-c:a", "aac", str(clip))
    for profile, width, height in ((2, 1920, 1080), (3, 1280, 720)):
        name = f"mezzanine-{height}p"
        run(str(binary), "--smoke", "6", "--program-profile", str(profile), "--secondary-profile", str(profile),
            "--segment-seconds", "2", "--segment-mib", "0", "--clip", str(clip), "--iso-audio",
            "--record", str(directory / f"{name}-program.mkv"), "--iso", str(directory / f"{name}-iso.mkv"),
            env=offscreen_environment(), timeout=28)
        program = check_mezzanine_recording(directory / f"{name}-program.timeline.json", width, height, "program")
        iso = check_mezzanine_recording(directory / f"{name}-iso.timeline.json", width, height, "source")
        assert program["clock_id"] == iso["clock_id"], (program, iso)


def check_mezzanine_recording(manifest, width, height, expected_audio):
    timeline = json.loads(manifest.read_text(encoding="utf-8"))
    assert timeline["state"] == "closed" and len(timeline["segments"]) >= 2, timeline
    assert timeline["video"]["intra_only"] is True and timeline["audio"] == expected_audio, timeline
    for segment in timeline["segments"]:
        recording = manifest.parent / segment["file"]
        tracks = json.loads(run("ffprobe", "-v", "error", "-show_streams", "-of", "json", str(recording),
                                stdout=subprocess.PIPE).stdout)["streams"]
        video = next(track for track in tracks if track["codec_type"] == "video")
        audio = next(track for track in tracks if track["codec_type"] == "audio")
        assert (video["codec_name"], video["width"], video["height"]) == ("h264", width, height), video
        assert (audio["codec_name"], audio["sample_rate"], audio["channels"]) == ("pcm_s24le", "48000", 2), audio
        packets = json.loads(run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets",
                                 "-show_entries", "packet=flags", "-of", "json", str(recording),
                                 stdout=subprocess.PIPE).stdout)["packets"]
        assert packets and all("K" in packet["flags"] for packet in packets), recording
    print(f"PASS {manifest.stem} with all-intra H.264 and stereo 24-bit PCM across {len(timeline['segments'])} segments")
    return timeline


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--directory", type=Path)
    parser.add_argument("--seconds", type=int, default=6)
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--segments", action="store_true", help="Verify time- and size-limited recording segments.")
    mode.add_argument("--mezzanine", action="store_true", help="Verify both mezzanine recording profiles.")
    args = parser.parse_args()
    def verify_output(directory):
        if args.segments:
            verify_segments(args.binary.resolve(), directory)
        elif args.mezzanine:
            verify_mezzanine(args.binary.resolve(), directory)
        else:
            verify(args.binary.resolve(), directory, args.seconds, args.video_rate)
    if args.directory:
        verify_output(args.directory.resolve())
    else:
        with tempfile.TemporaryDirectory(prefix="liveforge-av-") as temporary:
            verify_output(Path(temporary))
