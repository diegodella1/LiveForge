#!/usr/bin/env python3
"""Test RTMP receiver restart while Program is recorded to disk."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import socket
import subprocess
import time

from verify_av import run
from verify_input_audio import levels


def receiver_command(port, target, nginx, mediamtx, segment_duration=None):
    if mediamtx:
        config = target.with_suffix(".yml")
        recording = {
            "source": "publisher", "record": True,
            "recordPath": (target.parent / "%path" / "%s-%f").as_posix(),
            "recordPartDuration": "100ms", "recordDeleteAfter": "0s",
        }
        if segment_duration:
            recording["recordSegmentDuration"] = segment_duration
        config.write_text(json.dumps({
            "rtmp": True, "rtmpAddress": f"127.0.0.1:{port}",
            "rtsp": False, "hls": False, "webrtc": False, "srt": False, "moq": False,
            "paths": {f"live/{target.stem}": recording},
        }), encoding="utf-8")
        return [str(mediamtx.resolve()), str(config)]
    if not nginx:
        return [
            "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1",
            "-analyzeduration", "500000", "-probesize", "32768",
            "-i", f"rtmp://127.0.0.1:{port}/live/{target.stem}",
            "-map", "0:v:0", "-map", "0:a:0", "-c", "copy", "-flush_packets", "1", str(target),
        ]
    config = target.with_suffix(".conf")
    identity = "user root root;" if os.geteuid() == 0 else ""
    config.write_text(f"""
load_module "{nginx}";
{identity}
daemon off;
master_process off;
error_log stderr info;
pid "{target.with_suffix('.pid')}";
events {{ worker_connections 32; }}
http {{
    access_log off;
    client_body_temp_path "{target.parent}/client-body";
    proxy_temp_path "{target.parent}/proxy";
    fastcgi_temp_path "{target.parent}/fastcgi";
    uwsgi_temp_path "{target.parent}/uwsgi";
    scgi_temp_path "{target.parent}/scgi";
}}
rtmp {{
    access_log "{target.with_suffix('.access.log')}";
    server {{
        listen 127.0.0.1:{port};
        application live {{
            live on;
            record all;
            record_path "{target.parent}";
        }}
    }}
}}
""")
    return ["nginx", "-e", "stderr", "-c", str(config), "-p", str(target.parent)]


@contextmanager
def receiver(port, target, nginx, mediamtx=None, *, segment_duration=None):
    command = receiver_command(port, target, nginx, mediamtx, segment_duration)
    with target.with_suffix(".log").open("wb") as log, subprocess.Popen(
        command, stdout=log if mediamtx else None, stderr=log
    ) as process:
        try:
            if mediamtx:
                deadline = time.monotonic() + 5
                while True:
                    try:
                        with socket.create_connection(("127.0.0.1", port), timeout=0.25):
                            break
                    except OSError:
                        if process.poll() is not None or time.monotonic() >= deadline:
                            raise RuntimeError(f"MediaMTX did not start. See {target.with_suffix('.log')}")
                        time.sleep(0.1)
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    process.kill()


def recorded_file(target, mediamtx):
    if mediamtx:
        return next(target.parent.glob(f"live/{target.stem}/*.mp4"), target.with_suffix(".mp4"))
    return target


def wait_media(target, sender, receiver_process, mediamtx=None):
    deadline = time.monotonic() + 9
    while True:
        capture = recorded_file(target, mediamtx)
        if capture.exists() and capture.stat().st_size >= 20_000:
            return
        if time.monotonic() > deadline or sender.poll() is not None or receiver_process.poll() is not None:
            log = target.with_suffix(".log")
            details = log.read_text(errors="replace")[-1500:] if log.exists() else ""
            raise RuntimeError(f"RTMP receiver did not receive media in {target}\n{details}")
        time.sleep(0.1)


def verify(binary, directory, cancel, nginx=None, mediamtx=None):
    directory.mkdir(parents=True, exist_ok=False)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    endpoint = f"rtmp://127.0.0.1:{port}/live/verify"
    original, resumed = directory / "initial" / "verify.flv", directory / "restarted" / "verify.flv"
    original.parent.mkdir()
    resumed.parent.mkdir()
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    tone = directory / "auxiliary-tone.wav"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=1250:sample_rate=48000",
        "-t", "30", str(tone))
    sender = None
    try:
        with receiver(port, original, nginx, mediamtx) as first:
            time.sleep(0.5)
            sender = subprocess.Popen([
                str(binary.resolve()), "--smoke", "12", "--record", str(directory / "session.mkv"),
                "--local-rtmp", endpoint, "--rtmp-aux-tone", str(tone),
                "--cancel-stream-retry" if cancel else "--expect-stream-recovery",
            ], env=env)
            wait_media(original, sender, first, mediamtx)
            # The first keyframe can reach the byte threshold before both tracks are established.
            time.sleep(1.2)
        time.sleep(1.6)
        with receiver(port, resumed, nginx, mediamtx) as second:
            if not cancel:
                wait_media(resumed, sender, second, mediamtx)
            if sender.wait(timeout=22) != 0:
                raise RuntimeError("Sender did not complete the retry scenario while recording")
            if cancel and (second.poll() is not None or recorded_file(resumed, mediamtx).exists()):
                raise RuntimeError("The destination received a connection after retry cancellation")
    finally:
        if sender and sender.poll() is None:
            sender.kill()
            sender.wait()
    original = recorded_file(original, mediamtx)
    resumed = recorded_file(resumed, mediamtx)
    recording = directory / "session-00000.mkv"
    for media in [original, recording] + ([] if cancel else [resumed]):
        run("ffmpeg", "-v", "error", "-xerror", "-i", str(media), "-fps_mode", "passthrough",
            "-enc_time_base:v", "1:1000", "-f", "null", "-")
        for track in ("v:0", "a:0"):
            packets = json.loads(run("ffprobe", "-v", "error", "-select_streams", track,
                                     "-show_entries", "packet=dts_time", "-of", "json", str(media),
                                     stdout=subprocess.PIPE).stdout)["packets"]
            times = [float(packet["dts_time"]) for packet in packets]
            assert len(times) >= 15 and all(a < b for a, b in zip(times, times[1:])), (media, track)
    for capture in [original] + ([] if cancel else [resumed]):
        program, auxiliary = levels(capture, 0.15, (440, 1250))
        assert auxiliary > 500 and program < auxiliary * 0.05, (capture, program, auxiliary)
    program, auxiliary = levels(recording, 1.0, (440, 1250))
    assert program > 500 and auxiliary < program * 0.05, (recording, program, auxiliary)
    duration = float(run("ffprobe", "-v", "error", "-show_entries", "format=duration",
                         "-of", "csv=p=0", str(recording), stdout=subprocess.PIPE).stdout)
    assert duration >= 10.5, duration
    if cancel:
        print(f"PASS cancelled RTMP retry; Program recorded {duration:.2f} s")
    else:
        print(f"PASS RTMP receiver restarted ({original.stat().st_size} + {resumed.stat().st_size} bytes); "
              f"Program recorded {duration:.2f} s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--cancel", action="store_true")
    receivers = parser.add_mutually_exclusive_group()
    receivers.add_argument("--nginx-module", type=Path, help="Use an installed Nginx RTMP module as the receiver.")
    receivers.add_argument("--mediamtx", type=Path, help="Use a local MediaMTX executable as the receiver.")
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve(), args.cancel, args.nginx_module, args.mediamtx)
