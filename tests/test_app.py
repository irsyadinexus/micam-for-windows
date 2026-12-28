"""Black-box tests: drive dist/MiCam/MiCam.exe as a user would."""
import json
import os
import shutil
import socket
import subprocess
import time
import urllib.error
import urllib.request
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "dist" / "MiCam" / "MiCam.exe"
ENGINE = ROOT / "dist" / "MiCam" / "go2rtc.exe"
FFMPEG = shutil.which("ffmpeg")
NODE = shutil.which("node")
DEMO_SOURCE = "ffmpeg:virtual?video=testsrc2&size=640x360&rate=15#video=h264"
DEMO_CAMERA = {
    "id": "demo0001",
    "stream": "micam_demo0001",
    "name": "Demo camera",
    "did": "demo.1",
    "model": "demo.camera",
    "ip": "127.0.0.1",
    "uid": "1",
    "region": "cn",
    "subtype": "",
    "channel": 0,
    "source": DEMO_SOURCE,
}

_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def http(url, payload=None, headers=None, method=None, timeout=40):
    data = None
    hdrs = dict(headers or {})
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        hdrs.setdefault("Content-Type", "application/json")
    req = urllib.request.Request(url, data=data, headers=hdrs, method=method or ("POST" if payload is not None else "GET"))
    try:
        with _OPENER.open(req, timeout=timeout) as resp:
            return resp.status, resp.read(), dict(resp.headers)
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read(), dict(exc.headers)


def api(base, path, payload=None, headers=None, method=None, auth=True, raw=None):
    hdrs = dict(headers or {})
    data = None
    if raw is not None:
        data = raw
        hdrs.setdefault("Content-Type", "application/json")
        if auth:
            hdrs.setdefault("X-MiCam", "1")
    elif payload is not None:
        data = json.dumps(payload).encode("utf-8")
        hdrs.setdefault("Content-Type", "application/json")
        if auth:
            hdrs.setdefault("X-MiCam", "1")
    req = urllib.request.Request(base + path, data=data, headers=hdrs, method=method or ("POST" if data is not None else "GET"))
    try:
        with _OPENER.open(req, timeout=40) as resp:
            status, body = resp.status, resp.read()
    except urllib.error.HTTPError as exc:
        status, body = exc.code, exc.read()
    try:
        parsed = json.loads(body.decode("utf-8"))
    except ValueError:
        parsed = None
    return status, parsed, body


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def engine_config(data):
    path = Path(data) / "go2rtc.yaml"
    if not path.exists():
        return {}
    return yaml.safe_load(path.read_text(encoding="utf-8")) or {}


def configured_source(data, stream):
    value = (engine_config(data).get("streams") or {}).get(stream)
    if isinstance(value, list):
        value = value[0] if value else None
    return value


def engine_streams(data):
    return list((engine_config(data).get("streams") or {}).keys())


class App:
    def __init__(self, exe, data, shots, port):
        self.exe = exe
        self.data = data
        self.shots = shots
        self.port = port
        self.base = f"http://127.0.0.1:{port}"
        self.proc = None
        self._log = None

    def start(self, wait=True):
        self._log = open(Path(self.data).parent / "app-output.txt", "w", encoding="utf-8")
        self.proc = subprocess.Popen(
            [str(self.exe), "--headless", "--port", str(self.port), "--data-dir", str(self.data), "--snapshot-dir", str(self.shots)],
            stdin=subprocess.PIPE,
            stdout=self._log,
            stderr=subprocess.STDOUT,
            text=True,
        )
        if wait:
            deadline = time.time() + 20
            while time.time() < deadline:
                if self.proc.poll() is not None:
                    raise RuntimeError("MiCam exited early:\n" + self.output())
                try:
                    status, _, _ = http(self.base + "/api/app/health", timeout=2)
                    if status == 200:
                        return self
                except OSError:
                    pass
                time.sleep(0.15)
            raise RuntimeError("MiCam did not become ready:\n" + self.output())
        return self

    def output(self):
        self._log.flush()
        return (Path(self.data).parent / "app-output.txt").read_text(encoding="utf-8", errors="replace")

    def stop(self):
        try:
            if self.proc is not None and self.proc.poll() is None:
                self.proc.stdin.write("quit\n")
                self.proc.stdin.flush()
                try:
                    self.proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    # The engine is in a job object, so killing MiCam also stops go2rtc.
                    self.proc.kill()
                    self.proc.wait(timeout=5)
        finally:
            if self.proc is not None and self.proc.poll() is None:
                self.proc.kill()
            if self._log is not None:
                self._log.close()


@pytest.fixture()
def live_app(tmp_path):
    data = tmp_path / "data"
    data.mkdir(parents=True)
    (data / "catalog.json").write_text(json.dumps({"cameras": [DEMO_CAMERA], "account_regions": {}}), encoding="utf-8")
    app = App(EXE, data, tmp_path / "shots", free_port()).start()
    try:
        yield app
    finally:
        app.stop()


def test_cli_version_help_and_bad_arguments():
    result = subprocess.run([str(EXE), "--version"], capture_output=True, text=True, timeout=15)
    assert result.returncode == 0 and result.stdout.strip() == "1.0.0"
    result = subprocess.run([str(EXE), "--help"], capture_output=True, text=True, timeout=15)
    assert result.returncode == 0 and "--headless" in result.stdout and "--port" in result.stdout
    result = subprocess.run([str(EXE), "--not-an-option"], capture_output=True, text=True, timeout=15)
    assert result.returncode == 2
    result = subprocess.run([str(EXE), "--port", "abc"], capture_output=True, text=True, timeout=15)
    assert result.returncode == 2


def test_missing_engine_next_to_exe_fails_with_message(tmp_path):
    alone = tmp_path / "alone"
    alone.mkdir()
    shutil.copy2(EXE, alone / "MiCam.exe")
    result = subprocess.run(
        [str(alone / "MiCam.exe"), "--headless", "--data-dir", str(tmp_path / "d"), "--snapshot-dir", str(tmp_path / "s")],
        capture_output=True,
        text=True,
        timeout=20,
    )
    assert result.returncode == 1
    assert "go2rtc.exe" in result.stdout + result.stderr


def test_portable_defaults_use_folders_next_to_exe(tmp_path):
    portable = tmp_path / "MiCam"
    portable.mkdir()
    shutil.copy2(EXE, portable / "MiCam.exe")
    shutil.copy2(ENGINE, portable / "go2rtc.exe")
    port = free_port()
    proc = subprocess.Popen(
        [str(portable / "MiCam.exe"), "--headless", "--port", str(port)],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    base = f"http://127.0.0.1:{port}"
    try:
        deadline = time.time() + 20
        state = None
        while time.time() < deadline:
            if proc.poll() is not None:
                raise RuntimeError("portable MiCam exited early: " + proc.stdout.read())
            try:
                status, state, _ = api(base, "/api/app/state")
                if status == 200:
                    break
            except OSError:
                pass
            time.sleep(0.15)
        assert state is not None, "portable MiCam did not become ready"
        assert state["paths"]["data"] == str(portable / "data")
        assert state["paths"]["snapshots"] == str(portable / "snapshots")
        assert (portable / "data" / "go2rtc.yaml").is_file()
    finally:
        if proc.poll() is None:
            proc.stdin.write("quit\n")
            proc.stdin.flush()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)


def test_corrupt_catalog_is_backed_up_and_app_starts(tmp_path):
    data = tmp_path / "data"
    data.mkdir()
    (data / "catalog.json").write_text("{not valid json", encoding="utf-8")
    app = App(EXE, data, tmp_path / "shots", free_port()).start()
    try:
        status, state, _ = api(app.base, "/api/app/state")
        assert status == 200 and state["cameras"] == []
        assert (data / "catalog.corrupt.json").is_file()
    finally:
        app.stop()


def test_ui_static_files_and_security_headers(live_app):
    status, body, headers = http(live_app.base + "/")
    assert status == 200
    assert b"MiCam" in body
    assert "Content-Security-Policy" in headers
    assert "script-src 'self'" in headers["Content-Security-Policy"]
    status, body, _ = http(live_app.base + "/app.js")
    assert status == 200 and b"CameraTileElement" in body
    assert b"Indonesia" in body and b"'sg'" in body
    status, body, _ = http(live_app.base + "/style.css")
    assert status == 200
    status, body, _ = http(live_app.base + "/video-rtc.js")
    assert status == 200
    status, body, _ = http(live_app.base + "/../micam/server.py")
    assert status == 404
    status, body, _ = http(live_app.base + "/api/app/health")
    assert status == 200 and json.loads(body)["status"] == "ok"


def test_state_requires_no_auth_but_blocks_foreign_origin(live_app):
    port = live_app.port
    status, data, _ = api(live_app.base, "/api/app/state")
    assert status == 200
    assert data["status"] == "ok"
    assert data["go2rtc"]["running"] is True
    assert data["go2rtc"]["version"] == "1.11.0"
    assert len(data["cameras"]) == 1
    assert data["cameras"][0]["name"] == "Demo camera"
    assert "source" not in data["cameras"][0]
    assert data["firewall"]["present"] in (True, False)
    assert data["paths"]["data"] == str(live_app.data)
    assert data["paths"]["snapshots"] == str(live_app.shots)
    status, data, _ = api(live_app.base, "/api/app/state", headers={"Origin": "http://evil.example"})
    assert status == 403
    status, data, _ = api(live_app.base, "/api/app/state", headers={"Origin": f"http://127.0.0.1:{port}"})
    assert status == 200
    status, data, _ = api(live_app.base, "/api/app/state", headers={"Origin": f"http://localhost:{port}"})
    assert status == 200


def test_post_requires_custom_header_and_origin(live_app):
    cam_id = DEMO_CAMERA["id"]
    status, data, _ = api(live_app.base, "/api/app/snapshot", {"id": cam_id}, auth=False)
    assert status == 403
    status, data, _ = api(live_app.base, "/api/app/snapshot", {"id": cam_id}, headers={"X-MiCam": "1", "Origin": "http://evil.example"})
    assert status == 403
    status, data, _ = api(
        live_app.base,
        "/api/app/cameras/update",
        {"id": "nope"},
        headers={"X-MiCam": "1", "Origin": f"http://127.0.0.1:{live_app.port}"},
    )
    assert status == 400
    assert data["error"]


def test_invalid_json_methods_and_limits(live_app):
    status, data, _ = api(live_app.base, "/api/app/login", raw=b"not json")
    assert status == 400 and data["error"] == "Invalid JSON body."
    status, data, _ = api(live_app.base, "/api/app/login", raw=b"[1, 2]")
    assert status == 400 and data["error"] == "Invalid request."
    status, data, _ = api(live_app.base, "/api/app/login")
    assert status == 404 and data["error"] == "Not found."
    status, data, _ = api(live_app.base, "/api/app/login", payload={"username": "u"}, method="PUT")
    assert status == 405 and data["error"] == "Method not allowed."
    status, data, _ = api(live_app.base, "/api/app/snapshot", raw=b"{" + b" " * 70000 + b"}")
    assert status == 413 and data["error"] == "Request is too large."
    status, data, _ = api(live_app.base, "/api/app/open", {"target": "../etc"})
    assert status == 400 and data["error"] == "Unknown folder."


@pytest.mark.skipif(FFMPEG is None, reason="ffmpeg is not installed")
def test_snapshot_from_live_stream(live_app):
    cam_id = DEMO_CAMERA["id"]
    deadline = time.time() + 25
    last = None
    while time.time() < deadline:
        status, data, _ = api(live_app.base, "/api/app/snapshot", {"id": cam_id})
        last = (status, data)
        if status == 200:
            break
        time.sleep(0.7)
    assert last and last[0] == 200, f"snapshot never succeeded: {last}"
    path = Path(last[1]["path"])
    assert path.is_file() and path.parent == live_app.shots
    raw = path.read_bytes()
    assert raw.startswith(b"\xff\xd8") and len(raw) > 2000
    status, data, _ = api(live_app.base, "/api/app/snapshot", {"id": cam_id})
    assert status == 200
    assert Path(data["path"]) != path


@pytest.mark.skipif(FFMPEG is None or NODE is None, reason="ffmpeg and node are required")
def test_websocket_tunnel_delivers_media(live_app, tmp_path):
    stream = DEMO_CAMERA["stream"]
    ws_url = live_app.base.replace("http://", "ws://") + f"/g2r/ws?src={stream}"
    script = tmp_path / "ws_probe.mjs"
    script.write_text(
        """
const url = process.argv[2];
const ws = new WebSocket(url);
ws.binaryType = 'arraybuffer';
let text = null;
const timer = setTimeout(() => { console.error('timeout'); process.exit(2); }, 25000);
ws.onopen = () => ws.send(JSON.stringify({type: 'mse', value: 'avc1.640029'}));
ws.onmessage = (event) => {
  if (typeof event.data === 'string') {
    const msg = JSON.parse(event.data);
    if (msg.type === 'mse') { text = msg.value; console.log('MSE ' + msg.value); }
    else if (msg.type === 'error') { console.error('ERROR ' + msg.value); process.exit(3); }
  } else if (event.data && event.data.byteLength > 100) {
    console.log('BINARY ' + event.data.byteLength);
    clearTimeout(timer);
    ws.close();
    process.exit(text ? 0 : 4);
  }
};
ws.onerror = () => { console.error('ws error'); process.exit(5); };
""",
        encoding="utf-8",
    )
    result = subprocess.run([NODE, str(script), ws_url], capture_output=True, timeout=40)
    assert result.returncode == 0, result.stderr.decode("utf-8", "replace") + result.stdout.decode("utf-8", "replace")
    out = result.stdout.decode("utf-8", "replace")
    assert "MSE video/mp4" in out
    assert "BINARY" in out


def test_tunnel_rejects_bad_requests(live_app):
    status, _, _ = http(live_app.base + "/g2r/ws?src=whatever")
    assert status == 400
    status, _, _ = http(live_app.base + "/g2r/ws?src=x", headers={"Origin": "http://evil.example"})
    assert status == 403
    status, _, _ = http(live_app.base + "/g2r/ws?src=x", headers={"Origin": f"http://127.0.0.1:{live_app.port}"})
    assert status == 400  # websocket upgrade header is missing
    upgrade = {"Origin": f"http://127.0.0.1:{live_app.port}", "Upgrade": "websocket", "Connection": "Upgrade", "Sec-WebSocket-Key": "dGhlIHNhbXBsZSBub25jZQ=="}
    status, _, _ = http(live_app.base + "/g2r/ws", headers=upgrade)
    assert status == 400  # no stream name in the query


def test_camera_validation_and_crud(live_app):
    status, data, _ = api(live_app.base, "/api/app/cameras", {"name": "Bad", "did": "d", "model": "m", "ip": "999.1.1.1", "uid": "u", "region": "cn"})
    assert status == 400 and "IP" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/cameras", {"name": "Bad", "did": "d", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "zz"})
    assert status == 400
    status, data, _ = api(live_app.base, "/api/app/cameras", {"name": "Bad", "did": "../x", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "cn"})
    assert status == 400
    status, data, _ = api(live_app.base, "/api/app/cameras", {"name": "Bad", "did": "d", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "cn", "subtype": "best"})
    assert status == 400
    assert engine_config(live_app.data).get("xiaomi", {}) == {}

    status, data, _ = api(
        live_app.base,
        "/api/app/cameras",
        {"name": "Kitchen", "did": "camera.2", "model": "chuangmi.camera.039a04", "ip": "192.168.77.10", "uid": "55", "region": "de", "subtype": "sd", "channel": 2},
    )
    assert status == 200, data
    cam = data["camera"]
    assert data["created"] is True
    assert cam["stream"].startswith("micam_")
    assert cam["stream"] in engine_streams(live_app.data)
    source = configured_source(live_app.data, cam["stream"])
    assert source == "xiaomi://55:de@192.168.77.10?did=camera.2&model=chuangmi.camera.039a04&subtype=sd&channel=2"

    status, data, _ = api(live_app.base, "/api/app/cameras/update", {"id": cam["id"], "name": "Kitchen cam", "subtype": "hd", "channel": 0})
    assert status == 200
    assert data["camera"]["name"] == "Kitchen cam"
    assert data["camera"]["subtype"] == "hd"
    source = configured_source(live_app.data, cam["stream"])
    assert "subtype=hd" in source
    assert "channel=" not in source

    status, data, _ = api(live_app.base, "/api/app/cameras/remove", {"id": cam["id"]})
    assert status == 200
    assert cam["stream"] not in engine_streams(live_app.data)
    assert configured_source(live_app.data, cam["stream"]) is None
    catalog = json.loads((live_app.data / "catalog.json").read_text(encoding="utf-8"))
    assert all(c["id"] != cam["id"] for c in catalog["cameras"])


def test_login_validation_and_unknown_session(live_app):
    status, data, _ = api(live_app.base, "/api/app/login", {"username": "", "password": "x", "region": "us"})
    assert status == 400 and "account name" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/login", {"username": "u", "password": "", "region": "us"})
    assert status == 400 and "password" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/login", {"username": "u", "password": "p", "region": "zz"})
    assert status == 400 and "region" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/login", {"captcha": "abcd"})
    assert status == 400 and "expired" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/login", {"verify": "123456"})
    assert status == 400 and "expired" in data["error"]
    status, data, _ = api(live_app.base, "/api/app/devices", {"uid": "../bad"})
    assert status == 400


def test_logout_removes_token_and_restarts_engine(live_app):
    config_path = live_app.data / "go2rtc.yaml"
    text = config_path.read_text(encoding="utf-8").replace("\r\n", "\n")
    config_path.write_text(text + "\nxiaomi:\n  '777': 'V1:fake-token'\n", encoding="utf-8")
    assert "777" in (engine_config(live_app.data).get("xiaomi") or {})

    status, data, _ = api(live_app.base, "/api/app/logout", {"uid": "777"})
    assert status == 200, data
    assert "777" not in (engine_config(live_app.data).get("xiaomi") or {})
    # The engine restarted with the camera registered again.
    status, state, _ = api(live_app.base, "/api/app/state")
    assert status == 200 and state["go2rtc"]["running"] is True
    assert DEMO_CAMERA["stream"] in engine_streams(live_app.data)
    assert any(c["id"] == DEMO_CAMERA["id"] for c in state["cameras"])


def test_logs_endpoint_contains_engine_output(live_app):
    status, data, _ = api(live_app.base, "/api/app/logs?tail=80")
    assert status == 200
    assert "go2rtc engine log" in data["logs"]
    assert "INF go2rtc" in data["logs"]


def test_firewall_status_is_boolean(live_app):
    status, data, _ = api(live_app.base, "/api/app/state")
    assert status == 200
    assert isinstance(data["firewall"]["present"], bool)
    assert data["firewall"]["rule"] == "MiCam Viewer (go2rtc)"
    assert data["firewall"]["program"].endswith("go2rtc.exe")
