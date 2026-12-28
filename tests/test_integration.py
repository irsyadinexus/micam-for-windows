import json
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from micam.server import create_server
from micam.service import MiCamService

EXE = ROOT / "bin" / "go2rtc.exe"
FFMPEG = shutil.which("ffmpeg")
NODE = shutil.which("node")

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


def api(base, path, payload=None, headers=None, method=None, auth=True):
    hdrs = dict(headers or {})
    if payload is not None:
        if auth:
            hdrs.setdefault("X-MiCam", "1")
    status, body, _ = http(base + path, payload=payload, headers=hdrs, method=method)
    try:
        data = json.loads(body.decode("utf-8"))
    except ValueError:
        data = None
    return status, data, body


def configured_source(live_app, stream):
    import yaml

    path = Path(live_app["tmp"]) / "data" / "go2rtc.yaml"
    config = yaml.safe_load(path.read_text(encoding="utf-8")) or {}
    value = (config.get("streams") or {}).get(stream)
    if isinstance(value, list):
        value = value[0] if value else None
    return value


@pytest.fixture()
def live_app(tmp_path):
    service = MiCamService(data_dir=tmp_path / "data", snapshot_dir=tmp_path / "shots", exe=EXE)
    service.start()
    httpd = None
    try:
        demo_source = "ffmpeg:virtual?video=testsrc2&size=640x360&rate=15#video=h264"
        added = service.add_camera(
            {
                "name": "Demo camera",
                "did": "demo.1",
                "model": "demo.camera",
                "ip": "127.0.0.1",
                "uid": "1",
                "region": "cn",
                "source": demo_source,
            }
        )
        cam = added["camera"]
        httpd = create_server(service, ROOT / "web", port=0)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        base = f"http://127.0.0.1:{httpd.server_address[1]}"
        yield {"service": service, "cam": cam, "httpd": httpd, "base": base, "tmp": tmp_path}
    finally:
        if httpd is not None:
            try:
                httpd.shutdown()
                httpd.server_close()
            except Exception:
                pass
        service.stop()


def test_ui_static_files_and_security_headers(live_app):
    base = live_app["base"]
    status, body, headers = http(base + "/")
    assert status == 200
    assert b"MiCam" in body
    assert "Content-Security-Policy" in headers
    assert "script-src 'self'" in headers["Content-Security-Policy"]
    status, body, _ = http(base + "/app.js")
    assert status == 200 and b"CameraTileElement" in body
    status, body, _ = http(base + "/video-rtc.js")
    assert status == 200
    status, body, _ = http(base + "/../micam/server.py")
    assert status == 404
    status, body, _ = http(base + "/api/app/health")
    assert status == 200


def test_state_requires_no_auth_but_blocks_foreign_origin(live_app):
    base = live_app["base"]
    status, data, _ = api(base, "/api/app/state")
    assert status == 200
    assert data["status"] == "ok"
    assert data["go2rtc"]["running"] is True
    assert len(data["cameras"]) == 1
    assert data["cameras"][0]["name"] == "Demo camera"
    assert "source" not in data["cameras"][0]
    assert data["firewall"]["present"] in (True, False)
    status, data, _ = api(base, "/api/app/state", headers={"Origin": "http://evil.example"})
    assert status == 403


def test_post_requires_custom_header_and_origin(live_app):
    base = live_app["base"]
    status, data, _ = api(base, "/api/app/snapshot", {"id": live_app["cam"]["id"]}, auth=False)
    assert status == 403
    status, data, _ = api(base, "/api/app/snapshot", {"id": live_app["cam"]["id"]}, headers={"X-MiCam": "1", "Origin": "http://evil.example"})
    assert status == 403
    port = live_app["httpd"].server_address[1]
    status, data, _ = api(
        base,
        "/api/app/cameras/update",
        {"id": "nope"},
        headers={"X-MiCam": "1", "Origin": f"http://127.0.0.1:{port}"},
    )
    assert status == 400
    assert data["error"]


@pytest.mark.skipif(FFMPEG is None, reason="ffmpeg is not installed")
def test_snapshot_from_live_stream(live_app):
    base = live_app["base"]
    cid = live_app["cam"]["id"]
    deadline = time.time() + 25
    last = None
    while time.time() < deadline:
        status, data, _ = api(base, "/api/app/snapshot", {"id": cid})
        last = (status, data)
        if status == 200:
            break
        time.sleep(0.7)
    assert last and last[0] == 200, f"snapshot never succeeded: {last}"
    path = Path(last[1]["path"])
    assert path.is_file()
    raw = path.read_bytes()
    assert raw.startswith(b"\xff\xd8") and len(raw) > 2000
    # verify a second snapshot gets a distinct file
    status, data, _ = api(base, "/api/app/snapshot", {"id": cid})
    assert status == 200
    assert Path(data["path"]) != path


@pytest.mark.skipif(FFMPEG is None or NODE is None, reason="ffmpeg and node are required")
def test_websocket_tunnel_delivers_media(live_app, tmp_path):
    base = live_app["base"]
    stream = live_app["cam"]["stream"]
    ws_url = base.replace("http://", "ws://") + f"/g2r/ws?src={stream}"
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
    base = live_app["base"]
    status, _, _ = http(base + "/g2r/ws?src=whatever")
    assert status == 400
    port = live_app["httpd"].server_address[1]
    status, _, _ = http(base + f"/g2r/ws?src=x", headers={"Origin": "http://evil.example"})
    assert status == 403
    status, _, _ = http(base + "/g2r/ws?src=x", headers={"Origin": f"http://127.0.0.1:{port}"})
    assert status == 400  # websocket upgrade header is missing


def test_camera_validation_and_crud(live_app):
    base = live_app["base"]
    status, data, _ = api(
        base,
        "/api/app/cameras",
        {"name": "Bad", "did": "d", "model": "m", "ip": "999.1.1.1", "uid": "u", "region": "cn"},
    )
    assert status == 400 and "IP" in data["error"]
    status, data, _ = api(
        base,
        "/api/app/cameras",
        {"name": "Bad", "did": "d", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "zz"},
    )
    assert status == 400
    status, data, _ = api(
        base,
        "/api/app/cameras",
        {"name": "Bad", "did": "../x", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "cn"},
    )
    assert status == 400
    status, data, _ = api(
        base,
        "/api/app/cameras",
        {"name": "Bad", "did": "d", "model": "m", "ip": "192.168.1.5", "uid": "u", "region": "cn", "subtype": "best"},
    )
    assert status == 400

    service = live_app["service"]
    before = service.go2rtc.read_tokens()
    assert isinstance(before, dict)

    status, data, _ = api(
        base,
        "/api/app/cameras",
        {
            "name": "Kitchen",
            "did": "camera.2",
            "model": "chuangmi.camera.039a04",
            "ip": "192.168.77.10",
            "uid": "55",
            "region": "de",
            "subtype": "sd",
            "channel": 2,
        },
    )
    assert status == 200, data
    cam = data["camera"]
    assert data["created"] is True
    assert cam["stream"].startswith("micam_")
    assert cam["stream"] in service.go2rtc.streams()
    source = configured_source(live_app, cam["stream"])
    assert source == "xiaomi://55:de@192.168.77.10?did=camera.2&model=chuangmi.camera.039a04&subtype=sd&channel=2"

    status, data, _ = api(base, "/api/app/cameras/update", {"id": cam["id"], "name": "Kitchen cam", "subtype": "hd", "channel": 0})
    assert status == 200
    assert data["camera"]["name"] == "Kitchen cam"
    assert data["camera"]["subtype"] == "hd"
    source = configured_source(live_app, cam["stream"])
    assert "subtype=hd" in source
    assert "channel=" not in source

    status, data, _ = api(base, "/api/app/cameras/remove", {"id": cam["id"]})
    assert status == 200
    assert cam["stream"] not in service.go2rtc.streams()
    assert configured_source(live_app, cam["stream"]) is None
    assert all(c["id"] != cam["id"] for c in service.catalog.cameras)


def test_login_flow_steps_with_mock_engine(live_app, monkeypatch):
    service = live_app["service"]
    calls = []

    def fake_login(form):
        calls.append(dict(form))
        if "username" in form:
            return 401, {"captcha": "AAAA"}
        if "captcha" in form:
            assert form["captcha"] == "abcd"
            return 401, {"verify_email": "u***@example.com", "verify_phone": ""}
        if "verify" in form:
            assert form["verify"] == "123456"
            return 200, ""
        raise AssertionError(form)

    accounts = iter([[], ["88001122"]])
    monkeypatch.setattr(service.go2rtc, "login", fake_login)
    monkeypatch.setattr(service.go2rtc, "account_ids", lambda: next(accounts))

    base = live_app["base"]
    status, data, _ = api(base, "/api/app/login", {"username": "user@example.com", "password": "secret", "region": "us"})
    assert status == 200 and data["status"] == "captcha"
    assert data["captcha"] == "data:image/jpeg;base64,AAAA"
    assert calls[0] == {"username": "user@example.com", "password": "secret"}

    status, data, _ = api(base, "/api/app/login", {"captcha": "abcd"})
    assert status == 200 and data["status"] == "verify"
    assert data["hint"] == "u***@example.com"

    status, data, _ = api(base, "/api/app/login", {"verify": "123456"})
    assert status == 200 and data["status"] == "ok"
    assert data["uid"] == "88001122"
    assert service.catalog.get_region("88001122") == "us"

    # validation
    status, data, _ = api(base, "/api/app/login", {"username": "", "password": "x", "region": "us"})
    assert status == 400


def test_login_error_mapping(live_app, monkeypatch):
    service = live_app["service"]
    monkeypatch.setattr(service.go2rtc, "login", lambda form: (500, "xiaomi: wrong password"))
    monkeypatch.setattr(service.go2rtc, "account_ids", lambda: [])
    status, data, _ = api(live_app["base"], "/api/app/login", {"username": "u", "password": "p", "region": "cn"})
    assert status == 200 and data["status"] == "error"
    assert "wrong password" in data["error"]


def test_logout_restarts_engine_and_preserves_other_cameras(live_app):
    service = live_app["service"]
    cam = live_app["cam"]
    service.go2rtc.set_tokens({**service.go2rtc.read_tokens(), "777": "V1:fake-token"})
    assert "777" in service.go2rtc.read_tokens()

    status, data, _ = api(live_app["base"], "/api/app/logout", {"uid": "777"})
    assert status == 200, data
    assert "777" not in service.go2rtc.read_tokens()
    assert service.go2rtc.alive()
    # engine restarted and the other camera was registered again
    assert cam["stream"] in service.go2rtc.streams()
    status, state, _ = api(live_app["base"], "/api/app/state")
    assert status == 200
    assert any(c["id"] == cam["id"] for c in state["cameras"])


def test_devices_requires_valid_uid_and_engine(live_app):
    base = live_app["base"]
    status, data, _ = api(base, "/api/app/devices", {"uid": "../bad"})
    assert status == 400


def test_logs_endpoint_contains_engine_output(live_app):
    status, data, _ = api(live_app["base"], "/api/app/logs?tail=80")
    assert status == 200
    assert "go2rtc engine log" in data["logs"]


def test_firewall_status_is_boolean(live_app):
    status, data, _ = api(live_app["base"], "/api/app/state")
    assert status == 200
    assert isinstance(data["firewall"]["present"], bool)
    assert data["firewall"]["rule"] == "MiCam Viewer (go2rtc)"
