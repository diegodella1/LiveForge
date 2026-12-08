#!/usr/bin/env python3
"""Measure independent audio levels and follow-video in a Program recording."""
import argparse
from array import array
from itertools import groupby
import json
import math
import os
from pathlib import Path
import subprocess

from verify_av import run


def tone(file, color, frequency, seconds=12):
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={color}:s=640x360:r=30",
        "-f", "lavfi", "-i", f"sine=frequency={frequency}:sample_rate=48000",
        "-t", str(seconds), "-c:v", "libx264", "-c:a", "aac", str(file))


def recording_pcm(file, second, channel=None, *, align_to_recording=False, track=None):
    # When comparing with picture, preserve the audio start offset and any
    # gaps instead of treating the first decoded audio sample as time zero.
    filters = ["aresample=48000:async=1:first_pts=0"] if align_to_recording else []
    start_sample = round(second * 48000)
    filters.append(f"atrim=start_sample={start_sample}:end_sample={start_sample + 9600}")
    if channel is not None:
        filters.append(f"pan=mono|c0=c{channel}")
    track_options = ["-map", f"0:a:{track}"] if track is not None else []
    return run("ffmpeg", "-v", "error", "-i", str(file), *track_options, "-vn", "-af", ",".join(filters),
               "-ar", "48000", "-ac", "1", "-f", "s16le", "-", stdout=subprocess.PIPE).stdout


def levels(file, second, frequencies=(600, 1000), channel=None, *, align_to_recording=False):
    return tone_levels(recording_pcm(file, second, channel, align_to_recording=align_to_recording), frequencies)


def tone_levels(pcm, frequencies):
    samples = array("h", pcm)
    assert len(samples) == 9600, len(samples)
    return [amplitude for amplitude, _ in tone_spectrum(samples, frequencies)]


def measure_audio_continuity(path, start, end, *, track=None):
    # Fill gaps on the packet clock, including an audio track that ends early.
    track_options = ["-map", f"0:a:{track}"] if track is not None else []
    source = run("ffmpeg", "-v", "error", "-i", str(path), *track_options, "-vn", "-af",
                 f"aresample=48000:async=1:first_pts=0,apad,atrim=start={start}:end={end}", "-ac", "1",
                 "-f", "s16le", "-", stdout=subprocess.PIPE).stdout
    samples = array("h", source)
    block_size = 480
    block_count = len(samples) // block_size
    rms_limit = 256
    quiet = (sum(sample * sample for sample in samples[offset:offset + block_size]) <= block_size * rms_limit**2
             for offset in range(0, block_count * block_size, block_size))
    runs = [sum(1 for _ in blocks) for is_quiet, blocks in groupby(quiet) if is_quiet]
    return {"window_start_seconds": start, "measured_ms": block_count * 10,
            "quiet_ms": sum(runs) * 10, "longest_quiet_ms": max(runs, default=0) * 10}


def tone_spectrum(samples, frequencies):
    result = []
    for frequency in frequencies:
        phase = math.tau * frequency / 48000
        sine = sum(sample * math.sin(i * phase) for i, sample in enumerate(samples))
        cosine = sum(sample * math.cos(i * phase) for i, sample in enumerate(samples))
        result.append((2 * math.hypot(sine, cosine) / len(samples), math.degrees(math.atan2(sine, cosine))))
    return result


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    red, blue = directory / "red.mp4", directory / "blue.mp4"
    routing_timeout = 100
    # Keep both sources playing for the entire routing probe. Loop recovery has its own fixture.
    tone(red, "red", 600, seconds=routing_timeout + 5)
    tone(blue, "blue", 1000, seconds=routing_timeout + 5)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    with (directory / "routing.log").open("wb") as output:
        result = subprocess.run([str(binary.resolve()), "--audio-routing-test", str(directory),
                                 "--bank-file", str(red), "--bank-file", str(blue)],
                                env=env, timeout=routing_timeout, stdout=output, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError((directory / "routing.log").read_text(encoding="utf-8", errors="replace"))
    first, second = levels(directory / "mix-0-00000.mkv", 0.8)
    program_left = levels(directory / "mix-7-00000.mkv", 0.8, channel=0)
    program_right = levels(directory / "mix-7-00000.mkv", 0.8, channel=1)
    assert program_left[0] > first * 0.85 and program_left[1] > second * 0.85, program_left
    assert max(program_right) < second * 0.05, program_right
    red_only, muted = levels(directory / "mix-1-00000.mkv", 0.8)
    reduced, restored = levels(directory / "mix-2-00000.mkv", 0.8)
    faded, still_on = levels(directory / "mix-3-00000.mkv", 0.8)
    assert first > 500 and 0.36 < second / first < 0.65, (first, second)
    assert red_only > first * 0.85 and muted < second * 0.05, (red_only, muted)
    assert 0.18 < reduced / first < 0.32 and restored > second * 0.85, (reduced, restored)
    assert faded < first * 0.05 and still_on > second * 0.85, (faded, still_on)
    isolated_first, isolated_second = levels(directory / "aux-0-00000.mkv", 0.8)
    assert isolated_first < first * 0.05 and isolated_second > second * 0.85, (
        "Aux 1 did not exclude its assigned source while retaining the other source", isolated_first, isolated_second)
    assert max(levels(directory / "aux-1-00000.mkv", 0.8)) < second * 0.05
    assert max(levels(directory / "mix-4-00000.mkv", 0.8)) < second * 0.05
    aux_only_first, aux_only_second = levels(directory / "aux-4-00000.mkv", 0.8)
    assert aux_only_first < first * 0.05 and aux_only_second > second * 0.85, (aux_only_first, aux_only_second)
    assert max(levels(directory / "mix-5-00000.mkv", 0.8)) < second * 0.05
    pre_fader_recording = directory / "aux-5-00000.mkv"
    pre_excluded, pre_tone = levels(pre_fader_recording, 0.8, channel=0)
    assert max(levels(pre_fader_recording, 0.8, channel=1)) < first * 0.05
    assert pre_excluded < first * 0.05 and 0.85 < pre_tone / first < 1.15, (pre_excluded, pre_tone)
    aux_seven_recording = directory / "aux-6-00000.mkv"
    aux_seven, leaked_aux_one = levels(aux_seven_recording, 0.8, channel=1)
    assert max(levels(aux_seven_recording, 0.8, channel=0)) < first * 0.05
    assert 0.54 < aux_seven / first < 0.66 and leaked_aux_one < second * 0.05, (aux_seven, leaked_aux_one)
    timeline = json.loads((directory / "aux-6.timeline.json").read_text())
    assert timeline["audio"] == "aux7", timeline["audio"]
    def device_tones(bus, channel):
        pcm = (directory / f"device-aux{bus}.pcm").read_bytes()
        samples = array("h", pcm)
        start = 24000
        mono = samples[start * 2 + channel:(start + 9600) * 2:2]
        return tone_levels(mono.tobytes(), (600, 1000))

    first_aux_leak, first_aux_tone = device_tones(1, 0)
    seventh_aux_tone, seventh_aux_leak = device_tones(7, 1)
    assert first_aux_leak < first * 0.05 and first_aux_tone > second * 1.5
    assert 0.54 < seventh_aux_tone / first < 0.66 and seventh_aux_leak < second * 0.05, {
        "program_reference": first, "aux7_right": seventh_aux_tone, "aux1_leak_on_aux7": seventh_aux_leak,
    }
    assert max(device_tones(7, 0)) < first * 0.05
    print("PASS independent Program and Aux 7 channel matrices in restored projects, recordings and device output")
    print(f"PASS independent gain, mute, meters, follow, PFL/AFL, Aux 1 mix-minus and project reload; 600/1000 Hz "
          f"amplitudes: {first:.1f}/{second:.1f}, {red_only:.1f}/{muted:.1f}, "
          f"{reduced:.1f}/{restored:.1f}, {faded:.1f}/{still_on:.1f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
