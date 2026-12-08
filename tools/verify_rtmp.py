#!/usr/bin/env python3
"""Verify loopback RTMP reception and recording after receiver disconnect."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import socket
import subprocess
import time

from verify_av import run
from verify_input_audio import levels
from verify_sync import video_packet_metrics


PRODUCTION_STARTUP_SECONDS = 15
PRODUCTION_TAIL_SECONDS = 16
PRODUCTION_MAX_OVERLAP_SECONDS = 8 * 3600


def production_sources(directory, seconds, fps):
    paths = []
    for color, frequency in (("magenta", 750), ("blue", 1250)):
        path = directory / f"{color}.mp4"
        template = directory / f"{color}-template.mp4"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:s=640x360:r={fps}",
            "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
            "-t", "8", "-c:v", "libx264", "-c:a", "aac", str(template))
        run("ffmpeg", "-v", "error", "-stream_loop", "-1", "-i", str(template),
            "-t", str(seconds), "-c", "copy", str(path))
        paths.append(path)
    return paths


def report_recorders(directory, secondary_hd, overlap_seconds, fps):
    report = {}
    clocks = set()
    for name in ("session", "backup", "clip-iso", "library-iso"):
        metadata = json.loads((directory / f"{name}.timeline.json").read_text())
        assert metadata["state"] == "closed" and metadata["segments"], metadata
        clocks.add(metadata["clock_id"])
        video_info = metadata["video"]
        assert video_info["height"] == (720 if secondary_hd and name != "session" else 1080), metadata
        assert video_info["fps"] == fps, metadata
        recorded_frames, video_seconds = 0, 0.0
        for segment in metadata["segments"]:
            probe = json.loads(run(
                "ffprobe", "-v", "error", "-count_packets", "-show_entries",
                "stream=codec_type,nb_read_packets:format=duration", "-of", "json",
                str(directory / segment["file"]), stdout=subprocess.PIPE,
            ).stdout)
            tracks = {stream["codec_type"]: stream for stream in probe["streams"]}
            assert tracks.keys() == {"video", "audio"}, probe
            recorded_frames += int(tracks["video"]["nb_read_packets"])
            video_seconds += (segment["end_ns"] - segment["start_ns"]) / 1e9
        assert video_seconds >= overlap_seconds and 0 < recorded_frames <= video_info["encoded_frames"], (name, metadata)
        report[name] = {"height": video_info["height"], "video_seconds": round(video_seconds, 3),
                        "recorded_frames": recorded_frames, "fps": round(recorded_frames / video_seconds, 2),
                        "nominal_fps": fps,
                        "estimated_missing_frames": video_info["estimated_missing_frames"]}
        if "video_tail_gap_ns" in metadata:
            report[name]["video_tail_gap_ms"] = round(metadata["video_tail_gap_ns"] / 1e6, 1)
    assert len(clocks) == 1, clocks
    (directory / "recorder-report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


def verify_shared_aac(directory, paths):
    packet_hashes = {}
    for path in paths:
        # Normalize the AAC framing across Matroska, FLV and MPEG-TS without encoding.
        adts = run("ffmpeg", "-v", "error", "-i", str(path), "-t", "30", "-map", "0:a:0",
                   "-c", "copy", "-f", "adts", "-", stdout=subprocess.PIPE).stdout
        packets = json.loads(run(
            "ffprobe", "-v", "error", "-f", "aac", "-show_packets", "-show_entries", "packet=data_hash",
            "-show_data_hash", "sha256", "-of", "json", "-", input=adts, stdout=subprocess.PIPE,
        ).stdout)["packets"]
        packet_hashes[path.name] = {packet["data_hash"] for packet in packets}
    common = len(set.intersection(*packet_hashes.values()))
    report = {
        "unique_packets": {name: len(hashes) for name, hashes in packet_hashes.items()},
        "shared_unique_packets": common,
    }
    (directory / "shared-aac-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    # Require distinct payloads so repeated AAC silence cannot satisfy the check.
    if common < 40:
        raise RuntimeError(f"Expected at least 40 distinct Program AAC packets in all captures: {report}")
    print(f"PASS {common} distinct AAC packets reached every Program destination")


def verify_srt_listener(binary, directory, env, fps):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    tone = directory / "srt-auxiliary.wav"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=1250:sample_rate=48000",
        "-t", "35", str(tone))
    status = directory / "srt-listener.out"
    rate_options = ["--video-rate", str(fps)] if fps != 30 else []
    with status.open("w") as stdout, (directory / "srt-listener.log").open("w") as stderr, subprocess.Popen(
        [str(binary.resolve()), *rate_options, "--srt-listener-test", str(port), "--record", str(directory / "listener-program.mkv"),
         "--bank-file", str(tone)],
        env=env, stdout=stdout, stderr=stderr,
    ) as sender:
        try:
            for receiver in (1, 2):
                deadline = time.monotonic() + 16
                while f"SRT_WAITING {receiver}" not in status.read_text(encoding="utf-8").splitlines():
                    if sender.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError("SRT listener left its waiting state")
                    time.sleep(0.1)
                if receiver == 1:
                    time.sleep(8.5)
                capture = directory / f"srt-listener-{receiver}.ts"
                run("ffmpeg", "-v", "error", "-nostdin", "-f", "mpegts",
                    "-i", f"srt://127.0.0.1:{port}?mode=caller", "-map", "0", "-c", "copy",
                    "-t", "4", str(capture), timeout=15)
                codecs = json.loads(run("ffprobe", "-v", "error", "-show_entries", "stream=codec_name", "-of", "json",
                                        str(capture), stdout=subprocess.PIPE).stdout)["streams"]
                assert {stream["codec_name"] for stream in codecs} == {"h264", "aac"}, codecs
                run("ffmpeg", "-v", "error", "-xerror", "-i", str(capture), "-f", "null", "-")
                program, auxiliary = levels(capture, 0.15, (440, 1250))
                assert auxiliary > 500 and program < auxiliary * 0.05, (program, auxiliary)
            assert sender.wait(timeout=18) == 0
        finally:
            if sender.poll() is None:
                sender.kill()
    metadata = json.loads((directory / "listener-program.timeline.json").read_text())
    assert metadata["state"] == "closed" and metadata["video"]["encoded_frames"] > 250, metadata
    assert metadata["video"]["fps"] == fps, metadata
    program, auxiliary = levels(directory / "listener-program-00000.mkv", 1.0, (440, 1250))
    assert program > 500 and auxiliary < program * 0.05, (program, auxiliary)
    print("PASS SRT Aux 7 is isolated from Program across two successive callers")


def verify(binary, directory, with_srt=False, production=False, secondary_hd=False, overlap_seconds=5, fps=30, extra_rtmp=0):
    directory.mkdir(parents=True, exist_ok=False)
    if production:
        startup_seconds = PRODUCTION_STARTUP_SECONDS
        smoke_seconds = overlap_seconds + startup_seconds + PRODUCTION_TAIL_SECONDS
        # Leave time to close the recorders after the SRT capture finishes.
        capture_seconds = min(overlap_seconds + startup_seconds, smoke_seconds - 9)
        completion_seconds = startup_seconds + PRODUCTION_TAIL_SECONDS + 10
    else:
        startup_seconds, smoke_seconds, capture_seconds, completion_seconds = 8, 12, 2.8, 22
    with ExitStack() as sockets:
        endpoints = []
        for index in range(1 + extra_rtmp):
            probe = sockets.enter_context(socket.socket())
            probe.bind(("127.0.0.1", 0))
            endpoints.append(f"rtmp://127.0.0.1:{probe.getsockname()[1]}/live/verify-{index + 1}")
    captures = [directory / "receiver.flv", *(directory / f"receiver-{i + 2}.flv" for i in range(extra_rtmp))]
    received, *extra_captures = captures
    rtmp_options = ["--local-rtmp", endpoints[0]]
    for endpoint in endpoints[1:]:
        rtmp_options += ["--extra-local-rtmp", endpoint]
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    srt_options = []
    recorder_options = []
    additional_recorders = ("backup", "clip-iso", "library-iso") if production else ()
    recorders = ("session", *additional_recorders) if production else ()
    if production:
        clip, library = production_sources(directory, smoke_seconds - 2, fps)
        recorder_options = [
            "--clip", str(clip), "--bank-file", str(library), "--iso-audio",
            "--record-backup", str(directory / "backup.mkv"),
            "--iso", str(directory / "clip-iso.mkv"),
            "--second-iso", str(directory / "library-iso.mkv"),
            "--overlapping-outputs",
        ]
        if secondary_hd:
            recorder_options.append("--secondary-hd")
    with ExitStack() as cleanup:
        if with_srt or production:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.bind(("127.0.0.1", 0))
                srt_port = probe.getsockname()[1]
            srt_address = f"srt://127.0.0.1:{srt_port}"
            srt_capture = directory / "srt.ts"
            srt_log = cleanup.enter_context((directory / "srt.log").open("wb"))
            srt_receiver = cleanup.enter_context(subprocess.Popen([
                "ffmpeg", "-hide_banner", "-nostdin", "-f", "mpegts",
                "-i", f"{srt_address}?mode=listener", "-map", "0", "-c", "copy",
                "-t", str(capture_seconds),
                "-flush_packets", "1", str(srt_capture),
            ], stderr=srt_log))
            cleanup.callback(srt_receiver.kill)
            srt_options = ["--local-srt", srt_address]
        probe_options = ["-analyzeduration", "500000", "-probesize", "32768"] if production else []
        receivers = []
        for endpoint, capture in zip(endpoints, captures):
            log = cleanup.enter_context(capture.with_suffix(".log").open("wb"))
            receiver = cleanup.enter_context(subprocess.Popen([
                "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", *probe_options, "-i", endpoint,
                "-c", "copy", "-flush_packets", "1", str(capture),
            ], stderr=log))
            cleanup.callback(receiver.kill)
            receivers.append(receiver)
        receiver, *extra_receivers = receivers
        try:
            time.sleep(0.5)
            rate_options = ["--video-rate", str(fps)] if fps != 30 else []
            with subprocess.Popen([
                str(binary.resolve()), *rate_options, "--smoke", str(smoke_seconds), "--record", str(directory / "session.mkv"),
                *rtmp_options, "--expect-stream-loss", *srt_options, *recorder_options,
            ], env=env) as sender:
                try:
                    deadline = time.monotonic() + startup_seconds
                    def active_recordings():
                        paths = {}
                        for name in recorders:
                            manifest = directory / f"{name}.timeline.json"
                            if not manifest.exists():
                                continue
                            state = json.loads(manifest.read_text())
                            if state["state"] == "recording" and state["segments"]:
                                paths[name] = directory / state["segments"][-1]["file"]
                        return paths

                    def stream_active(path, minimum=20_000):
                        return path.exists() and path.stat().st_size >= minimum

                    while True:
                        waiting_for = []
                        if not all(stream_active(capture) for capture in captures):
                            waiting_for.append("RTMP media")
                        recordings = active_recordings()
                        if len(recordings) != len(recorders):
                            waiting_for.append("recorder startup")
                        if production and not stream_active(srt_capture, 188):
                            waiting_for.append("SRT media")
                        if not waiting_for:
                            break
                        if time.monotonic() > deadline or sender.poll() is not None or any(r.poll() is not None for r in receivers):
                            raise RuntimeError(f"Loopback startup incomplete ({', '.join(waiting_for)}). "
                                               f"Sender exit {sender.poll()}, RTMP receiver exits {[r.poll() for r in receivers]}.")
                        time.sleep(0.1)
                    if production:
                        deadline = time.monotonic() + overlap_seconds
                        progress = {}
                        while time.monotonic() < deadline:
                            recordings = active_recordings()
                            if (len(recordings) != len(recorders) or srt_receiver.poll() is not None
                                    or any(r.poll() is not None for r in receivers) or sender.poll() is not None):
                                raise RuntimeError("The production outputs did not remain active together")
                            now = time.monotonic()
                            outputs = {**recordings, **{path.name: path for path in captures}, "SRT": srt_capture}
                            for name, path in outputs.items():
                                size = path.stat().st_size if path.exists() else 0
                                previous, changed = progress.get(name, (None, now))
                                position = (path, size)
                                if position != previous:
                                    changed = now
                                elif now - changed > 10:
                                    raise RuntimeError(f"{name} stopped writing media during the overlap")
                                progress[name] = position, changed
                            time.sleep(0.2)
                    sizes_at_disconnect = [path.stat().st_size for path in extra_captures]
                    receiver.terminate()
                    receiver.wait(timeout=4)
                    deadline = time.monotonic() + 12
                    while any(path.stat().st_size - size < 5000 for path, size in zip(extra_captures, sizes_at_disconnect)):
                        if time.monotonic() > deadline or any(r.poll() is not None for r in extra_receivers):
                            raise RuntimeError("An additional RTMP destination stopped receiving after the first disconnected")
                        time.sleep(0.2)
                    if sender.wait(timeout=completion_seconds) != 0:
                        raise RuntimeError("Sender did not record through the stream failure")
                    if any(r.wait(timeout=5) != 0 for r in extra_receivers):
                        raise RuntimeError("An additional RTMP receiver did not close successfully")
                finally:
                    if sender.poll() is None:
                        sender.kill()
        finally:
            if receiver.poll() is None:
                receiver.kill()
        if (with_srt or production) and srt_receiver.wait(timeout=5) != 0:
            raise RuntimeError(f"SRT receiver failed. See {directory / 'srt.log'}")
    program_segments = sorted(directory.glob("session-*.mkv"))
    if not program_segments:
        raise RuntimeError("No Program recording finalized after the RTMP receiver disconnected")
    for media in [*captures, *program_segments]:
        run("ffmpeg", "-v", "error", "-i", str(media), "-f", "null", "-")
    if with_srt or production:
        tracks = json.loads(run("ffprobe", "-v", "error", "-show_entries", "stream=codec_name",
                                "-of", "json", str(srt_capture), stdout=subprocess.PIPE).stdout)["streams"]
        assert {track["codec_name"] for track in tracks} == {"h264", "aac"}, tracks
        run("ffmpeg", "-v", "error", "-i", str(srt_capture), "-f", "null", "-")
        print("PASS concurrent SRT H.264/AAC and RTMP disconnect with local recording")
        verify_srt_listener(binary, directory, env, fps)
    if production:
        report_recorders(directory, secondary_hd, overlap_seconds, fps)
        if env.get("LIVEFORGE_TEST_SHARED_AAC", "") in ("", "1"):
            backup_segment = min(directory.glob("backup-*.mkv"))
            verify_shared_aac(directory, [program_segments[0], backup_segment, *captures, srt_capture])
        streams = {f"rtmp-{index + 1}": video_packet_metrics([path], fps)
                   for index, path in enumerate(captures)}
        streams["srt"] = video_packet_metrics([srt_capture], fps)
        (directory / "stream-report.json").write_text(json.dumps(streams, indent=2) + "\n", encoding="utf-8")
        for name, timing in streams.items():
            if timing["observed_fps"] is None or timing["last_pts_seconds"] - timing["first_pts_seconds"] < overlap_seconds - 1:
                raise RuntimeError(f"{name} did not record enough video for the {overlap_seconds}-second overlap: {timing}")
        print(json.dumps(streams, indent=2))
    print(f"PASS loopback received {received.stat().st_size} bytes; recording finalized after disconnect")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--with-srt", action="store_true")
    parser.add_argument("--production", action="store_true",
                        help="Also record two Program sessions and two source ISOs, and report frame counts.")
    parser.add_argument("--secondary-hd", action="store_true", help="Use 720p for Recorder B and the two ISOs.")
    parser.add_argument("--overlap-seconds", type=int, default=5,
                        help="Seconds all selected outputs must run together.")
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30)
    parser.add_argument("--extra-rtmp", type=int, choices=range(4), default=0)
    args = parser.parse_args()
    if (args.secondary_hd or args.overlap_seconds != 5 or args.video_rate != 30 or args.extra_rtmp) and not args.production:
        parser.error("--secondary-hd, --overlap-seconds, --extra-rtmp and a non-default video rate require --production")
    if not 5 <= args.overlap_seconds <= PRODUCTION_MAX_OVERLAP_SECONDS:
        parser.error(f"Overlap must be between 5 and {PRODUCTION_MAX_OVERLAP_SECONDS} seconds")
    verify(args.binary, args.directory.resolve(), args.with_srt, args.production,
           args.secondary_hd, args.overlap_seconds, args.video_rate, args.extra_rtmp)
