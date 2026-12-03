#!/usr/bin/env python3
"""Render a local HTML file or a public HTTPS page in an isolated Chromium profile."""

from contextlib import contextmanager, nullcontext
import ipaddress
import json
import os
from pathlib import Path
import shutil
import signal
import select
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import urlsplit, unquote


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
    def __init__(self, process, root):
        self.process = process
        self.root = root
        self.pending = b""
        self.sequence = 0

    def send(self, method, params=None, session=None):
        self.sequence += 1
        message = {"id": self.sequence, "method": method, "params": params or {}}
        if session:
            message["sessionId"] = session
        self.process.stdin.write(json.dumps(message).encode() + b"\0")
        self.process.stdin.flush()
        return self.sequence

    def read(self):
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
            local = Path(unquote(url.path)).resolve().is_relative_to(self.root)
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
                    raise RuntimeError(f"{method} failed")
                return message.get("result", {})


def render(page):
    chromium = shutil.which("chromium") or shutil.which("google-chrome")
    if not chromium:
        raise RuntimeError("Install Chromium to load an HTML graphic")
    remote = urlsplit(page).scheme == "https"
    root = None if remote else Path(page).resolve(strict=True).parent
    target_url = page if remote else Path(page).resolve(strict=True).as_uri()
    with (https_proxy() if remote else nullcontext("http://127.0.0.1:9")) as proxy, \
            tempfile.TemporaryDirectory(prefix="liveforge-browser-") as profile:
        args = [
            chromium, "--headless", "--remote-debugging-pipe", "--disable-extensions",
            "--disable-background-networking", "--no-first-run", "--no-default-browser-check",
            f"--proxy-server={proxy}", "--proxy-bypass-list=<-loopback>",
            "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", "--disable-quic",
            "--force-webrtc-ip-handling-policy=disable_non_proxied_udp",
            f"--user-data-dir={profile}", "about:blank",
        ]
        # Chromium uses descriptors 3 and 4. Leave its standard output off the protocol.
        with subprocess.Popen(
            ["/bin/sh", "-c", 'exec 3<&0 4>&1 1>/dev/null; exec "$@"', "cdp", *args],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
        ) as process:
            try:
                browser = Browser(process, root)
                targets = browser.call("Target.getTargets")["targetInfos"]
                target = next(item for item in targets if item["type"] == "page")
                session = browser.call("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True,
                })["sessionId"]
                browser.call("Page.enable", session=session)
                browser.call("Fetch.enable", {"patterns": [{"urlPattern": "*"}]}, session)
                browser.call("Emulation.setDeviceMetricsOverride", {
                    "width": 960, "height": 540, "deviceScaleFactor": 1, "mobile": False,
                }, session)
                browser.call("Emulation.setDefaultBackgroundColorOverride", {
                    "color": {"r": 0, "g": 0, "b": 0, "a": 0},
                }, session)
                navigation = browser.call("Page.navigate", {"url": target_url}, session)
                if navigation.get("errorText"):
                    raise RuntimeError("Could not open the browser source")
                while True:
                    ready = browser.call("Runtime.evaluate", {
                        "expression": "document.readyState === 'complete'",
                        "returnByValue": True,
                    }, session)
                    if ready["result"].get("value"):
                        break
                    time.sleep(0.05)
                while True:
                    started = time.monotonic()
                    result = browser.call("Page.captureScreenshot", {
                        "format": "png", "fromSurface": True,
                    }, session)
                    sys.stdout.write(result["data"] + "\n")
                    sys.stdout.flush()
                    time.sleep(max(0, 0.125 - (time.monotonic() - started)))
            finally:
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
        render(sys.argv[1])
    except BrokenPipeError:
        os._exit(0)
    except KeyboardInterrupt:
        pass
    except Exception as failure:
        print(str(failure), file=sys.stderr)
        sys.exit(1)
