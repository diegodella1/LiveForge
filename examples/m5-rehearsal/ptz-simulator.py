#!/usr/bin/env python3
"""Run the M5 camera rehearsal on IPv4 loopback using only Python's standard library."""

import argparse
import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from socketserver import DatagramRequestHandler, UDPServer
from struct import pack, unpack
from threading import Thread
import time
from urllib.parse import urlsplit
from xml.etree import ElementTree as ET
from xml.sax.saxutils import escape


LOOPBACK = "127.0.0.1"
SOAP = "http://www.w3.org/2003/05/soap-envelope"
PTZ = "http://www.onvif.org/ver20/ptz/wsdl"
SCHEMA = "http://www.onvif.org/ver10/schema"


class OnvifHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        if urlsplit(self.path).path != "/camera.ts":
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "video/mp2t")
        self.end_headers()
        try:
            media = self.server.media
            chunk = 188 * 4
            # A short initial burst lets the receiver inspect the stream before pacing it.
            first = chunk * 30
            self.wfile.write(media[:first])
            for offset in range(first, len(media), chunk):
                self.wfile.write(media[offset:offset + chunk])
                time.sleep(240 * chunk / len(media))
        except (ConnectionError, TimeoutError):
            pass

    def do_POST(self):
        if self.path != "/ptz":
            self.send_error(404)
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 16384:
                raise ValueError("Invalid message length")
            envelope = ET.fromstring(self.rfile.read(length))
            command = envelope.find(f"{{{SOAP}}}Body")[0]
            namespace, action = command.tag.split("}", 1)
            if namespace != "{" + PTZ or command.findtext(f"{{{PTZ}}}ProfileToken") != "rehearsal":
                raise ValueError("Invalid rehearsal profile")
            fields = self.control(action, command)
        except (ET.ParseError, IndexError, KeyError, TypeError, ValueError):
            self.send_error(400, "Invalid rehearsal request")
            return
        print(f"ONVIF {action}", flush=True)
        body = (f'<s:Envelope xmlns:s="{SOAP}" xmlns:p="{PTZ}" xmlns:t="{SCHEMA}">'
                f'<s:Body><p:{action}Response>{fields}</p:{action}Response></s:Body></s:Envelope>').encode()
        self.respond("application/soap+xml", body)

    def respond(self, content_type, body):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except ConnectionError:
            pass

    def control(self, action, command):
        camera = self.server
        if action == "GetStatus":
            pan, tilt, zoom = camera.position
            moving = "MOVING" if time.monotonic() < camera.moving_until else "IDLE"
            return (f'<p:PTZStatus><t:Position><t:PanTilt x="{pan:.2f}" y="{tilt:.2f}"/><t:Zoom x="{zoom:.2f}"/>'
                    f'</t:Position><t:MoveStatus><t:PanTilt>{moving}</t:PanTilt><t:Zoom>{moving}</t:Zoom>'
                    '</t:MoveStatus></p:PTZStatus>')
        if action == "GetPresets":
            return "".join(f'<p:Preset token="{key}"><t:Name>{escape(name)}</t:Name></p:Preset>'
                           for key, (name, _) in camera.presets.items())
        if action == "SetPreset":
            token = str(len(camera.presets) + 1)
            camera.presets[token] = command.findtext(f"{{{PTZ}}}PresetName", "Preset"), camera.position
            return f"<p:PresetToken>{token}</p:PresetToken>"
        if action == "GotoPreset":
            camera.position = camera.presets[command.findtext(f"{{{PTZ}}}PresetToken")][1]
            camera.moving_until = time.monotonic() + 1
        elif action == "ContinuousMove":
            pan_tilt = command.find(f".//{{{SCHEMA}}}PanTilt")
            zoom = command.find(f".//{{{SCHEMA}}}Zoom")
            axes = pan_tilt.attrib if pan_tilt is not None else {}
            deltas = axes.get("x", "0"), axes.get("y", "0"), zoom.get("x", "0") if zoom is not None else "0"
            camera.position = tuple(max(-1, min(1, current + float(step) / 2))
                                    for current, step in zip(camera.position, deltas))
            camera.moving_until = time.monotonic() + 1
        elif action == "Stop":
            camera.moving_until = 0
        else:
            raise ValueError("Unsupported rehearsal command")
        return ""

    def log_message(self, *_args):
        # The command log omits routine HTTP requests and request headers.
        pass


def visca_digits(value):
    return bytes((value >> shift) & 15 for shift in (12, 8, 4, 0))


class ViscaHandler(DatagramRequestHandler):
    def handle(self):
        frame, socket = self.request
        if len(frame) < 9:
            return
        kind, length, sequence = unpack("!HHI", frame[:8])
        data = frame[8:]
        if length != len(data):
            return
        if kind == 0x0200 and data == b"\x01":
            socket.sendto(pack("!HHI", 0x0201, 1, sequence) + data, self.client_address)
            return
        if kind not in (0x0100, 0x0110) or data[0] != 0x81 or data[-1] != 0xff:
            return
        label, replies = self.control(kind, data)
        print(f"VISCA {label}", flush=True)
        for reply in replies:
            socket.sendto(pack("!HHI", 0x0111, len(reply), sequence) + reply, self.client_address)

    def control(self, kind, data):
        camera = self.server
        pan, tilt, zoom = camera.position
        completed = bytes.fromhex("9041ff"), bytes.fromhex("9051ff")
        if kind == 0x0110:
            if data == bytes.fromhex("81090612ff"):
                return "Pan/tilt position", [b"\x90\x50" + visca_digits(pan) + visca_digits(tilt) + b"\xff"]
            if data == bytes.fromhex("81090447ff"):
                return "Zoom position", [b"\x90\x50" + visca_digits(zoom) + b"\xff"]
        elif len(data) == 9 and data[1:4] == bytes.fromhex("010601"):
            directions = {1: -1, 2: 1, 3: 0}
            horizontal, vertical = directions.get(data[6], 0), -directions.get(data[7], 0)
            camera.position = pan + horizontal * data[4], tilt + vertical * data[5], zoom
            return ("Pan/tilt jog" if horizontal or vertical else "Pan/tilt Stop"), completed
        elif len(data) == 6 and data[1:4] == bytes.fromhex("010407"):
            value = data[4]
            if value == 0:
                return "Zoom Stop", completed
            step = (value & 15) + 1
            camera.position = pan, tilt, max(0, min(65535, zoom + (step if value < 0x30 else -step)))
            return "Zoom jog", completed
        elif len(data) == 7 and data[1:4] == bytes.fromhex("01043f"):
            slot = data[5]
            if data[4] == 1:
                camera.presets[slot] = camera.position
                return f"Store preset {slot + 1}", completed
            if data[4] == 2 and slot in camera.presets:
                camera.position = camera.presets[slot]
                return f"Recall preset {slot + 1}", completed
        elif data == bytes.fromhex("8121ff"):
            return "Cancel preset", [bytes.fromhex("906104ff")]
        return "Unsupported rehearsal command", [bytes.fromhex("906002ff")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--http-port", type=int, default=8766)
    parser.add_argument("--visca-port", type=int, default=52381)
    args = parser.parse_args()
    media = Path(__file__).with_name("media").joinpath("ptz-test-frame.ts.gz")
    with ThreadingHTTPServer((LOOPBACK, args.http_port), OnvifHandler) as http, \
            UDPServer((LOOPBACK, args.visca_port), ViscaHandler) as visca:
        http.media = gzip.decompress(media.read_bytes())
        http.position = (0.0, 0.0, 0.0)
        http.moving_until = 0
        http.presets = {"1": ("Wide shot", http.position)}
        visca.position = (0, 0, 0)
        visca.presets = {0: visca.position}
        Thread(target=visca.serve_forever, daemon=True).start()
        print(f"Network stream   http://{LOOPBACK}:{http.server_port}/camera.ts", flush=True)
        print(f"ONVIF service    http://{LOOPBACK}:{http.server_port}/ptz (profile rehearsal)", flush=True)
        print(f"VISCA Sony UDP   {LOOPBACK}:{visca.server_address[1]}", flush=True)
        print("Press Ctrl+C to stop the simulator.", flush=True)
        try:
            http.serve_forever()
        except KeyboardInterrupt:
            visca.shutdown()


if __name__ == "__main__":
    main()
