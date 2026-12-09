#!/usr/bin/env python3
"""Exercise a Windows package without exposing the development DLLs in PATH.

Example: python tools/verify_windows_inputs.py dist/LiveForge-0.34.1-windows-x64/liveforge.exe
  build/verified-inputs --ffmpeg-dir .local-runtime/msys64/ucrt64/bin --screen
Optional --sample tests an additional local video; --web-url tests a public HTTPS page.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess


def verify(args):
    output = args.directory.resolve()
    output.mkdir(parents=True, exist_ok=False)
    binary = args.binary.resolve()
    ffmpeg = str(args.ffmpeg_dir.resolve() / 'ffmpeg.exe')
    env = os.environ.copy()
    system_root = os.environ['SystemRoot']
    env['PATH'] = os.pathsep.join([os.path.join(system_root, 'System32'), system_root])
    if args.development:
        env['PATH'] = str(args.ffmpeg_dir.resolve()) + os.pathsep + env['PATH']
    env.update(QT_QPA_PLATFORM='windows', QT_QUICK_BACKEND='software', QT_FORCE_STDERR_LOGGING='1',
               GST_REGISTRY=str(output / 'registry.bin'))
    for key in ('PYTHONHOME', 'PYTHONPATH', 'QT_PLUGIN_PATH', 'QML_IMPORT_PATH', 'QML2_IMPORT_PATH',
                'GST_PLUGIN_PATH', 'GST_PLUGIN_PATH_1_0', 'GST_PLUGIN_SYSTEM_PATH', 'GST_PLUGIN_SYSTEM_PATH_1_0'):
        env.pop(key, None)

    def app(name, *arguments):
        try:
            result = subprocess.run([str(binary), *map(str, arguments)], env=env, capture_output=True, timeout=50)
        except subprocess.TimeoutExpired as error:
            (output / f'{name}.stdout.log').write_bytes(error.stdout or b'')
            (output / f'{name}.stderr.log').write_bytes(error.stderr or b'')
            raise
        (output / f'{name}.stdout.log').write_bytes(result.stdout)
        (output / f'{name}.stderr.log').write_bytes(result.stderr)
        if result.returncode:
            raise RuntimeError(f'{name}: exit {result.returncode}\n{result.stderr.decode(errors="replace")}')
        print(f'PASS {name}', flush=True)
        return result.stdout

    def media(*arguments):
        return subprocess.check_output([ffmpeg, '-v', 'error', *map(str, arguments)])

    def pixel(name, seconds, x, y):
        data = media('-ss', seconds, '-i', output / f'{name}-00000.mkv', '-frames:v', 1,
                     '-vf', 'scale=320:180', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-')
        assert len(data) == 320 * 180 * 3, name
        return data[(y * 320 + x) * 3:(y * 320 + x) * 3 + 3]

    def desktop_checks():
        if args.sample:
            app('sample', '--smoke', 8, '--record', output / 'sample.mkv', '--clip', args.sample.resolve())
            data = media('-ss', 5, '-i', output / 'sample-00000.mkv', '-frames:v', 1,
                         '-vf', 'scale=320:180', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-')
            # The camera moves across dark objects; a single center pixel is not a frame-validity check.
            assert len(data) == 320 * 180 * 3 and sum(data) / len(data) > 5 and max(data) > 50, 'Sample clip returned a blank frame'
            print('PASS sample decoded frame content', flush=True)
        if args.web_url:
            app('https', '--smoke', 10, '--record', output / 'https.mkv', '--browser-source', args.web_url)
        if args.screen:
            app('screen', '--screen-probe', output / 'screen.lfproject', '--record', output / 'screen.mkv')

    system = json.loads(app('runtime', '--system-check'))
    assert all(c['available'] for c in system['checks'] if c['required'] or c['id'] == 'browser'), system
    if args.operator_only:
        still = output / 'operator-red.png'
        media('-f', 'lavfi', '-i', 'color=red:s=640x360', '-frames:v', 1, still)
        app('input-overlays-ui', '--input-tiles-test', still)
        lifecycle = output / 'input-lifecycle'
        lifecycle.mkdir()
        media('-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30', '-f', 'lavfi', '-i', 'sine=frequency=750',
              '-t', 12, '-c:v', 'libx264', '-preset', 'ultrafast', '-pix_fmt', 'yuv420p', '-c:a', 'aac',
              lifecycle / 'iso-fixture.mp4')
        app('input-lifecycle', '--input-lifecycle-test', lifecycle)
        zoom_clip = output / 'zoom.mp4'
        media('-f', 'lavfi', '-i', 'color=red:s=640x360:r=30,drawbox=x=160:y=0:w=320:h=360:color=lime:t=fill',
              '-t', 5, '-c:v', 'libx264', '-preset', 'ultrafast', '-pix_fmt', 'yuv420p', zoom_clip)
        app('live-zoom', '--live-zoom-test', zoom_clip)
        app('dual-displays', '--dual-displays-test', output / 'dual-displays')
        app('operator-panels', '--panels-test', output / 'panels', '--bank-file', still)
        return
    if args.stream_only:
        import socket, time
        with socket.socket() as probe:
            probe.bind(('127.0.0.1', 0))
            port = probe.getsockname()[1]
        endpoint = f'rtmp://127.0.0.1:{port}/live/verification-key'
        receivers, logs = [], []
        sender = None
        def receiver(name):
            target = output / f'{name}.flv'
            log = (output / f'{name}.log').open('wb'); logs.append(log)
            receiver_binary = str(args.receiver_ffmpeg.resolve()) if args.receiver_ffmpeg else ffmpeg
            process = subprocess.Popen([receiver_binary, '-hide_banner', '-nostdin', '-listen', '1', '-i', endpoint,
                '-c', 'copy', '-flush_packets', '1', str(target)], stdout=log, stderr=log)
            receivers.append(process)
            return process, target
        def wait_media(process, target):
            deadline = time.monotonic() + 10
            while not target.exists() or target.stat().st_size < 20000:
                assert time.monotonic() < deadline and process.poll() is None and sender.poll() is None, 'RTMP media not received'
                time.sleep(.1)
        try:
            first, original = receiver('initial')
            time.sleep(.5)
            with (output / 'sender.log').open('wb') as log:
                sender = subprocess.Popen([str(binary), '--smoke', '16', '--record', str(output / 'stream.mkv'),
                    '--local-rtmp', endpoint, '--expect-stream-recovery'], env=env, stdout=log, stderr=log)
                wait_media(first, original)
                time.sleep(1)
                first.terminate(); first.wait(timeout=4)
                time.sleep(1.6)
                second, resumed = receiver('reconnected')
                wait_media(second, resumed)
                assert sender.wait(timeout=25) == 0, 'Sender did not confirm Sending / Reconnecting / Sending'
            for path in (original, resumed, output / 'stream-00000.mkv'):
                pixels = media('-i', path, '-frames:v', 1, '-vf', 'scale=320:180', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-')
                # The smoke fixture cuts Program to black before the reconnect.
                assert len(pixels) == 320 * 180 * 3, path
                if path == original: assert max(pixels) > 200, path
                pcm = media('-i', path, '-t', .3, '-vn', '-ar', 48000, '-ac', 1, '-f', 's16le', '-')
                assert len(pcm) > 1000, path
            print('PASS received RTMP video, connection status, automatic reconnect and uninterrupted Program recording', flush=True)
        finally:
            for process in receivers + ([sender] if sender else []):
                if process.poll() is None:
                    process.terminate(); process.wait(timeout=5)
            for log in logs: log.close()
        app('stream-errors', '--stream-status-test')
        return
    if args.desktop_only:
        desktop_checks()
        return
    if args.transport or args.transport_only or args.canvas_only:
        first, second = output / 'short-red.mp4', output / 'short-blue.mp4'
        red_image, blue_image, song = output / 'list-red.png', output / 'list-blue.png', output / 'short-tone.wav'
        media('-f', 'lavfi', '-i', 'color=red:s=640x360:r=30', '-f', 'lavfi', '-i',
              'sine=frequency=700:sample_rate=48000', '-c:a', 'aac', '-c:v', 'libx264', '-t', 1.4, first)
        media('-f', 'lavfi', '-i', 'color=blue:s=640x360:r=30', '-c:v', 'libx264', '-t', 1.4, second)
        media('-f', 'lavfi', '-i', 'color=red:s=640x360', '-frames:v', 1, red_image)
        media('-f', 'lavfi', '-i', 'color=blue:s=640x360', '-frames:v', 1, blue_image)
        media('-f', 'lavfi', '-i', 'sine=frequency=900:sample_rate=48000', '-t', 1.4, song)
        if args.canvas_only:
            canvas_clip = output / 'canvas-clip.mp4'
            media('-f', 'lavfi', '-i', 'color=c=blue:s=640x360:r=30,'
                  'drawbox=x=320:y=0:w=320:h=360:color=lime:t=fill,'
                  "drawbox=x=0:y=0:w=320:h=360:color=yellow:t=fill:enable='gte(t,10)'",
                  '-t', 15, '-c:v', 'libx264', '-preset', 'ultrafast', '-pix_fmt', 'yuv420p', canvas_clip)
            app('startup', '--loading-snapshot', output / 'loading.png', '--ui-snapshot', output / 'startup.png')
            app('canvas', '--input-canvas-test', output / 'canvas', '--bank-file', canvas_clip)
            app('stream-errors', '--stream-status-test')
            app('canvas-panels', '--panels-test', output / 'panels', '--bank-file', red_image, '--bank-file', blue_image)
            app('input-overlays-ui', '--input-tiles-test', red_image)
            app('dual-displays', '--dual-displays-test', output / 'dual-displays')
            return
        app('transport', '--input-transport-test', output / 'transport', '--bank-file', first,
            '--bank-file', second, '--bank-file', red_image, '--bank-file', blue_image, '--bank-file', song)
        app('transport-panels', '--panels-test', output / 'transport-panels', '--bank-file', red_image, '--bank-file', blue_image)
        if args.transport_only:
            return
    if args.interaction_file:
        app('interaction', '--browser-interaction-test', args.interaction_file.resolve())
        app('panels', '--panels-test', output / 'panels')
        return
    if args.extended or args.controls_only:
        tone = output / 'tone.wav'
        framing = output / 'framing.png'
        media('-f', 'lavfi', '-i', 'sine=frequency=700:sample_rate=48000', '-t', 40, tone)
        media('-f', 'lavfi', '-i', 'color=red:s=1920x1080,drawbox=x=1440:y=0:w=480:h=1080:color=lime:t=fill',
              '-frames:v', 1, framing)
        app('mixer', '--mixer-controls-test', output / 'mixer', '--bank-file', tone, '--bank-file', framing)
        import array, math
        levels = []
        for seconds in (0.8, 2.8, 4.8, 6.8, 8.8, 10.8):
            pcm = media('-ss', seconds, '-i', output / 'mixer/mixer-00000.mkv', '-t', 0.4, '-vn',
                        '-ar', 48000, '-ac', 1, '-f', 's16le', '-')
            values = array.array('h', pcm)
            levels.append(math.sqrt(sum(v*v for v in values) / len(values)))
        assert levels[0] > 500, levels
        assert 0.43 < levels[1] / levels[0] < 0.57, levels
        assert levels[2] < 5 and levels[4] < 5, levels
        assert 0.20 < levels[3] / levels[0] < 0.30, levels
        assert 0.85 < levels[5] / levels[0] < 1.15, levels
        print(f'PASS recorded channel gain, mute, master gain/mute and fifth channel: {levels}', flush=True)
        interactive = output / 'interactive.html'
        interactive.write_text('''<!doctype html><meta charset="utf-8">
<style>body{margin:0;height:2500px;background:red}button{position:fixed;top:0;left:0;width:200px;height:60px}
input{position:fixed;top:80px;left:0;width:200px;height:40px}</style>
<button onclick="paint('lime');sound()">Play</button><input oninput="paint('blue')">
<script>function paint(c){document.body.style.background=c}
window.onscroll=()=>paint('magenta');let ctx;
function sound(){if(ctx)return;ctx=new AudioContext();let o=ctx.createOscillator(),g=ctx.createGain();
o.frequency.value=660;g.gain.value=.1;o.connect(g).connect(ctx.destination);o.start();ctx.resume()}
</script>''', encoding='utf-8')
        app('interaction', '--browser-interaction-test', interactive, '--record', output / 'web-audio.mkv')
        browser_levels = []
        for seconds in (0.8, 2.8, 4.8):
            pcm = media('-ss', seconds, '-i', output / 'web-audio-00000.mkv', '-t', 0.4, '-vn',
                        '-ar', 48000, '-ac', 1, '-f', 's16le', '-')
            values = array.array('h', pcm)
            browser_levels.append(math.sqrt(sum(v*v for v in values) / len(values)))
        assert browser_levels[0] > 100 and browser_levels[1] < 5, browser_levels
        assert 0.43 < browser_levels[2] / browser_levels[0] < 0.57, browser_levels
        print(f'PASS recorded browser audio, channel mute and master: {browser_levels}', flush=True)
        app('mixer-panels', '--panels-test', output / 'controls-panels', '--bank-file', tone, '--bank-file', framing)
        if args.controls_only:
            return
    red, blue, still = output / 'red.mp4', output / 'blue.mp4', output / 'still.png'
    media('-f', 'lavfi', '-i', 'color=red:s=640x360:r=30', '-f', 'lavfi', '-i',
          'sine=frequency=700:sample_rate=48000', '-c:a', 'aac', '-c:v', 'libx264', '-t', 11, red)
    media('-f', 'lavfi', '-i', 'color=blue:s=640x360:r=30', '-c:v', 'libx264', '-t', 11, blue)
    media('-f', 'lavfi', '-i', 'color=yellow:s=640x360', '-frames:v', 1, still)
    app('controls', '--input-controls-test', still)
    app('bank', '--smoke', 10, '--record', output / 'bank.mkv', '--bank-test', output / 'bank.lfproject',
        '--bank-file', red, '--bank-file', blue)
    background, inset = pixel('bank', 5, 15, 130), pixel('bank', 5, 250, 130)
    assert background[0] > 175 and max(background[1:]) < 35, background
    assert inset[2] > 175 and max(inset[:2]) < 35, inset
    pcm = media('-ss', 5, '-i', output / 'bank-00000.mkv', '-t', 0.5, '-vn', '-ar', 48000,
                '-ac', 1, '-f', 's16le', '-')
    import array
    assert max(map(abs, array.array('h', pcm))) > 250, 'Decoded clip audio absent'
    page = output / 'graphic.html'
    page.write_text('<!doctype html><style>body { margin:0; background:rgb(240,0,128); }</style>', encoding='utf-8')
    app('browser', '--smoke', 8, '--record', output / 'browser.mkv', '--browser-source', page)
    color = pixel('browser', 5.5, 120, 80)
    assert color[0] > 190 and color[1] < 35 and 80 < color[2] < 165, color
    app('panels', '--panels-test', output / 'panels', '--bank-file', still)
    desktop_checks()
    print('PASS Windows inputs, audio, switching, removal, browser and independent panels', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--ffmpeg-dir', type=Path, required=True)
    parser.add_argument('--sample', type=Path)
    parser.add_argument('--web-url')
    parser.add_argument('--screen', action='store_true')
    parser.add_argument('--extended', action='store_true', help='Also verify mixer and browser interaction')
    parser.add_argument('--transport', action='store_true')
    parser.add_argument('--transport-only', action='store_true')
    parser.add_argument('--canvas-only', action='store_true')
    parser.add_argument('--operator-only', action='store_true', help='Input buttons/keys, fullscreen outputs and panels')
    parser.add_argument('--stream-only', action='store_true')
    parser.add_argument('--receiver-ffmpeg', type=Path, help='FFmpeg with native RTMP listen support')
    parser.add_argument('--desktop-only', action='store_true')
    parser.add_argument('--controls-only', action='store_true')
    parser.add_argument('--development', action='store_true', help='Expose development runtime DLLs')
    parser.add_argument('--interaction-file', type=Path)
    verify(parser.parse_args())
