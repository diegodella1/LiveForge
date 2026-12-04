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


def production_sources(directory):
    paths = []
    for color, frequency in (("magenta", 750), ("blue", 1250)):
        path = directory / f"{color}.mp4"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:s=640x360:r=30",
            "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
            "-t", "19", "-c:v", "libx264", "-c:a", "aac", str(path))
        paths.append(path)
    return paths


def report_recorders(directory, secondary_hd):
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
        assert video_seconds > 5 and 0 < recorded_frames <= video_info["encoded_frames"], (name, metadata)
        report[name] = {"height": video_info["height"], "video_seconds": round(video_seconds, 3),
                        "recorded_frames": recorded_frames, "fps": round(recorded_frames / video_seconds, 2),
                        "estimated_missing_frames": video_info["estimated_missing_frames"]}
        if "video_tail_gap_ns" in metadata:
            report[name]["video_tail_gap_ms"] = round(metadata["video_tail_gap_ns"] / 1e6, 1)
    assert len(clocks) == 1, clocks
    (directory / "recorder-report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


def verify(binary, directory, with_srt=False, production=False, secondary_hd=False):
    directory.mkdir(parents=True, exist_ok=False)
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
        clip, library = production_sources(directory)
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
                "-t", "12" if production else "2.8", str(srt_capture),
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
                str(binary.resolve()), "--smoke", "21" if production else "12", "--record", str(directory / "session.mkv"),
                "--local-rtmp", endpoint, "--expect-stream-loss", *srt_options, *recorder_options,
            ], env=env) as sender:
                try:
                    deadline = time.monotonic() + 8
                    def branches_active():
                        for name in additional_recorders:
                            manifest = directory / f"{name}.timeline.json"
                            if not manifest.exists() or json.loads(manifest.read_text())["state"] != "recording":
                                return False
                        return True

                    while not received.exists() or received.stat().st_size < 20_000 or not branches_active():
                        if time.monotonic() > deadline or sender.poll() is not None or receiver.poll() is not None:
                            raise RuntimeError("Loopback receiver did not receive media")
                        time.sleep(0.1)
                    if production:
                        time.sleep(5)
                        if not branches_active() or srt_receiver.poll() is not None:
                            raise RuntimeError("The production outputs did not remain active together")
                    receiver.terminate()
                    receiver.wait(timeout=4)
                    if sender.wait(timeout=30 if production else 22) != 0:
                        raise RuntimeError("Sender did not record through the stream failure")
                finally:
                    if sender.poll() is None:
                        sender.kill()
        finally:
            if receiver.poll() is None:
                receiver.kill()
        if (with_srt or production) and srt_receiver.wait(timeout=5) != 0:
            raise RuntimeError(f"SRT receiver failed. See {directory / 'srt.log'}")
    for media in (received, directory / "session-00000.mkv"):
        run("ffmpeg", "-v", "error", "-i", str(media), "-f", "null", "-")
    if with_srt or production:
        tracks = json.loads(run("ffprobe", "-v", "error", "-show_entries", "stream=codec_name",
                                "-of", "json", str(srt_capture), stdout=subprocess.PIPE).stdout)["streams"]
        assert {track["codec_name"] for track in tracks} == {"h264", "aac"}, tracks
        run("ffmpeg", "-v", "error", "-i", str(srt_capture), "-f", "null", "-")
        print("PASS concurrent SRT H.264/AAC and RTMP disconnect with local recording")
    if production:
        report_recorders(directory, secondary_hd)
    print(f"PASS loopback received {received.stat().st_size} bytes; recording finalized after disconnect")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--with-srt", action="store_true")
    parser.add_argument("--production", action="store_true",
                        help="Also record two Program sessions and two source ISOs, and report frame counts.")
    parser.add_argument("--secondary-hd", action="store_true", help="Use 720p for Recorder B and the two ISOs.")
    args = parser.parse_args()
    if args.secondary_hd and not args.production:
        parser.error("--secondary-hd requires --production")
    verify(args.binary, args.directory.resolve(), args.with_srt, args.production, args.secondary_hd)
