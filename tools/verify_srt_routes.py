#!/usr/bin/env python3
"""Receive all four SRT routes over loopback and check their independent audio and recovery."""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import shutil
import socket
import subprocess
import time

from verify_av import run
from verify_input_audio import measure_audio_continuity, recording_pcm, tone_levels
from verify_playlist import media_environment
from verify_scene import frame, sample
from verify_sync import ordered_video_packet_metrics


FREQUENCIES = (440, 620, 910, 1250)


def matches_color(pixel, picture):
    return all(value > 170 if expected else value < 45 for value, expected in zip(pixel, picture))


def verify_multiview(path):
    sample_rate = 5
    size = 320 * 180 * 3
    frames = run("ffmpeg", "-v", "error", "-i", str(path), "-an", "-vf", f"fps={sample_rate},scale=320:180",
                 "-threads", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    assert frames and len(frames) % size == 0, path
    measurements = {}
    for phase, start, end, preview, cells in (
        ("before", 1.0, 3.0, (0, 1, 0), ((1, 0, 1), (0, 1, 0))),
        ("after", 4.6, 9.4, (0, 1, 1), ((0, 1, 0), (1, 0, 1))),
    ):
        matches = []
        for index in range(round(start * sample_rate), min(round(end * sample_rate), len(frames) // size)):
            image = memoryview(frames)[index * size:(index + 1) * size]
            bars = {sample(image, x, 22) for x in range(170, 320, 20)}
            expected_cells = zip((40, 120, 200), (*cells, (0, 0, 0)))
            if (matches_color(sample(image, 80, 45), preview)
                and len(bars) >= 5 and any(max(color) > 160 for color in bars)
                and all(matches_color(sample(image, x, 135), color) for x, color in expected_cells)
                and all(105 < value < 150 for value in sample(image, 280, 135))):
                matches.append(index / sample_rate)
        assert len(matches) >= 3, (path, phase, matches)
        measurements[phase] = matches
    return measurements


def wait_for_marker(path, marker, sender, timeout=22):
    deadline = time.monotonic() + timeout
    while marker not in path.read_text(encoding="utf-8").splitlines():
        if sender.poll() is not None or time.monotonic() >= deadline:
            raise RuntimeError(f"Sender did not report {marker}. Last stages:\n{path.read_text(encoding='utf-8')}"
                               f"See {path.with_suffix('.log')}")
        time.sleep(0.1)


def kill_if_running(process):
    if process.poll() is None:
        process.kill()


def capture_info(path):
    return json.loads(run("ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", str(path),
                          stdout=subprocess.PIPE).stdout)


def verify_capture(path, bus, second, picture=None, *, align_audio=False, audio_track=None):
    streams = capture_info(path)["streams"]
    video, = [stream for stream in streams if stream["codec_type"] == "video"]
    audio_tracks = [stream for stream in streams if stream["codec_type"] == "audio"]
    if audio_track is None:
        audio, = audio_tracks
    else:
        audio = audio_tracks[audio_track]
    assert (video["codec_name"], video["width"], video["height"]) == ("h264", 1920, 1080), path
    assert (audio["codec_name"], int(audio["sample_rate"]), audio["channels"]) == ("aac", 48000, 2), path
    if picture != "multiview":
        # A short transport stream may have a single IDR on a slower encoder.
        image = frame(path, second, decode_from_start=True)
        if picture is None:
            colors = {sample(image, x, 35) for x in range(20, 320, 40)}
            assert len(colors) >= 5 and any(max(color) > 160 for color in colors), (path, colors)
        else:
            for x in (40, 160, 280):
                pixel = sample(image, x, 90)
                assert matches_color(pixel, picture), (path, x, pixel)
    amplitudes = tone_levels(recording_pcm(path, second, align_to_recording=align_audio, track=audio_track), FREQUENCIES)
    wanted = amplitudes[bus]
    assert wanted > 600 and max(value for index, value in enumerate(amplitudes) if index != bus) < wanted * .1, (
        path, amplitudes,
    )
    return dict(zip(FREQUENCIES, amplitudes))


def verify(binary, directory, routed_video=False, internal_routes=False):
    directory.mkdir(parents=True, exist_ok=False)
    routed_video = routed_video or internal_routes
    paths = []
    for frequency in FREQUENCIES[1:]:
        tone = directory / f"tone-{frequency}.wav"
        # Keep a continuous source through the receiver restart. Decoder loop
        # boundaries are exercised separately by the multitrack audio verifier.
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
            "-t", "120", str(tone))
        paths += ["--bank-file", str(tone)]
    with ExitStack() as reservations:
        sockets = [reservations.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM)) for _ in FREQUENCIES]
        for probe in sockets:
            probe.bind(("127.0.0.1", 0))
        ports = [probe.getsockname()[1] for probe in sockets]
    command = [str(binary), "--record", str(directory / "program.mkv"), *paths]
    if internal_routes:
        command.append("--srt-internal-routes-test")
    elif routed_video:
        command.append("--srt-video-sources-test")
    for port in ports:
        command += ["--srt-routes-test", str(port)]
    status = directory / "sender.out"
    with ExitStack() as active:
        stdout = active.enter_context(status.open("w"))
        stderr = active.enter_context(status.with_suffix(".log").open("w"))
        environment = media_environment() | {"QT_FORCE_STDERR_LOGGING": "1", "LIVEFORGE_TRACE_SHUTDOWN": "1"}
        sender = active.enter_context(subprocess.Popen(command, env=environment, stdout=stdout, stderr=stderr))
        active.callback(kill_if_running, sender)

        def receive(index, name, duration):
            log = active.enter_context((directory / f"{name}.log").open("w"))
            target = directory / f"{name}.ts"
            process = active.enter_context(subprocess.Popen([
                "ffmpeg", "-v", "error", "-nostdin", "-f", "mpegts", "-analyzeduration", "1000000",
                "-i", f"srt://127.0.0.1:{ports[index]}?mode=caller", "-map", "0:v:0", "-map", "0:a:0",
                "-c", "copy", "-t", str(duration), str(target),
            ], stderr=log))
            active.callback(kill_if_running, process)
            return target, process, index

        # The internal route fixture reopens a project and rebuilds its source pipelines before listening.
        wait_for_marker(status, "SRT_ROUTES_READY", sender, timeout=60 if internal_routes else 22)
        captures = [receive(index, f"srt-{index + 1}", 5 if index == 1 else 14) for index in range(len(ports))]
        wait_for_marker(status, "SRT_ROUTE_RESTARTED", sender)
        captures.append(receive(1, "srt-2-restarted", 10 if routed_video else 5))
        for target, process, _ in captures:
            if process.wait(timeout=24) != 0:
                raise RuntimeError(f"Receiver failed. See {target.with_suffix('.log')}")
        shared_captures = []
        if internal_routes:
            wait_for_marker(status, "SRT_SHARED_ROUTES_READY", sender)
            shared_captures = [receive(0, "internal-route-surviving", 10), receive(1, "internal-route-shared", 6)]
            for target, process, _ in shared_captures:
                if process.wait(timeout=24) != 0:
                    raise RuntimeError(f"Shared route receiver failed. See {target.with_suffix('.log')}")
        wait_for_marker(status, "SRT_ROUTES_FINALIZED", sender, timeout=35)
        try:
            exit_code = sender.wait(timeout=12)
        except subprocess.TimeoutExpired:
            debugger = shutil.which("gdb")
            if debugger:
                with (directory / "sender-backtrace.log").open("wb") as log:
                    try:
                        subprocess.run([debugger, "-nx", "-batch", "-p", str(sender.pid),
                                        "-ex", "thread apply all bt", "-ex", "detach"],
                                       stdout=log, stderr=subprocess.STDOUT, timeout=12)
                    except subprocess.TimeoutExpired:
                        log.write(b"\nDebugger attach timed out.\n")
            raise
        if exit_code != 0:
            raise RuntimeError(f"Sender failed. See {status.with_suffix('.log')}")
    pictures = ((None, (0, 1, 1), (1, 0, 1), (0, 1, 0), "multiview") if routed_video else (None,) * 5)
    recording = directory / "program-00000.mkv"
    report_path = directory / "report.json"
    report = {}
    if routed_video:
        audio_continuity = measure_audio_continuity(captures[-1][0], 0.5, 9)
        report["replacement_audio_continuity"] = audio_continuity
        print(f"Replacement Aux 1 audio continuity: {json.dumps(audio_continuity)}")
        info = capture_info(recording)
        _, aux = [stream for stream in info["streams"] if stream["codec_type"] == "audio"]
        assert (aux["codec_name"], int(aux["sample_rate"]), aux["channels"]) == ("pcm_s24le", 48000, 2), aux
        end = float(info["format"]["duration"]) - 0.5
        aux_pcm = measure_audio_continuity(recording, 0.5, end, track=1)
        report["recorded_aux_1_continuity"] = aux_pcm
        print(f"Aux 1 PCM continuity before AAC: {json.dumps(aux_pcm)}")
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    report.update({target.name: verify_capture(target, bus, 2.0, picture)
                   for (target, _, bus), picture in zip(captures, pictures)})
    if routed_video:
        report["multiview_layout_samples"] = verify_multiview(captures[-1][0])
        report["multiview_after_edit"] = verify_capture(captures[-1][0], 1, 8.0, "multiview")
        for capture, picture in zip(captures[2:4], pictures[2:4]):
            target, _, bus = capture
            report[f"{target.name}_during_multiview"] = verify_capture(target, bus, 11.0, picture)
        print("PASS Multiview layout and live changes, including transparency and overlapping routes")
    if internal_routes:
        for target, _, _ in shared_captures:
            info = capture_info(target)
            video = next(stream for stream in info["streams"] if stream["codec_type"] == "video")
            opening_delay = float(video["start_time"]) - float(info["format"]["start_time"])
            # A rejoining receiver can see buffered audio before its first complete GOP.
            # Bound that offset and sample both tracks on the transport clock.
            assert 0 <= opening_delay <= 3, (target, opening_delay)
            second = opening_delay + 1.0
            image = frame(target, second, decode_from_start=True)
            pixel = sample(image, 80, 45)
            assert matches_color(pixel, (0, 1, 1)), (target, pixel)
            report[target.name] = {"opening_delay_seconds": opening_delay,
                                   "audio": verify_capture(target, 1, second, "multiview", align_audio=True)}
        report["internal_route_after_peer_stop"] = verify_capture(shared_captures[0][0], 1, 8.0, "multiview", align_audio=True)
        print("PASS saved internal route choices and independent SRT publishers sharing one video feed")
    program_track = 0 if routed_video else None
    report["program_before"] = verify_capture(recording, 0, 3.0, audio_track=program_track)
    report["program_after"] = verify_capture(recording, 0, 10.0, audio_track=program_track)
    if routed_video:
        cadence = {path.name: ordered_video_packet_metrics([path], 30) for path in (captures[-1][0], recording)}
        report["video_cadence"] = cadence
        for name, measurements in cadence.items():
            print(f"{name}: {measurements['observed_fps']:.3f} fps, "
                  f"largest frame interval {measurements['largest_interval_ms']:.1f} ms")
    timeline = json.loads((directory / "program.timeline.json").read_text(encoding="utf-8"))
    assert timeline["state"] == "closed" and timeline["segments"][0]["file"] == recording.name, timeline
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if routed_video:
        assert audio_continuity["measured_ms"] == 8500 and audio_continuity["quiet_ms"] == 0, (
            "The replacement Aux 1 capture did not carry a continuous tone", audio_continuity)
    print("PASS four independent SRT receivers, route metrics, fault isolation and restart during Program recording")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--video-sources", action="store_true")
    parser.add_argument("--internal-routes", action="store_true", help="Publish through saved internal routes")
    args = parser.parse_args()
    verify(args.binary.resolve(), args.directory.resolve(), args.video_sources, args.internal_routes)
