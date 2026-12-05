#!/usr/bin/env python3
"""Check an alpha stinger and its audio in the real Program recording."""
import argparse
import array
import json
import math
import os
from pathlib import Path
import subprocess
import sys


def verify(args):
    out = args.directory.resolve()
    out.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    if args.runtime_dir:
        env['PATH'] = str(args.runtime_dir.resolve()) + os.pathsep + env['PATH']
    env.update(QT_QPA_PLATFORM=args.qt_platform, QT_QUICK_BACKEND='software',
               QT_FORCE_STDERR_LOGGING='1', LIVEFORGE_TRACE_SHUTDOWN='1')
    ffmpeg = str(args.ffmpeg.resolve()) if args.ffmpeg else 'ffmpeg'
    def media(*values):
        return subprocess.check_output([ffmpeg, '-v', 'error', *map(str, values)], env=env, timeout=45)
    def native(flag, directory, log, *values, timeout=100):
        with subprocess.Popen([str(args.binary.resolve()), flag, str(directory), *map(str, values)],
                              env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
            try:
                stdout, stderr = process.communicate(timeout=timeout)
            except subprocess.TimeoutExpired:
                try:
                    if args.trace_hang:
                        with log.with_suffix('.backtrace.log').open('wb') as trace:
                            subprocess.run(["sudo", "-n", "gdb", "--batch", "--nx", "-p", str(process.pid),
                                            "-ex", "set debuginfod enabled off", "-ex", "thread apply all bt 20"],
                                           stdout=trace, stderr=subprocess.STDOUT, timeout=20, check=False)
                except (OSError, subprocess.TimeoutExpired) as error:
                    print(f"Could not collect the backtrace: {error}", file=sys.stderr)
                finally:
                    process.kill()
                    stdout, stderr = process.communicate()
                    log.write_bytes(stdout + stderr)
                print((stdout + stderr)[-4096:].decode(errors='replace'), file=sys.stderr)
                raise
        log.write_bytes(stdout + stderr)
        assert process.returncode == 0, stderr.decode(errors='replace')
    transparent = bytes(640 * 360 * 4)
    opaque = bytearray(b'\x00\xff\x00\xff' * (640 * 360))
    for y in range(324, 360):
        opaque[(y * 640 + 576) * 4:(y * 640 + 640) * 4] = bytes(64 * 4)
    raw = out / 'stinger.bgra'
    with raw.open('wb') as stream:
        for frame in range(60):
            stream.write(opaque if 12 <= frame < 48 else transparent)
    clip = out / 'stinger.mov'
    media('-f', 'rawvideo', '-pixel_format', 'bgra', '-video_size', '640x360', '-framerate', 30, '-i', raw,
          '-f', 'lavfi', '-i', 'sine=frequency=1700:sample_rate=48000', '-t', 2,
          '-c:v', 'qtrle', '-pix_fmt', 'argb', '-c:a', 'pcm_s16le', clip)
    native('--stinger-test', out / 'native', out / 'native.log', '--bank-file', clip)
    recording = out / 'native/stinger-program-00000.mkv'
    peaks = {}
    stinger_amplitude = 0.0
    for name, second in [('before', .15), ('stinger', 1.2), ('after', 3.25)]:
        pcm = media('-i', recording, '-ss', second, '-t', '0.15', '-vn', '-ar', 48000, '-ac', 2, '-f', 'f32le', '-')
        samples = array.array('f', pcm)
        assert len(samples) == 48000 * 2 * 15 // 100, (name, len(samples))
        peaks[name] = max(map(abs, samples))
        if name == 'stinger':
            stinger_amplitude = math.sqrt(2 * math.fsum(sample * sample for sample in samples) / len(samples))
    assert peaks['before'] < .001 and peaks['after'] < .001, peaks
    # RMS measures the steady sine gain without depending on individual AAC sample peaks.
    assert .058 < stinger_amplitude < .068, (stinger_amplitude, peaks)
    print('PASS prewarm, alpha, cut point, repeated Take, reuse, persistence and recorded stinger audio')
    silent = out / 'silent.mov'
    media('-i', clip, '-an', '-c:v', 'copy', silent)
    native('--stinger-test', out / 'silent', out / 'silent.log', '--bank-file', silent)
    pcm = media('-i', out / 'silent/stinger-program-00000.mkv', '-vn', '-ar', 48000, '-ac', 2, '-f', 'f32le', '-')
    peaks['silent'] = max(map(abs, array.array('f', pcm)))
    assert peaks['silent'] < .001, peaks
    (out / 'measurements.json').write_text(
        json.dumps({**peaks, 'stinger_rms_amplitude': stinger_amplitude}, indent=2), encoding='utf-8')
    print('PASS video-only stinger preparation, reuse and silent Program audio')
    native('--motion-transitions-test', out / 'motion', out / 'motion.log', timeout=80)
    print('PASS slide, wipe, zoom and fly: directional pixels, repeated Take, swap and persistence')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--runtime-dir', type=Path)
    parser.add_argument('--ffmpeg', type=Path)
    parser.add_argument('--qt-platform', default='offscreen')
    parser.add_argument('--trace-hang', action='store_true', help='Collect a GDB backtrace through sudo after a timeout.')
    verify(parser.parse_args())
