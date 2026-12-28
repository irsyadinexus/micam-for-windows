"""Local HTTP server: user interface, app API and go2rtc media tunnel."""

from __future__ import annotations

import json
import logging
import select
import socket
import sys
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from .service import MiCamService, ServiceError

log = logging.getLogger(__name__)

STATIC_FILES = {
    "index.html": "text/html; charset=utf-8",
    "app.js": "text/javascript; charset=utf-8",
    "style.css": "text/css; charset=utf-8",
    "video-rtc.js": "text/javascript; charset=utf-8",
}

CSP = (
    "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data: blob:; media-src 'self' blob:; connect-src 'self' ws:; "
    "object-src 'none'; base-uri 'none'; frame-ancestors 'none'"
)


class MiCamHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address, service: MiCamService, web_dir: Path):
        self.service = service
        self.web_dir = Path(web_dir)
        super().__init__(address, AppHandler)

    def handle_error(self, request, client_address):
        exc = sys.exc_info()[1]
        if isinstance(exc, (ConnectionResetError, ConnectionAbortedError, BrokenPipeError)):
            return
        log.debug("Request handler error from %s", client_address, exc_info=exc)


class AppHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "MiCam/1.0"
    server: MiCamHTTPServer

    def log_message(self, fmt, *args):  # noqa: A003
        log.debug("%s %s", self.address_string(), fmt % args)

    # -- response helpers ---------------------------------------------

    def _send_bytes(self, status: int, data: bytes, content_type: str, extra: dict | None = None):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        for key, value in (extra or {}).items():
            self.send_header(key, value)
        self.end_headers()
        if self.command != "HEAD":
            try:
                self.wfile.write(data)
            except OSError:
                pass

    def _json(self, status: int, payload):
        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self._send_bytes(status, data, "application/json; charset=utf-8")

    def _error(self, status: int, message: str):
        self._json(status, {"status": "error", "error": message})

    def _allowed_origin(self) -> bool:
        origin = self.headers.get("Origin")
        if not origin:
            return True
        port = self.server.server_address[1]
        return origin in {f"http://127.0.0.1:{port}", f"http://localhost:{port}"}

    # -- GET ------------------------------------------------------------

    def do_GET(self):  # noqa: N802
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        if path == "/g2r/ws":
            return self._proxy_ws(parsed)
        if path.startswith("/api/"):
            if not self._allowed_origin():
                return self._error(403, "Forbidden origin.")
            if path == "/api/app/state":
                try:
                    return self._json(200, self.server.service.state())
                except Exception:
                    log.exception("State request failed")
                    return self._error(500, "Could not read the application state.")
            if path == "/api/app/logs":
                query = urllib.parse.parse_qs(parsed.query)
                try:
                    tail = int((query.get("tail") or ["250"])[0])
                except ValueError:
                    tail = 250
                try:
                    return self._json(200, self.server.service.logs(tail))
                except Exception:
                    log.exception("Log request failed")
                    return self._error(500, "Could not read the logs.")
            if path == "/api/app/health":
                return self._json(200, {"status": "ok"})
            return self._error(404, "Not found.")
        return self._static(path)

    # -- POST -----------------------------------------------------------

    def do_POST(self):  # noqa: N802
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        if not path.startswith("/api/app/"):
            return self._error(404, "Not found.")
        if not self._allowed_origin() or self.headers.get("X-MiCam") != "1":
            return self._error(403, "Forbidden request.")
        try:
            length = int(self.headers.get("Content-Length") or "0")
        except ValueError:
            length = 0
        if length < 0 or length > 64 * 1024:
            return self._error(413, "Request is too large.")
        raw = self.rfile.read(length) if length else b""
        try:
            payload = json.loads(raw.decode("utf-8")) if raw else {}
        except (UnicodeDecodeError, ValueError):
            return self._error(400, "Invalid JSON body.")
        if not isinstance(payload, dict):
            return self._error(400, "Invalid request.")

        service = self.server.service
        handlers = {
            "/api/app/login": service.login,
            "/api/app/logout": service.logout,
            "/api/app/devices": service.devices,
            "/api/app/cameras": service.add_camera,
            "/api/app/cameras/update": service.update_camera,
            "/api/app/cameras/remove": service.remove_camera,
            "/api/app/snapshot": service.snapshot,
            "/api/app/firewall/allow": lambda _payload: service.allow_firewall(),
            "/api/app/open": service.open_folder,
        }
        handler = handlers.get(path)
        if handler is None:
            return self._error(404, "Not found.")
        try:
            result = handler(payload)
        except ServiceError as exc:
            return self._error(400, str(exc))
        except Exception:
            log.exception("Unhandled error in %s", path)
            return self._error(500, "An unexpected error occurred. Check the logs for details.")
        return self._json(200, result)

    def _method_not_allowed(self):
        return self._error(405, "Method not allowed.")

    do_PUT = _method_not_allowed  # noqa: N815
    do_DELETE = _method_not_allowed  # noqa: N815
    do_PATCH = _method_not_allowed  # noqa: N815

    # -- static files ----------------------------------------------------

    def _static(self, path: str):
        name = "index.html" if path in ("", "/") else path.lstrip("/")
        content_type = STATIC_FILES.get(name)
        if content_type is None:
            return self._send_bytes(404, b"Not found", "text/plain; charset=utf-8")
        try:
            data = (self.server.web_dir / name).read_bytes()
        except OSError:
            return self._send_bytes(404, b"Not found", "text/plain; charset=utf-8")
        extra = {"Content-Security-Policy": CSP} if name == "index.html" else {}
        return self._send_bytes(200, data, content_type, extra)

    # -- websocket tunnel to go2rtc -------------------------------------

    def _proxy_ws(self, parsed: urllib.parse.SplitResult):
        if not self._allowed_origin():
            return self._error(403, "Forbidden origin.")
        upgrade = (self.headers.get("Upgrade") or "").lower()
        key = self.headers.get("Sec-WebSocket-Key")
        version = self.headers.get("Sec-WebSocket-Version") or "13"
        if upgrade != "websocket" or not key:
            return self._error(400, "WebSocket upgrade required.")
        query = parsed.query
        if not query:
            return self._error(400, "Missing stream name.")
        engine = self.server.service.go2rtc
        if not engine.alive() or not engine.api_port:
            return self._error(503, "The camera engine is not running.")
        upstream = None
        try:
            upstream = socket.create_connection(("127.0.0.1", engine.api_port), timeout=8.0)
            upstream.settimeout(None)
            request = (
                f"GET /api/ws?{query} HTTP/1.1\r\n"
                f"Host: 127.0.0.1:{engine.api_port}\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                f"Sec-WebSocket-Key: {key}\r\n"
                f"Sec-WebSocket-Version: {version}\r\n\r\n"
            ).encode("latin-1", "replace")
            upstream.sendall(request)
            buffer = bytearray()
            while b"\r\n\r\n" not in buffer:
                chunk = upstream.recv(4096)
                if not chunk:
                    break
                buffer.extend(chunk)
                if len(buffer) > 131072:
                    break
            head, sep, rest = bytes(buffer).partition(b"\r\n\r\n")
            first_line = head.split(b"\r\n", 1)[0] if head else b""
            if not sep or b" 101 " not in first_line + b" ":
                if head:
                    self.wfile.write(head + b"\r\n\r\n" + rest)
                    self.wfile.flush()
                    self.close_connection = True
                else:
                    self._error(502, "The camera engine refused the connection.")
                return
            self.wfile.write(head + b"\r\n\r\n" + rest)
            self.wfile.flush()
            self.close_connection = True
            self._relay(self.connection, upstream)
        except OSError as exc:
            log.debug("WebSocket tunnel error: %s", exc)
        finally:
            if upstream is not None:
                try:
                    upstream.close()
                except OSError:
                    pass

    @staticmethod
    def _relay(client: socket.socket, upstream: socket.socket):
        client.settimeout(None)
        sockets = [client, upstream]
        while True:
            try:
                readable, _, errors = select.select(sockets, [], sockets, 60.0)
            except (OSError, ValueError):
                return
            if errors:
                return
            if not readable:
                continue
            for sock in readable:
                try:
                    data = sock.recv(65536)
                except OSError:
                    return
                if not data:
                    return
                peer = upstream if sock is client else client
                try:
                    peer.sendall(data)
                except OSError:
                    return


def create_server(
    service: MiCamService, web_dir: Path, port: int = 0, host: str = "127.0.0.1"
) -> MiCamHTTPServer:
    return MiCamHTTPServer((host, port), service, web_dir)
