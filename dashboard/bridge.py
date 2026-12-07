#!/usr/bin/env python3
"""RTScope dashboard bridge.

The browser cannot open a raw TCP socket to the QNX target, so this small
stdlib-only process does it for it:

    QNX target  --TCP 7800-->  bridge  --HTTP-->  browser dashboard

It also works read-only from a captured serial console log, which is the
fallback when the guest network does not come up:

    qemu ... -serial file:serial.log   then   bridge.py --log serial.log

Usage:
    python3 bridge.py --host 10.0.2.15 --port 7800 --http 8090
    python3 bridge.py --log serial.log --http 8090
"""

import argparse
import json
import os
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))


class Hub:
    def __init__(self):
        self.lock = threading.Lock()
        self.latest = b'{"v":null}'
        self.sock = None
        self.connected = False

    def set_state(self, raw):
        with self.lock:
            self.latest = raw

    def get_state(self):
        with self.lock:
            return self.latest

    def send(self, text):
        with self.lock:
            if self.sock is None:
                return False
            try:
                self.sock.sendall((text.strip() + "\n").encode())
                return True
            except OSError:
                self.sock = None
                self.connected = False
                return False


def reader_tcp(hub, host, port):
    while True:
        try:
            s = socket.create_connection((host, port), timeout=5)
            s.settimeout(None)
            with hub.lock:
                hub.sock = s
                hub.connected = True
            print(f"[bridge] connected to {host}:{port}")

            buf = b""
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.strip()
                    if line.startswith(b"{"):
                        hub.set_state(line)
        except OSError as exc:
            print(f"[bridge] target unavailable ({exc}); retrying")
        finally:
            with hub.lock:
                hub.sock = None
                hub.connected = False
        time.sleep(1.0)


def reader_log(hub, path):
    """Follow a QEMU serial log and pick up the NDJSON lines."""
    print(f"[bridge] reading telemetry from {path}")
    while not os.path.exists(path):
        time.sleep(0.5)
    with open(path, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        buf = b""
        while True:
            chunk = fh.read(65536)
            if not chunk:
                time.sleep(0.2)
                continue
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                line = line.strip()
                if line.startswith(b"{"):
                    hub.set_state(line)


class Handler(BaseHTTPRequestHandler):
    hub = None

    def log_message(self, *args):  # keep the console readable
        pass

    def _send(self, code, body, ctype="application/json"):
        self.send_response(code)
        self.send_header("content-type", ctype)
        self.send_header("cache-control", "no-store")
        self.send_header("content-length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            try:
                with open(os.path.join(HERE, "index.html"), "rb") as fh:
                    self._send(200, fh.read(), "text/html; charset=utf-8")
            except OSError:
                self._send(500, b'{"error":"index.html missing"}')
        elif self.path.startswith("/api/state"):
            self._send(200, self.hub.get_state())
        else:
            self._send(404, b'{"error":"not found"}')

    def do_POST(self):
        if not self.path.startswith("/api/cmd"):
            self._send(404, b'{"error":"not found"}')
            return

        length = int(self.headers.get("content-length") or 0)
        body = self.rfile.read(length).decode("utf-8", "replace").strip()
        ok = self.hub.send(body) if body else False
        self._send(200, json.dumps({"ok": ok, "cmd": body}).encode())


def main():
    ap = argparse.ArgumentParser(description="RTScope dashboard bridge")
    ap.add_argument("--host", default="10.0.2.15", help="QNX target address")
    ap.add_argument("--port", type=int, default=7800, help="telemetry TCP port")
    ap.add_argument("--http", type=int, default=8090, help="local dashboard port")
    ap.add_argument("--log", help="follow a serial log instead of connecting over TCP")
    args = ap.parse_args()

    hub = Hub()
    Handler.hub = hub

    if args.log:
        threading.Thread(target=reader_log, args=(hub, args.log), daemon=True).start()
    else:
        threading.Thread(target=reader_tcp, args=(hub, args.host, args.port),
                         daemon=True).start()

    srv = ThreadingHTTPServer(("127.0.0.1", args.http), Handler)
    print(f"[bridge] dashboard on http://127.0.0.1:{args.http}")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
