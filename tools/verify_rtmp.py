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


PRODUCTION_STARTUP_SECONDS = 15
PRODUCTION_TAIL_SECONDS = 16
SMOKE_LIMIT_SECONDS = 7200


def production_sources(directory, seconds):
    paths = []
    for color, frequency in (("magenta", 750), ("blue", 1250)):
        path = directory / f"{color}.mp4"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:s=640x360:r=30",
            "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
            "-t", str(seconds), "-c:v", "libx264", "-c:a", "aac", str(path))
        paths.append(path)
    return paths


def report_recorders(directory, secondary_hd, overlap_seconds):
    report = {}
    clocks = set()
    for name in ("session", "backup", "clip-iso", "library-iso"):
        metadata = json.loads((directory / f"{name}.timeline.json").read_text())
        assert metadata["state"] == "closed" and metadata["segments"], metadata
        clocks.add(metadata["clock_id"])
        video_info = metadata["video"]
        assert video_info["height"] == (720 if secondary_hd and name != "session" else 1080), metadata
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
                        "estimated_missing_frames": video_info["estimated_missing_frames"]}
        if "video_tail_gap_ns" in metadata:
            report[name]["video_tail_gap_ms"] = round(metadata["video_tail_gap_ns"] / 1e6, 1)
    assert len(clocks) == 1, clocks
    (directory / "recorder-report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


def verify_srt_listener(binary, directory, env):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    tone = directory / "srt-auxiliary.wav"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=1250:sample_rate=48000",
        "-t", "35", str(tone))
    status = directory / "srt-listener.out"
    with status.open("w") as stdout, (directory / "srt-listener.log").open("w") as stderr, subprocess.Popen(
        [str(binary.resolve()), "--srt-listener-test", str(port), "--record", str(directory / "listener-program.mkv"),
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
    program, auxiliary = levels(directory / "listener-program-00000.mkv", 1.0, (440, 1250))
    assert program > 500 and auxiliary < program * 0.05, (program, auxiliary)
    print("PASS SRT Aux 7 is isolated from Program across two successive callers")


def verify(binary, directory, with_srt=False, production=False, secondary_hd=False, overlap_seconds=5):
    directory.mkdir(parents=True, exist_ok=False)
    if production:
        startup_seconds = PRODUCTION_STARTUP_SECONDS
        smoke_seconds = min(overlap_seconds + startup_seconds + PRODUCTION_TAIL_SECONDS, SMOKE_LIMIT_SECONDS)
        # Leave time to close the recorders after the SRT capture finishes.
        capture_seconds = min(overlap_seconds + startup_seconds, smoke_seconds - 9)
        completion_seconds = startup_seconds + PRODUCTION_TAIL_SECONDS + 10
    else:
        startup_seconds, smoke_seconds, capture_seconds, completion_seconds = 8, 12, 2.8, 22
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    endpoint = f"rtmp://127.0.0.1:{port}/live/verify"
    received = directory / "receiver.flv"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    srt_options = []
    recorder_options = []
    additional_recorders = ("backup", "clip-iso", "library-iso") if production else ()
    if production:
        clip, library = production_sources(directory, smoke_seconds - 2)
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
        log = cleanup.enter_context((directory / "receiver.log").open("wb"))
        probe_options = ["-analyzeduration", "500000", "-probesize", "32768"] if production else []
        receiver = cleanup.enter_context(subprocess.Popen([
            "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", *probe_options, "-i", endpoint,
            "-c", "copy", "-flush_packets", "1", str(received),
        ], stderr=log))
        try:
            time.sleep(0.5)
            with subprocess.Popen([
                str(binary.resolve()), "--smoke", str(smoke_seconds), "--record", str(directory / "session.mkv"),
                "--local-rtmp", endpoint, "--expect-stream-loss", *srt_options, *recorder_options,
            ], env=env) as sender:
                try:
                    deadline = time.monotonic() + startup_seconds
                    def branches_active():
                        for name in additional_recorders:
                            manifest = directory / f"{name}.timeline.json"
                            if not manifest.exists() or json.loads(manifest.read_text())["state"] != "recording":
                                return False
                        return True

                    def stream_active(path, minimum=20_000):
                        return path.exists() and path.stat().st_size >= minimum

                    while True:
                        waiting_for = []
                        if not stream_active(received):
                            waiting_for.append("RTMP media")
                        if not branches_active():
                            waiting_for.append("recorder startup")
                        if production and not stream_active(srt_capture, 188):
                            waiting_for.append("SRT media")
                        if not waiting_for:
                            break
                        if time.monotonic() > deadline or sender.poll() is not None or receiver.poll() is not None:
                            raise RuntimeError(f"Loopback startup incomplete ({', '.join(waiting_for)}). "
                                               f"Sender exit {sender.poll()}, RTMP receiver exit {receiver.poll()}.")
                        time.sleep(0.1)
                    if production:
                        deadline = time.monotonic() + overlap_seconds
                        while time.monotonic() < deadline:
                            if (not branches_active() or srt_receiver.poll() is not None
                                    or receiver.poll() is not None or sender.poll() is not None):
                                raise RuntimeError("The production outputs did not remain active together")
                            time.sleep(0.2)
                    receiver.terminate()
                    receiver.wait(timeout=4)
                    if sender.wait(timeout=completion_seconds) != 0:
                        raise RuntimeError("Sender did not record through the stream failure")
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
    for media in [received, *program_segments]:
        run("ffmpeg", "-v", "error", "-i", str(media), "-f", "null", "-")
    if with_srt or production:
        tracks = json.loads(run("ffprobe", "-v", "error", "-show_entries", "stream=codec_name",
                                "-of", "json", str(srt_capture), stdout=subprocess.PIPE).stdout)["streams"]
        assert {track["codec_name"] for track in tracks} == {"h264", "aac"}, tracks
        run("ffmpeg", "-v", "error", "-i", str(srt_capture), "-f", "null", "-")
        print("PASS concurrent SRT H.264/AAC and RTMP disconnect with local recording")
        verify_srt_listener(binary, directory, env)
    if production:
        report_recorders(directory, secondary_hd, overlap_seconds)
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
                        help="Seconds all six production outputs must run together.")
    args = parser.parse_args()
    if (args.secondary_hd or args.overlap_seconds != 5) and not args.production:
        parser.error("--secondary-hd and --overlap-seconds require --production")
    max_overlap_seconds = SMOKE_LIMIT_SECONDS - PRODUCTION_TAIL_SECONDS
    if not 5 <= args.overlap_seconds <= max_overlap_seconds:
        parser.error(f"Overlap must be between 5 and {max_overlap_seconds} seconds")
    verify(args.binary, args.directory.resolve(), args.with_srt, args.production,
           args.secondary_hd, args.overlap_seconds)
