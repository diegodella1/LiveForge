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


def verify(binary, directory, with_srt=False):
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
    with ExitStack() as cleanup:
        if with_srt:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.bind(("127.0.0.1", 0))
                srt_port = probe.getsockname()[1]
            srt_address = f"srt://127.0.0.1:{srt_port}"
            srt_capture = directory / "srt.ts"
            srt_log = cleanup.enter_context((directory / "srt.log").open("wb"))
            srt_receiver = cleanup.enter_context(subprocess.Popen([
                "ffmpeg", "-hide_banner", "-nostdin", "-f", "mpegts",
                "-i", f"{srt_address}?mode=listener", "-map", "0", "-c", "copy",
                "-t", "2.8", str(srt_capture),
            ], stderr=srt_log))
            cleanup.callback(srt_receiver.kill)
            srt_options = ["--local-srt", srt_address]
        log = cleanup.enter_context((directory / "receiver.log").open("wb"))
        receiver = cleanup.enter_context(subprocess.Popen([
            "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", "-i", endpoint,
            "-c", "copy", "-flush_packets", "1", str(received),
        ], stderr=log))
        try:
            time.sleep(0.5)
            with subprocess.Popen([
                str(binary.resolve()), "--smoke", "12", "--record", str(directory / "session.mkv"),
                "--local-rtmp", endpoint, "--expect-stream-loss", *srt_options,
            ], env=env) as sender:
                try:
                    deadline = time.monotonic() + 8
                    while not received.exists() or received.stat().st_size < 20_000:
                        if time.monotonic() > deadline or sender.poll() is not None or receiver.poll() is not None:
                            raise RuntimeError("Loopback receiver did not receive media")
                        time.sleep(0.1)
                    receiver.terminate()
                    receiver.wait(timeout=4)
                    if sender.wait(timeout=22) != 0:
                        raise RuntimeError("Sender did not record through the stream failure")
                finally:
                    if sender.poll() is None:
                        sender.kill()
        finally:
            if receiver.poll() is None:
                receiver.kill()
        if with_srt and srt_receiver.wait(timeout=5) != 0:
            raise RuntimeError(f"SRT receiver failed. See {directory / 'srt.log'}")
    for media in (received, directory / "session-00000.mkv"):
        run("ffmpeg", "-v", "error", "-i", str(media), "-f", "null", "-")
    if with_srt:
        tracks = json.loads(run("ffprobe", "-v", "error", "-show_entries", "stream=codec_name",
                                "-of", "json", str(srt_capture), stdout=subprocess.PIPE).stdout)["streams"]
        assert {track["codec_name"] for track in tracks} == {"h264", "aac"}, tracks
        run("ffmpeg", "-v", "error", "-i", str(srt_capture), "-f", "null", "-")
        print("PASS concurrent SRT H.264/AAC and RTMP disconnect with local recording")
    print(f"PASS loopback received {received.stat().st_size} bytes; recording finalized after disconnect")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--with-srt", action="store_true")
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve(), args.with_srt)
