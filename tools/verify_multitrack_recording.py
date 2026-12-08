#!/usr/bin/env python3
"""Check track identity, audio isolation, and timestamp alignment across MKV segments."""
import argparse
from array import array
import json
from pathlib import Path
import re
import subprocess

from verify_av import run
from verify_input_audio import recording_pcm, tone, tone_levels, tone_spectrum
from verify_playlist import media_environment


FREQUENCIES = (440, 620, 770, 1250)
TRACKS = {
    # (bus or source ID, codec, identifying tone)
    "program": [(0, "aac", 440), (1, "pcm_s24le", 620), (7, "pcm_s24le", 1250)],
    "backup": [(7, "pcm_s24le", 1250), (0, "pcm_s24le", 440)],
    "clip": [("builtin:2", "aac", 770), (1, "pcm_s24le", 620), (7, "pcm_s24le", 1250)],
    "bus-only": [(1, "pcm_s24le", 620)],
}


def segment_tracks(recording, expected, use_tones, origin_ns):
    result = json.loads(run(
        "ffprobe", "-v", "error", "-show_streams", "-show_packets", "-show_entries",
        "stream=index,codec_type,codec_name,sample_rate,channels:packet=stream_index,pts_time,duration_time",
        "-of", "json", str(recording), stdout=subprocess.PIPE,
    ).stdout)
    video, = [stream for stream in result["streams"] if stream["codec_type"] == "video"]
    audio = [stream for stream in result["streams"] if stream["codec_type"] == "audio"]
    assert video["codec_name"] == "h264" and len(audio) == len(expected), (recording, result["streams"])
    boundaries = {stream["index"]: [] for stream in [video, *audio]}
    for packet in result["packets"]:
        boundaries[packet["stream_index"]].append((float(packet["pts_time"]), float(packet.get("duration_time", 0))))
    video_times = boundaries[video["index"]]
    start = video_times[0][0]
    end = max(pts + duration for pts, duration in video_times)
    measurements = []
    for index, (stream, (_, codec, frequency)) in enumerate(zip(audio, expected)):
        assert (stream["codec_name"], stream["sample_rate"], stream["channels"]) == (codec, "48000", 2), (recording, stream)
        times = boundaries[stream["index"]]
        lead = round((times[0][0] - start) * 1000, 3)
        tail = round((max(pts + duration for pts, duration in times) - end) * 1000, 3)
        assert abs(lead) < 150 and abs(tail) < 300, (recording, index, lead, tail)
        measurement = {"first_audio_minus_video_ms": lead, "last_audio_minus_video_ms": tail}
        if use_tones and end - start >= 0.7:
            pcm = recording_pcm(recording, 0.30, track=index)
            amplitudes = dict(zip(FREQUENCIES, tone_levels(pcm, FREQUENCIES)))
            wanted = amplitudes[frequency]
            if wanted <= 650 or any(value >= wanted * .1 for tone_hz, value in amplitudes.items()
                                    if tone_hz != frequency):
                samples = array("h", pcm)
                first_audio_on_clock = origin_ns / 1e9 + times[0][0]
                print(f"{recording.name}, audio track {index}, first audio on recording clock {first_audio_on_clock:.6f}s")
                for first in range(0, len(samples), 960):
                    amplitude, phase = tone_spectrum(samples[first:first + 960], (frequency,))[0]
                    print(f"  decoded offset {0.30 + first / 48000:.3f}s, "
                          f"{frequency} Hz amplitude {amplitude:.0f}, phase {phase:+.1f} degrees")
                raise AssertionError((recording, index, amplitudes))
            measurement["tones"] = amplitudes
        measurements.append(measurement)
    return measurements


def report_loop_silence(directory):
    # Measure the two continuous source tones through their file loop boundaries.
    timeline = json.loads((directory / "program.timeline.json").read_text(encoding="utf-8"))
    report = {}
    for track in timeline["audio_tracks"]:
        if track["codec"] != "pcm_s24le":
            continue
        bus = track["bus"]
        report[str(bus)] = {}
        for segment in timeline["segments"][:3]:
            filename = segment["file"]
            log = run("ffmpeg", "-hide_banner", "-nostats", "-i", str(directory / filename), "-map", f"0:a:{track['index']}",
                      "-af", "silencedetect=n=-40dB:d=0.008", "-f", "null", "-", stderr=subprocess.PIPE).stderr
            durations = [round(float(value) * 1000, 2) for value in re.findall(rb"silence_duration: ([\d.]+)", log)]
            report[str(bus)][filename] = durations
        print(f"Program Aux {bus} quiet intervals in ms by segment: {report[str(bus)]}", flush=True)
    (directory / "loop-silence.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def verify(binary, directory, fps, measure_audio_loops=False, source_audio_format="wav"):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "fixture.mp4"
    tone(clip, "red", 770, seconds=25)
    inputs = []
    for frequency in (620, 1250):
        audio_file = directory / f"bus-{frequency}.{source_audio_format}"
        run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
            "-t", "2", str(audio_file))
        inputs += ["--bank-file", str(audio_file)]
    trace = directory / "native.log"
    with trace.open("wb") as log:
        result = subprocess.run([str(binary), "--multitrack-record-test", str(directory), "--clip", str(clip),
                                 "--video-rate", str(fps), *inputs], stdout=log, stderr=subprocess.STDOUT,
                                env=media_environment() | {"QT_FORCE_STDERR_LOGGING": "1"}, timeout=45)
    if result.returncode:
        raise RuntimeError(trace.read_text(encoding="utf-8", errors="replace"))
    if measure_audio_loops:
        report_loop_silence(directory)
    clocks = set()
    report = {}
    for name, expected in TRACKS.items():
        metadata = json.loads((directory / f"{name}.timeline.json").read_text(encoding="utf-8"))
        assert metadata["state"] == "closed" and metadata["video"]["fps"] == fps, metadata
        assert metadata["offset_ns"] >= 0 and len(metadata["segments"]) >= 2, metadata
        clocks.add(metadata["clock_id"])
        tracks = metadata["audio_tracks"]
        assert [track["index"] for track in tracks] == list(range(len(expected))), tracks
        assert [(track.get("bus", track.get("source_id")), track["codec"]) for track in tracks] == [
            (identity, codec) for identity, codec, _ in expected
        ], tracks
        assert all(track["name"] == {1: "Talkback", 7: "Music"}[track.get("bus")]
                   for track in tracks if track.get("bus") in (1, 7)), tracks
        report[name] = {
            segment["file"]: segment_tracks(directory / segment["file"], expected, index < 2, metadata["offset_ns"])
            for index, segment in enumerate(metadata["segments"])
        }
        assert all(any("tones" in track for track in measurements) for measurements in list(report[name].values())[:2]), name
    assert len(clocks) == 1 and all(clocks), clocks
    (directory / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"PASS {fps} fps Program A, Recorder B, source ISO and bus-only ISO through multitrack rollovers")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--video-rate", type=int, choices=(30, 60), default=30)
    parser.add_argument("--measure-audio-loops", action="store_true")
    parser.add_argument("--source-audio-format", choices=("wav", "flac", "mp3", "ogg", "m4a"), default="wav")
    args = parser.parse_args()
    verify(args.binary.resolve(), args.directory.resolve(), args.video_rate,
           args.measure_audio_loops, args.source_audio_format)
