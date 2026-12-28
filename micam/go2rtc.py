"""Manage the bundled go2rtc engine and its local HTTP API."""

from __future__ import annotations

import atexit
import json
import logging
import os
import socket
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

import yaml

log = logging.getLogger(__name__)

CREATE_NO_WINDOW = 0x08000000 if os.name == "nt" else 0


class Go2RTCError(RuntimeError):
    pass


def free_tcp_port(host: str = "127.0.0.1") -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind((host, 0))
        return sock.getsockname()[1]


def free_webrtc_port(host: str = "0.0.0.0") -> int:
    """Find a port that is free for both UDP and TCP on all interfaces."""
    for _ in range(64):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind((host, 0))
            port = udp.getsockname()[1]
            with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as tcp:
                tcp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 0)
                try:
                    tcp.bind((host, port))
                except OSError:
                    continue
                return port
    raise Go2RTCError("Could not find a free port for WebRTC.")


def clean_message(body, limit: int = 400) -> str:
    if isinstance(body, bytes):
        text = body.decode("utf-8", "replace")
    else:
        text = str(body or "")
    text = " ".join(text.split())
    return text[:limit]


def tail_text(path: Path, max_bytes: int = 48 * 1024) -> str:
    try:
        with open(path, "rb") as handle:
            handle.seek(0, os.SEEK_END)
            size = handle.tell()
            start = max(0, size - max_bytes)
            handle.seek(start)
            data = handle.read()
    except OSError:
        return ""
    text = data.decode("utf-8", "replace")
    if start > 0 and "\n" in text:
        text = text.split("\n", 1)[1]
    return text


def parse_device_source(url: str) -> dict:
    parts = urllib.parse.urlsplit(url)
    query = urllib.parse.parse_qs(parts.query)
    first = lambda key: (query.get(key) or [""])[0]  # noqa: E731
    return {
        "url": url,
        "uid": urllib.parse.unquote(parts.username or ""),
        "region": urllib.parse.unquote(parts.password or ""),
        "ip": parts.hostname or "",
        "did": first("did"),
        "model": first("model"),
    }


def _atomic_write(path: Path, text: str) -> None:
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)


def _windows_process_image(pid: int) -> str | None:
    if os.name != "nt":
        return None
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.QueryFullProcessImageNameW.argtypes = [
        wintypes.HANDLE,
        wintypes.DWORD,
        wintypes.LPWSTR,
        ctypes.POINTER(wintypes.DWORD),
    ]
    kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]

    handle = kernel32.OpenProcess(0x1000, False, int(pid))
    if not handle:
        return None
    try:
        size = wintypes.DWORD(32768)
        buffer = ctypes.create_unicode_buffer(size.value)
        if kernel32.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(size)):
            return buffer.value
        return None
    finally:
        kernel32.CloseHandle(handle)


class Go2RTC:
    def __init__(self, exe: Path, config_path: Path, log_path: Path):
        self.exe = Path(exe).resolve()
        self.config_path = Path(config_path)
        self.log_path = Path(log_path)
        self.pid_path = self.config_path.with_suffix(".pid")
        self.proc: subprocess.Popen | None = None
        self.api_port: int | None = None
        self.rtsp_port: int | None = None
        self.webrtc_port: int | None = None
        self.version: str | None = None
        self._log_handle = None
        self._opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        self._atexit_registered = False

    # -- configuration -------------------------------------------------

    def read_tokens(self) -> dict[str, str]:
        try:
            data = yaml.safe_load(self.config_path.read_text(encoding="utf-8"))
        except FileNotFoundError:
            return {}
        except Exception as exc:  # yaml.YAMLError, OSError
            log.warning("Could not read %s: %s", self.config_path, exc)
            return {}
        if not isinstance(data, dict):
            return {}
        tokens = data.get("xiaomi")
        if not isinstance(tokens, dict):
            return {}
        return {str(k): str(v) for k, v in tokens.items() if v is not None and str(v)}

    def _load_config_dict(self) -> dict:
        try:
            data = yaml.safe_load(self.config_path.read_text(encoding="utf-8"))
        except Exception:
            return {}
        return data if isinstance(data, dict) else {}

    def set_tokens(self, tokens: dict[str, str]) -> None:
        cfg = self._load_config_dict()
        clean = {str(k): str(v) for k, v in tokens.items() if v}
        if clean:
            cfg["xiaomi"] = clean
        else:
            cfg.pop("xiaomi", None)
        _atomic_write(self.config_path, yaml.safe_dump(cfg, sort_keys=False, allow_unicode=True))

    def _write_config(self, api_port: int, rtsp_port: int, webrtc_port: int, tokens: dict[str, str]) -> None:
        cfg: dict = {
            "api": {"listen": f"127.0.0.1:{api_port}"},
            "rtsp": {"listen": f"127.0.0.1:{rtsp_port}"},
            "webrtc": {"listen": f":{webrtc_port}"},
            "log": {"level": "info"},
        }
        if tokens:
            cfg["xiaomi"] = {str(k): str(v) for k, v in tokens.items()}
        self.config_path.parent.mkdir(parents=True, exist_ok=True)
        _atomic_write(self.config_path, yaml.safe_dump(cfg, sort_keys=False, allow_unicode=True))

    # -- process lifecycle ---------------------------------------------

    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def _close_log(self) -> None:
        handle, self._log_handle = self._log_handle, None
        if handle is not None:
            try:
                handle.close()
            except OSError:
                pass

    def _terminate_stale(self) -> None:
        try:
            pid = int(self.pid_path.read_text(encoding="utf-8").strip())
        except (OSError, ValueError):
            try:
                self.pid_path.unlink(missing_ok=True)
            except OSError:
                pass
            return
        image = _windows_process_image(pid)
        if image and os.path.normcase(os.path.abspath(image)) == os.path.normcase(str(self.exe)):
            log.info("Stopping stale go2rtc process pid=%s", pid)
            try:
                subprocess.run(
                    ["taskkill", "/PID", str(pid), "/T", "/F"],
                    capture_output=True,
                    timeout=8,
                    creationflags=CREATE_NO_WINDOW,
                )
            except Exception as exc:
                log.warning("Could not stop stale go2rtc process: %s", exc)
        try:
            self.pid_path.unlink(missing_ok=True)
        except OSError:
            pass

    def start(self) -> None:
        if self.alive():
            return
        if not self.exe.is_file():
            raise Go2RTCError(f"The go2rtc engine is missing: {self.exe}")
        self._close_log()
        self.proc = None
        self._terminate_stale()

        tokens = self.read_tokens()
        self.api_port = free_tcp_port()
        self.rtsp_port = free_tcp_port()
        self.webrtc_port = free_webrtc_port()
        self._write_config(self.api_port, self.rtsp_port, self.webrtc_port, tokens)

        self.log_path.parent.mkdir(parents=True, exist_ok=True)
        self._log_handle = open(self.log_path, "ab", buffering=0)
        stamp = time.strftime("%Y-%m-%d %H:%M:%S")
        self._log_handle.write(f"\n--- MiCam engine start {stamp} ---\n".encode("utf-8"))
        try:
            self.proc = subprocess.Popen(
                [str(self.exe), "-config", str(self.config_path)],
                cwd=str(self.exe.parent),
                stdin=subprocess.DEVNULL,
                stdout=self._log_handle,
                stderr=subprocess.STDOUT,
                creationflags=CREATE_NO_WINDOW,
            )
        except OSError as exc:
            self._close_log()
            raise Go2RTCError(f"Could not start go2rtc: {exc}") from exc

        try:
            self.pid_path.write_text(str(self.proc.pid), encoding="utf-8")
        except OSError:
            pass
        if not self._atexit_registered:
            atexit.register(self.stop)
            self._atexit_registered = True
        log.info("go2rtc started pid=%s api=127.0.0.1:%s rtsp=127.0.0.1:%s webrtc=:%s",
                 self.proc.pid, self.api_port, self.rtsp_port, self.webrtc_port)
        self._wait_ready()

    def _wait_ready(self, timeout: float = 12.0) -> None:
        deadline = time.monotonic() + timeout
        last_error = ""
        while time.monotonic() < deadline:
            if self.proc is None:
                break
            code = self.proc.poll()
            if code is not None:
                raise Go2RTCError(f"go2rtc exited with code {code}. {tail_text(self.log_path, 1200).strip()}")
            try:
                status, body = self.api("GET", "/api", timeout=1.0)
            except Go2RTCError as exc:
                last_error = str(exc)
                time.sleep(0.15)
                continue
            if status == 200:
                try:
                    info = json.loads(body.decode("utf-8", "replace"))
                except ValueError:
                    info = {}
                if isinstance(info, dict):
                    self.version = info.get("version") or self.version
                return
            last_error = f"HTTP {status}"
            time.sleep(0.15)
        raise Go2RTCError(f"go2rtc did not become ready: {last_error or 'timeout'}")

    def stop(self) -> None:
        proc, self.proc = self.proc, None
        if proc is not None and proc.poll() is None:
            try:
                proc.terminate()
            except OSError:
                pass
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                try:
                    proc.kill()
                    proc.wait(timeout=3)
                except Exception:
                    pass
        self._close_log()
        try:
            self.pid_path.unlink(missing_ok=True)
        except OSError:
            pass
        self.api_port = None
        self.rtsp_port = None
        self.webrtc_port = None

    def restart(self) -> None:
        self.stop()
        self.start()

    # -- HTTP API ------------------------------------------------------

    def api(self, method: str, path: str, params=None, form=None, json_body=None, timeout: float = 15.0):
        if not self.alive() or self.api_port is None:
            raise Go2RTCError("go2rtc is not running.")
        url = f"http://127.0.0.1:{self.api_port}{path}"
        if params:
            url += "?" + urllib.parse.urlencode(params, doseq=True)
        data = None
        headers = {"Accept": "application/json"}
        if form is not None:
            data = urllib.parse.urlencode(form).encode("utf-8")
            headers["Content-Type"] = "application/x-www-form-urlencoded"
        elif json_body is not None:
            data = json.dumps(json_body).encode("utf-8")
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(url, data=data, method=method, headers=headers)
        try:
            with self._opener.open(request, timeout=timeout) as response:
                return response.status, response.read()
        except urllib.error.HTTPError as exc:
            try:
                body = exc.read()
            except Exception:
                body = b""
            return exc.code, body
        except (urllib.error.URLError, OSError, TimeoutError) as exc:
            raise Go2RTCError(f"go2rtc is not reachable: {exc}") from exc

    def account_ids(self) -> list[str]:
        status, body = self.api("GET", "/api/xiaomi", timeout=10)
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"go2rtc returned HTTP {status}")
        try:
            data = json.loads(body.decode("utf-8", "replace") or "[]")
        except ValueError:
            raise Go2RTCError("Unexpected response from go2rtc account list.") from None
        return [str(item) for item in data] if isinstance(data, list) else []

    def login(self, form: dict):
        status, body = self.api("POST", "/api/xiaomi", form=form, timeout=45)
        if status == 401:
            try:
                data = json.loads(body.decode("utf-8", "replace"))
            except ValueError:
                data = {}
            return status, data if isinstance(data, dict) else {}
        return status, clean_message(body)

    def devices(self, uid: str, region: str) -> list[dict]:
        status, body = self.api(
            "GET", "/api/xiaomi", params={"id": uid, "region": region}, timeout=45
        )
        if status == 404:
            return []
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"go2rtc returned HTTP {status}")
        try:
            data = json.loads(body.decode("utf-8", "replace"))
        except ValueError:
            raise Go2RTCError("Unexpected response from go2rtc device list.") from None
        sources = data.get("sources") if isinstance(data, dict) else None
        return [item for item in sources if isinstance(item, dict)] if isinstance(sources, list) else []

    def add_stream(self, name: str, source: str) -> None:
        status, body = self.api("PUT", "/api/streams", params={"name": name, "src": source}, timeout=15)
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"go2rtc rejected the stream (HTTP {status})")

    def delete_stream(self, name: str) -> None:
        status, body = self.api("DELETE", "/api/streams", params={"src": name}, timeout=15)
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"go2rtc could not remove the stream (HTTP {status})")

    def streams(self) -> dict:
        status, body = self.api("GET", "/api/streams", timeout=15)
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"go2rtc returned HTTP {status}")
        try:
            data = json.loads(body.decode("utf-8", "replace"))
        except ValueError:
            return {}
        return data if isinstance(data, dict) else {}

    def frame_jpeg(self, name: str, timeout: float = 30.0) -> bytes:
        status, body = self.api("GET", "/api/frame.jpeg", params={"src": name}, timeout=timeout)
        if status != 200:
            raise Go2RTCError(clean_message(body) or f"The camera returned HTTP {status}.")
        if len(body) < 100 or not body.startswith(b"\xff\xd8"):
            raise Go2RTCError("The camera did not return a JPEG image.")
        return body

    def log_tail(self, max_bytes: int = 48 * 1024) -> str:
        return tail_text(self.log_path, max_bytes)
