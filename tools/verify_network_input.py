#!/usr/bin/env python3
"""Verify network input and reconnection during a continuous Program recording."""
import argparse
from array import array
from contextlib import ExitStack
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import time
from urllib.parse import urlsplit

from verify_av import run
from verify_base_profile import AV_LIMIT_MS, production_av_sample
from verify_input_audio import levels, tone_levels
from verify_rtmp_reconnect import receiver


RTSP_SERVER = """
import sys
import gi
gi.require_version("Gst", "1.0")
gi.require_version("GstRtspServer", "1.0")
from gi.repository import GLib, Gst, GstRtspServer

Gst.init(None)
server = GstRtspServer.RTSPServer()
server.set_address("127.0.0.1")
server.set_service(sys.argv[1])
factory = GstRtspServer.RTSPMediaFactory()
factory.set_launch(
    f"( videotestsrc is-live=true pattern={sys.argv[2]} ! video/x-raw,width=640,height=360,framerate=30/1 "
    "! x264enc tune=zerolatency speed-preset=ultrafast key-int-max=30 ! rtph264pay name=pay0 pt=96 "
    f"audiotestsrc is-live=true freq={sys.argv[3]} volume=0.1 ! audioconvert ! avenc_aac ! rtpmp4gpay name=pay1 pt=97 )"
)
server.get_mount_points().add_factory("/live", factory)
if not server.attach(None):
    sys.exit("Could not start the RTSP fixture")
print("RTSP server ready", flush=True)
GLib.MainLoop().run()
"""


def wait_for_line(process, log, expected, seconds):
    deadline = time.monotonic() + seconds
    while expected not in log.read_text(errors="replace"):
        if process.poll() is not None or time.monotonic() >= deadline:
            raise RuntimeError(f"Expected {expected!r}. See {log}")
        time.sleep(0.1)


def stop(process):
    if process.poll() is None:
        process.kill()
        process.wait(timeout=5)


def verify(binary, directory, protocol, rtmp_server_module, mediamtx, limit_retries=False, video_rate=30):
    directory.mkdir(parents=True, exist_ok=False)
    tones = {"magenta": 750, "cyan": 1200}
    fixture = {}
    standalone_rtsp = protocol == "rtsp" and not mediamtx
    if not standalone_rtsp:
        # The RTSP muxer needs the global AAC headers carried by MP4.
        extension = "mp4" if protocol == "rtsp" else "ts"
        for color, frequency in tones.items():
            fixture[color] = directory / f"{color}.{extension}"
            # Give each RTMP publisher one continuous timeline. A source loop
            # adds a separate discontinuity to the planned disconnect.
            seconds = "60" if protocol == "rtmp" else "3"
            video = f"color={color}:size=640x360:rate=30"
            audio = f"sine=frequency={frequency}:sample_rate=48000"
            if protocol == "rtmp":
                # Start the tone on a 30 fps picture boundary. The 3x Studio
                # upscale places the flash within the A/V probe crop.
                pulse = "lt(mod(t+0.5,1),0.18)"
                video += f",drawbox=x=6:y=6:w=20:h=12:c=white:t=fill:enable='{pulse}'"
                audio = (f"aevalsrc=0.125*sin(2*PI*{frequency}*t)+0.4*sin(2*PI*3000*t)*'{pulse}'"
                         ":s=48000")
            run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", video,
                "-f", "lavfi", "-i", audio, "-t", seconds,
                "-c:v", "libx264", "-preset", "ultrafast", "-g", "30", "-c:a", "aac", str(fixture[color]))

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM if protocol == "srt" else socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    address = {
        "rtsp": f"rtsp://127.0.0.1:{port}/live", "srt": f"srt://127.0.0.1:{port}",
        "http": f"http://127.0.0.1:{port}/live.ts", "hls": f"http://127.0.0.1:{port}/live.m3u8",
        "rtmp": f"rtmp://127.0.0.1:{port}/live/source",
    }[protocol]
    recording = directory / "program.mkv"
    log = directory / "studio.log"
    reference = directory / "other-guest.wav"
    reference_frequency = 950
    if protocol in ("srt", "rtmp"):
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"sine=frequency={reference_frequency}:sample_rate=48000",
            "-t", "90", "-c:a", "pcm_s16le", str(reference))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    if protocol == "rtmp":
        env.setdefault("GST_DEBUG", "2")
    with ExitStack() as cleanup:
        if rtmp_server_module:
            service = cleanup.enter_context(receiver(port, directory / "ingest.flv", rtmp_server_module))
        elif mediamtx:
            config = directory / "ingest.yml"
            config.write_text(json.dumps({
                "rtsp": protocol == "rtsp", "rtspAddress": f"127.0.0.1:{port}", "rtspTransports": ["tcp"],
                "rtmp": protocol == "rtmp", "rtmpAddress": f"127.0.0.1:{port}",
                "hls": False, "webrtc": False, "srt": False, "moq": False,
                "paths": {urlsplit(address).path.lstrip("/"): {"source": "publisher"}},
            }), encoding="utf-8")
            output = cleanup.enter_context((directory / "ingest.log").open("wb"))
            service = subprocess.Popen([str(mediamtx.resolve()), str(config)], stdout=output, stderr=output)
            cleanup.callback(stop, service)
        if rtmp_server_module or mediamtx:
            deadline = time.monotonic() + 5
            while True:
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=0.25):
                        break
                except OSError:
                    if service.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError(f"The {protocol.upper()} service did not start in {directory}")
                    time.sleep(0.1)

        def sender(color):
            sender_log = directory / f"{color}.log"
            output = cleanup.enter_context(sender_log.open("wb"))
            pattern = {"magenta": "solid-color foreground-color=0xffff00ff",
                       "cyan": "solid-color foreground-color=0xff00ffff"}
            source = ["ffmpeg", "-v", "warning", "-nostdin"]
            if protocol != "rtmp":
                source += ["-stream_loop", "-1"]
            source.append("-re")
            if standalone_rtsp:
                command = [sys.executable, "-c", RTSP_SERVER, str(port), pattern[color], str(tones[color])]
            else:
                source += ["-i", str(fixture[color]), "-c", "copy"]
                if protocol == "hls":
                    served = directory / color
                    served.mkdir()
                    playlist = served / "live.m3u8"
                    command = [*source, "-f", "hls", "-hls_time", "1", "-hls_list_size", "6",
                               "-hls_flags", "delete_segments+omit_endlist+temp_file", str(playlist)]
                elif protocol in ("http", "rtmp"):
                    container = "flv" if protocol == "rtmp" else "mpegts"
                    listen = [] if rtmp_server_module or mediamtx else ["-listen", "1"]
                    command = [*source, "-f", container, *listen, address]
                elif protocol == "rtsp":
                    command = [*source, "-f", "rtsp", "-rtsp_transport", "tcp", address]
                else:
                    command = [*source, "-f", "mpegts", f"{address}?mode=listener"]
            process = subprocess.Popen(command, stdout=output, stderr=output)
            cleanup.callback(stop, process)
            if standalone_rtsp:
                wait_for_line(process, sender_log, "RTSP server ready", 4)
            if protocol == "hls":
                deadline = time.monotonic() + 12
                while not playlist.exists() or playlist.read_text(encoding="utf-8").count("#EXTINF:") < 4:
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError(f"The HLS fixture did not publish four segments. See {sender_log}")
                    time.sleep(0.1)
                server = subprocess.Popen([sys.executable, "-m", "http.server", "--bind", "127.0.0.1",
                                           "--directory", str(served), str(port)], stdout=output, stderr=output)
                cleanup.callback(stop, server)
                return server, process
            return (process,)

        first = sender("magenta")
        output = cleanup.enter_context(log.open("wb"))
        command = [str(binary.resolve()), "--video-rate", str(video_rate), "--network-input-test", address,
                   "--record", str(recording)]
        if reference.exists():
            command += ["--bank-file", str(reference)]
        if limit_retries:
            command.append("--network-retry-limit-test")
        program = subprocess.Popen(command, env=env, stderr=output)
        cleanup.callback(stop, program)
        wait_for_line(program, log, "Network Program recording", 45 if protocol == "rtmp" else 32)
        time.sleep(2)
        for process in first:
            stop(process)
        wait_for_line(program, log, "Network source reconnecting", 17)
        if limit_retries:
            wait_for_line(program, log, "Network retries exhausted", 16)
        sender("cyan")
        wait_for_line(program, log, "Network source recovered", 31)
        if program.wait(timeout=12) != 0:
            raise RuntimeError(f"Program did not finalize its recording. See {log}")

    if reference.exists():
        mix = array("h", Path(str(recording) + ".guest.pcm").read_bytes())[::2]
        window = 9600
        assert len(mix) >= 4 * 48000, len(mix)
        for start in range(48000, len(mix) - 48000 + 1, window):
            own_original, own_reconnected, other = tone_levels(
                mix[start:start + window].tobytes(), (*tones.values(), reference_frequency))
            assert max(own_original, own_reconnected) < 50 and other > 400, (start, own_original, own_reconnected, other)
        print("PASS the guest return stayed active and excluded both versions of the guest's audio across reconnect")

    saved = directory / "program-00000.mkv"
    sample_rate = video_rate if protocol == "rtmp" else 3
    pixels = run("ffmpeg", "-v", "error", "-i", str(saved), "-an", "-vf", f"fps={sample_rate},scale=1:1",
                 "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    magenta = []
    black = []
    cyan = []
    for i, (red, green, blue) in enumerate(zip(pixels[::3], pixels[1::3], pixels[2::3])):
        if red > 200 and green < 45 and blue > 200:
            magenta.append(i)
        if max(red, green, blue) < 30:
            black.append(i)
        if red < 45 and green > 200 and blue > 200:
            cyan.append(i)
    if protocol == "rtmp":
        # The original publisher remains online for two seconds after recording
        # starts. Check the first 1.5 seconds for a picture that stays visible.
        opening_frames = video_rate * 3 // 2
        opening_magenta = sum(i < opening_frames for i in magenta)
        print(f"Opening RTMP picture: {opening_magenta}/{opening_frames} magenta frames at {video_rate} fps")
        assert opening_magenta >= opening_frames * 0.8, (opening_magenta, magenta)
    assert min(len(magenta), len(cyan)) >= 2 * sample_rate / 3, (magenta, cyan)
    outage = [i for i in black if magenta[-1] < i < cyan[0]]
    assert outage, (magenta, black, cyan)
    gap = outage[len(outage) // 2]
    early = levels(saved, magenta[len(magenta) // 2] / sample_rate, (tones["magenta"],), align_to_recording=True)[0]
    missing = levels(saved, gap / sample_rate, tuple(tones.values()), align_to_recording=True)
    recovered = levels(saved, cyan[-1] / sample_rate - 0.6, (tones["cyan"],), align_to_recording=True)[0]
    assert min(early, recovered) > 400 and max(missing) < 150, (early, missing, recovered)
    if protocol == "rtmp":
        samples = {}
        failed_stages = []
        for stage, begin, duration in (("opening", 0, 1.8), ("recovered", cyan[-1] / sample_rate - 2.2, 2.2)):
            alignment = production_av_sample(saved, begin, duration)
            offsets = alignment["audio_minus_video_ms"]
            maximum_offset = max(map(abs, offsets), default=None)
            alignment["absolute_offset_max_ms"] = maximum_offset
            alignment["meets_target"] = (maximum_offset is not None and maximum_offset <= AV_LIMIT_MS
                                         and not alignment["unmatched_video_seconds"]
                                         and not alignment["unmatched_audio_seconds"])
            samples[stage] = alignment
            if not alignment["meets_target"]:
                failed_stages.append(stage)
            summary = f"{maximum_offset:.2f} ms" if maximum_offset is not None else "no matched pulse"
            print(f"RTMP {stage} A/V offset: {summary}")
        report = directory / "rtmp-sync.json"
        report.write_text(json.dumps({"video_rate": video_rate, "limit_ms": AV_LIMIT_MS, "samples": samples}, indent=2) + "\n",
                          encoding="utf-8")
        assert not failed_stages, (f"RTMP A/V sync failed in {', '.join(failed_stages)}", samples)
    print(f"PASS {protocol.upper()} input recovered video and audio without interrupting the Program recording")
    if limit_retries:
        project = json.loads(Path(str(recording) + ".liveforge").read_text(encoding="utf-8"))
        assert project["schemaVersion"] == 22 and project["inputs"][0]["networkRetryLimit"] == 1, project
        print("PASS saved retry policy, bounded automatic attempts and manual recovery")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    protocols = parser.add_mutually_exclusive_group()
    protocols.add_argument("--rtsp", dest="protocol", action="store_const", const="rtsp", help="Use RTSP over TCP.")
    protocols.add_argument("--http", dest="protocol", action="store_const", const="http", help="Use an HTTP transport stream.")
    protocols.add_argument("--hls", dest="protocol", action="store_const", const="hls", help="Use a live HLS playlist over HTTP.")
    protocols.add_argument("--rtmp", dest="protocol", action="store_const", const="rtmp", help="Use an RTMP playback listener.")
    services = parser.add_mutually_exclusive_group()
    services.add_argument("--rtmp-server-module", type=Path, help="Publish to a local nginx ingest service with this RTMP module.")
    services.add_argument("--mediamtx", "--rtmp-service", type=Path, help="Publish to a local MediaMTX executable.")
    parser.add_argument("--limit-retries", action="store_true", help="Stop after one retry, then reconnect manually.")
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30, help="Studio video rate for the recording.")
    parser.set_defaults(protocol="srt")
    args = parser.parse_args()
    if args.rtmp_server_module and (args.protocol != "rtmp" or not args.rtmp_server_module.is_file()):
        parser.error("The nginx fixture requires --rtmp and an existing module")
    if args.mediamtx and (args.protocol not in ("rtsp", "rtmp") or not args.mediamtx.is_file()):
        parser.error("MediaMTX requires --rtsp or --rtmp and an existing executable")
    verify(args.binary, args.directory.resolve(), args.protocol, args.rtmp_server_module, args.mediamtx,
           args.limit_retries, args.video_rate)
