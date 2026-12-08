#!/usr/bin/env python3
"""Render a local HTML file or a public HTTPS page in an isolated Chromium profile."""

from contextlib import contextmanager, nullcontext
import base64
import hashlib
import ipaddress
import json
import os
import queue
from pathlib import Path
import re
import shutil
import signal
import select
import socket
import socketserver
import subprocess
import struct
import sys
import tempfile
import threading
import time
from urllib.parse import urlsplit, unquote
from urllib.request import url2pathname


class DevToolsSocket:
    """Loopback-only WebSocket transport for Chromium on Windows (stdlib only)."""
    def __init__(self, port, path):
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=15)
        key = base64.b64encode(os.urandom(16)).decode("ascii")
        self.socket.sendall((f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n"
                             "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                             f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        self.pending = b""
        while b"\r\n\r\n" not in self.pending:
            self.pending += self.socket.recv(4096)
            if len(self.pending) > 16384:
                raise RuntimeError("Invalid browser handshake")
        header, self.pending = self.pending.split(b"\r\n\r\n", 1)
        expected = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest())
        if not header.startswith(b"HTTP/1.1 101 ") or expected not in header:
            raise RuntimeError("Browser debugging connection was rejected")

    def exact(self, length):
        while len(self.pending) < length:
            data = self.socket.recv(min(65536, length - len(self.pending)))
            if not data:
                raise RuntimeError("Browser process exited")
            self.pending += data
        data, self.pending = self.pending[:length], self.pending[length:]
        return data

    def send(self, data, opcode=1):
        size = len(data)
        header = bytes([0x80 | opcode])
        if size < 126:
            header += bytes([0x80 | size])
        elif size < 65536:
            header += bytes([0x80 | 126]) + struct.pack("!H", size)
        else:
            header += bytes([0x80 | 127]) + struct.pack("!Q", size)
        mask = os.urandom(4)
        self.socket.sendall(header + mask + bytes(value ^ mask[i % 4] for i, value in enumerate(data)))

    def read(self):
        message = bytearray()
        while True:
            first, second = self.exact(2)
            size = second & 127
            if size == 126:
                size = struct.unpack("!H", self.exact(2))[0]
            elif size == 127:
                size = struct.unpack("!Q", self.exact(8))[0]
            if size + len(message) > 8 * 1024 * 1024 or second & 128:
                raise RuntimeError("Invalid browser frame")
            data = self.exact(size)
            opcode = first & 15
            if opcode == 8:
                raise RuntimeError("Browser connection closed")
            if opcode == 9:
                self.send(data, 10)
                continue
            if opcode == 10:
                continue
            if opcode not in (0, 1):
                raise RuntimeError("Invalid browser message")
            message.extend(data)
            if first & 128:
                return json.loads(message)

    def close(self):
        self.socket.close()


class PublicHttpsProxy(socketserver.ThreadingTCPServer):
    daemon_threads = True


class HttpsTunnel(socketserver.StreamRequestHandler):
    def handle(self):
        self.request.settimeout(10)
        try:
            method, authority, version = self.rfile.readline(4096).decode("ascii").split()
            target = urlsplit("//" + authority)
            if method != "CONNECT" or target.port != 443 or not target.hostname or target.username is not None:
                return
            for _ in range(64):
                if self.rfile.readline(4096) == b"\r\n":
                    break
            else:
                return
            addresses = socket.getaddrinfo(target.hostname, 443, family=socket.AF_INET, type=socket.SOCK_STREAM)
            for family, kind, protocol, _, address in addresses:
                ip = ipaddress.ip_address(address[0])
                if not ip.is_global or ip.is_multicast:
                    continue
                with socket.socket(family, kind, protocol) as upstream:
                    upstream.settimeout(5)
                    try:
                        upstream.connect(address)
                    except OSError:
                        continue
                    self.request.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                    while True:
                        readable, _, _ = select.select([self.request, upstream], [], [], 30)
                        if not readable:
                            return
                        for source in readable:
                            data = source.recv(65536)
                            if not data:
                                return
                            destination = upstream if source is self.request else self.request
                            destination.sendall(data)
                    return
        except (OSError, ValueError):
            return


@contextmanager
def https_proxy():
    with PublicHttpsProxy(("127.0.0.1", 0), HttpsTunnel) as proxy:
        thread = threading.Thread(target=proxy.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"http://127.0.0.1:{proxy.server_address[1]}"
        finally:
            proxy.shutdown()
            thread.join()


class Browser:
    def __init__(self, process, root, transport=None):
        self.process = process
        self.root = root
        self.pending = b""
        self.sequence = 0
        self.transport = transport

    def send(self, method, params=None, session=None):
        self.sequence += 1
        message = {"id": self.sequence, "method": method, "params": params or {}}
        if session:
            message["sessionId"] = session
        if self.transport:
            self.transport.send(json.dumps(message).encode())
        else:
            self.process.stdin.write(json.dumps(message).encode() + b"\0")
            self.process.stdin.flush()
        return self.sequence

    def read(self):
        if self.transport:
            return self.transport.read()
        while b"\0" not in self.pending:
            data = os.read(self.process.stdout.fileno(), 65536)
            if not data:
                raise RuntimeError("Browser process exited")
            self.pending += data
            if len(self.pending) > 8 * 1024 * 1024:
                raise RuntimeError("Browser response exceeded the frame limit")
        message, self.pending = self.pending.split(b"\0", 1)
        return json.loads(message)

    def handle_request(self, event):
        payload = event["params"]
        url = urlsplit(payload["request"]["url"])
        local = self.root is not None and url.scheme == "file" and not url.netloc
        if local:
            local = Path(url2pathname(url.path)).resolve().is_relative_to(self.root)
        parameters = {"requestId": payload["requestId"]}
        remote = self.root is None and url.scheme == "https"
        if local or remote or url.scheme in ("data", "blob"):
            self.send("Fetch.continueRequest", parameters, event["sessionId"])
        else:
            parameters["errorReason"] = "BlockedByClient"
            self.send("Fetch.failRequest", parameters, event["sessionId"])

    def call(self, method, params=None, session=None):
        request = self.send(method, params, session)
        while True:
            message = self.read()
            if message.get("method") == "Fetch.requestPaused":
                self.handle_request(message)
            if message.get("id") == request:
                if "error" in message:
                    raise RuntimeError(f"{method}: {message['error'].get('message', 'failed')}")
                return message.get("result", {})


def wait_for_windows_devtools(endpoint, process, stopped):
    address = re.compile(r"([0-9]{1,5})\n(/devtools/browser/[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-"
                         r"[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})")
    deadline = time.monotonic() + 20
    while not stopped.is_set():
        if process.poll() is not None or time.monotonic() >= deadline:
            raise RuntimeError("The browser did not start its rendering connection")
        try:
            # On Windows the file may exist while Chromium still holds it open for writing.
            contents = endpoint.read_text(encoding="ascii")
        except (FileNotFoundError, PermissionError, UnicodeDecodeError):
            contents = ""
        match = address.fullmatch(contents.rstrip())
        if match and 0 < (port := int(match[1])) <= 65535:
            return port, match[2]
        stopped.wait(0.05)
    return None


def graphics_data_script(target_url, payload, update_event):
    return f"""
        (() => {{
            if (window !== window.top || location.href !== {json.dumps(target_url)}) return;
            if (Object.hasOwn(window, 'liveforge')) {{
                window.dispatchEvent(new CustomEvent({json.dumps(update_event)}, {{detail: {json.dumps(payload)}}}));
                return;
            }}
            const parse = JSON.parse;
            const freeze = Object.freeze;
            const values = Object.values;
            const notify = window.dispatchEvent.bind(window);
            const EventType = Event;
            function snapshot(payload) {{
                const next = parse(payload);
                const pending = [next];
                while (pending.length) {{
                    const node = pending.pop();
                    for (const value of values(node)) {{
                        if (value !== null && typeof value === 'object') pending.push(value);
                    }}
                    freeze(node);
                }}
                return next;
            }}
            let data = snapshot({json.dumps(payload)});
            Object.defineProperty(window, 'liveforge', {{value: freeze({{get data() {{ return data; }}}})}});
            window.addEventListener({json.dumps(update_event)}, event => {{
                data = snapshot(event.detail);
                notify(new EventType('liveforge-data'));
            }});
        }})();
    """


def publish_graphics_data(browser, session, target_url, payload, update_event, previous_script):
    script = browser.call("Page.addScriptToEvaluateOnNewDocument", {
        "source": graphics_data_script(target_url, payload, update_event),
    }, session)["identifier"]
    if previous_script is not None:
        browser.call("Page.removeScriptToEvaluateOnNewDocument", {"identifier": previous_script}, session)
        browser.call("Runtime.evaluate", {"expression": f"""
            if (window === window.top && location.href === {json.dumps(target_url)}) {{
                window.dispatchEvent(new CustomEvent({json.dumps(update_event)}, {{detail: {json.dumps(payload)}}}));
            }}
        """}, session)
    return script


def render(page, executable=None, read_graphics_data=False):
    chromium = executable or shutil.which("chromium") or shutil.which("google-chrome")
    if not chromium:
        raise RuntimeError("Install Chromium to load an HTML graphic")
    remote = urlsplit(page).scheme == "https"
    root = None if remote else Path(page).resolve(strict=True).parent
    target_url = page if remote else Path(page).resolve(strict=True).as_uri()
    payload = None
    update_event = None
    if read_graphics_data:
        if remote:
            raise RuntimeError("Graphics data is available only to a local HTML source")
        line = sys.stdin.buffer.readline(64 * 1024 + 2)
        if not line.endswith(b"\n") or len(line) > 64 * 1024 + 1:
            raise RuntimeError("Invalid graphics data length")
        payload = line[:-1].decode("utf-8")
        update_event = "liveforge-" + os.urandom(16).hex()
    with (https_proxy() if remote else nullcontext("http://127.0.0.1:9")) as proxy, \
            tempfile.TemporaryDirectory(prefix="liveforge-browser-", ignore_cleanup_errors=True) as profile:
        args = [
            chromium, "--headless", "--disable-extensions",
            "--disable-background-networking", "--no-first-run", "--no-default-browser-check",
            f"--proxy-server={proxy}", "--proxy-bypass-list=<-loopback>",
            "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", "--disable-quic",
            "--force-webrtc-ip-handling-policy=disable_non_proxied_udp",
            f"--user-data-dir={profile}", "about:blank",
        ]
        windows = os.name == "nt"
        args.append("--remote-debugging-port=0" if windows else "--remote-debugging-pipe")
        command = args if windows else ["/bin/sh", "-c", 'exec 3<&0 4>&1 1>/dev/null; exec "$@"', "cdp", *args]
        stopped = threading.Event()
        commands = queue.Queue(maxsize=256)
        def watch_parent():
            for line in sys.stdin:
                if line.strip() == "quit":
                    break
                try:
                    event = json.loads(line)
                    if isinstance(event, dict):
                        commands.put(event)
                except (ValueError, TypeError):
                    continue
            stopped.set()
        threading.Thread(target=watch_parent, daemon=True).start()
        with subprocess.Popen(
            command,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW if windows else 0,
        ) as process:
            sys.stdout.write(json.dumps({"event": "browser-started", "pid": process.pid}) + "\n")
            sys.stdout.flush()
            transport = None
            try:
                if windows:
                    endpoint = wait_for_windows_devtools(Path(profile) / "DevToolsActivePort", process, stopped)
                    if endpoint is None:
                        return
                    transport = DevToolsSocket(*endpoint)
                browser = Browser(process, root, transport)
                targets = browser.call("Target.getTargets")["targetInfos"]
                target = next(item for item in targets if item["type"] == "page")
                session = browser.call("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True,
                })["sessionId"]
                browser.call("Page.enable", session=session)
                browser.call("Fetch.enable", {"patterns": [{"urlPattern": "*"}]}, session)
                graphics_script = None
                if payload is not None:
                    graphics_script = publish_graphics_data(browser, session, target_url, payload, update_event, None)
                browser.call("Emulation.setDeviceMetricsOverride", {
                    "width": 960, "height": 540, "deviceScaleFactor": 1, "mobile": False,
                }, session)
                browser.call("Emulation.setDefaultBackgroundColorOverride", {
                    "color": {"r": 0, "g": 0, "b": 0, "a": 0},
                }, session)
                navigation = browser.call("Page.navigate", {"url": target_url}, session)
                if navigation.get("errorText"):
                    raise RuntimeError("Could not open the browser source")
                # Paint progressively: a slow image or script must not hide the page.
                page_zoom = 1.0
                first_frame_deadline = time.monotonic() + 20
                painted = False
                while not stopped.is_set():
                    started = time.monotonic()
                    for _ in range(64):
                        try:
                            event = commands.get_nowait()
                        except queue.Empty:
                            break
                        kind = event.get("type")
                        if kind == "graphicsData" and graphics_script is not None:
                            data = event.get("data")
                            if not isinstance(data, dict):
                                continue
                            next_payload = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
                            if next_payload != payload and len(next_payload.encode("utf-8")) <= 64 * 1024:
                                payload = next_payload
                                graphics_script = publish_graphics_data(
                                    browser, session, target_url, payload, update_event, graphics_script)
                        elif kind == "zoom":
                            page_zoom = max(0.5, min(3.0, float(event.get("value", 1))))
                            browser.call("Emulation.setDeviceMetricsOverride", {
                                "width": round(960 / page_zoom), "height": round(540 / page_zoom),
                                "deviceScaleFactor": page_zoom, "mobile": False,
                            }, session)
                        elif kind == "text":
                            browser.call("Input.insertText", {"text": str(event.get("text", ""))[:4096]}, session)
                        elif kind == "key":
                            browser.call("Input.dispatchKeyEvent", {
                                "type": "keyUp" if event.get("up") else "rawKeyDown",
                                "key": str(event.get("key", ""))[:32],
                                "windowsVirtualKeyCode": int(event.get("code", 0)),
                                "modifiers": int(event.get("modifiers", 0)) & 15,
                            }, session)
                        elif kind in ("mousePressed", "mouseReleased", "mouseMoved", "mouseWheel"):
                            params = {
                                "type": kind, "x": max(0, min(959, float(event.get("x", 0)))) / page_zoom,
                                "y": max(0, min(539, float(event.get("y", 0)))) / page_zoom,
                                "button": event.get("button") if event.get("button") in ("left", "right", "middle") else "none",
                                "buttons": int(event.get("buttons", 0)) & 7,
                                "modifiers": int(event.get("modifiers", 0)) & 15,
                            }
                            if kind == "mouseWheel":
                                params.update(deltaX=float(event.get("deltaX", 0)), deltaY=float(event.get("deltaY", 0)))
                            elif kind != "mouseMoved":
                                params["clickCount"] = max(1, min(2, int(event.get("clickCount", 1))))
                            browser.call("Input.dispatchMouseEvent", params, session)
                    try:
                        result = browser.call("Page.captureScreenshot", {
                            "format": "png", "fromSurface": True, "optimizeForSpeed": True,
                        }, session)
                    except RuntimeError:
                        if painted or time.monotonic() >= first_frame_deadline:
                            raise
                        stopped.wait(0.05)
                        continue
                    painted = True
                    sys.stdout.write(result["data"] + "\n")
                    sys.stdout.flush()
                    stopped.wait(max(0, 0.125 - (time.monotonic() - started)))
            finally:
                if transport:
                    try:
                        transport.send(json.dumps({"id": 999999, "method": "Browser.close"}).encode())
                        process.wait(timeout=1)
                    except (OSError, subprocess.TimeoutExpired):
                        pass
                    transport.close()
                process.terminate()
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def interrupt(_signal, _frame):
    raise KeyboardInterrupt


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, interrupt)
    try:
        render(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None, sys.argv[3:] == ["--graphics-data"])
    except BrokenPipeError:
        os._exit(0)
    except KeyboardInterrupt:
        pass
    except Exception as failure:
        print(str(failure), file=sys.stderr)
        sys.exit(1)
