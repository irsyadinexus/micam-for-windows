import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from micam.catalog import Catalog, camera_source, normalize_channel, normalize_subtype
from micam.go2rtc import parse_device_source, tail_text


def test_camera_source_default():
    cam = {"uid": "123456", "region": "cn", "ip": "192.168.1.50", "did": "987654321", "model": "isa.camera.hlc7"}
    assert camera_source(cam) == "xiaomi://123456:cn@192.168.1.50?did=987654321&model=isa.camera.hlc7"


def test_camera_source_options_are_url_encoded():
    cam = {
        "uid": "123",
        "region": "de",
        "ip": "10.0.0.9",
        "did": "abc-123",
        "model": "xiaomi.camera.c01a01",
        "subtype": "hd",
        "channel": 2,
    }
    src = camera_source(cam)
    assert src.startswith("xiaomi://123:de@10.0.0.9?")
    assert "did=abc-123" in src
    assert "model=xiaomi.camera.c01a01" in src
    assert "subtype=hd" in src
    assert "channel=2" in src


def test_camera_source_override_wins():
    cam = {"source": "rtsp://127.0.0.1:8554/demo", "uid": "1", "region": "cn", "ip": "127.0.0.1"}
    assert camera_source(cam) == "rtsp://127.0.0.1:8554/demo"


@pytest.mark.parametrize("raw", ["", None, "auto", "sd", "HD", "0", "5"])
def test_normalize_subtype_accepts(raw):
    assert normalize_subtype(raw) in {"", "auto", "sd", "hd", "0", "1", "2", "3", "4", "5"}


@pytest.mark.parametrize("raw", ["best", "6", "-1", "ultra"])
def test_normalize_subtype_rejects(raw):
    with pytest.raises(ValueError):
        normalize_subtype(raw)


def test_normalize_channel():
    assert normalize_channel(None) == 0
    assert normalize_channel("") == 0
    assert normalize_channel("2") == 2
    with pytest.raises(ValueError):
        normalize_channel(3)


def test_parse_device_source():
    parsed = parse_device_source("xiaomi://123456:cn@192.168.1.123?did=987654321&model=isa.camera.hlc7")
    assert parsed["uid"] == "123456"
    assert parsed["region"] == "cn"
    assert parsed["ip"] == "192.168.1.123"
    assert parsed["did"] == "987654321"
    assert parsed["model"] == "isa.camera.hlc7"


def test_parse_device_source_without_ip():
    parsed = parse_device_source("xiaomi://123456:cn@?did=987654321&model=mxiang.camera.mwc11")
    assert parsed["ip"] == ""
    assert parsed["did"] == "987654321"


def test_catalog_round_trip(tmp_path):
    path = tmp_path / "catalog.json"
    cat = Catalog(path)
    assert cat.cameras == []
    cid, stream = cat.new_identity()
    cam = {
        "id": cid,
        "stream": stream,
        "name": "Front door",
        "did": "123",
        "model": "chuangmi.camera.039a04",
        "ip": "192.168.1.20",
        "uid": "42",
        "region": "de",
        "subtype": "sd",
        "channel": 0,
    }
    cat.upsert(cam)
    cat.set_region("42", "de")
    cat.save()

    again = Catalog(path)
    assert again.cameras == [cam]
    assert again.get_region("42") == "de"
    assert again.find_camera("42", "123") == cam
    assert again.camera(cid) == cam


def test_catalog_updates_existing_and_removes(tmp_path):
    path = tmp_path / "catalog.json"
    cat = Catalog(path)
    cid, stream = cat.new_identity()
    cam = {
        "id": cid,
        "stream": stream,
        "name": "One",
        "did": "d",
        "model": "m",
        "ip": "192.168.0.2",
        "uid": "u",
        "region": "cn",
        "subtype": "",
        "channel": 0,
    }
    cat.upsert(cam)
    cat.upsert({**cam, "name": "Renamed"})
    assert len(cat.cameras) == 1
    assert cat.cameras[0]["name"] == "Renamed"
    assert cat.remove(cid)["name"] == "Renamed"
    assert cat.cameras == []


def test_catalog_recovers_from_corrupt_file(tmp_path):
    path = tmp_path / "catalog.json"
    path.write_text("{not json", encoding="utf-8")
    cat = Catalog(path)
    assert cat.cameras == []
    assert (tmp_path / "catalog.corrupt.json").exists()


def test_tail_text_returns_end(tmp_path):
    path = tmp_path / "log.txt"
    path.write_text("\n".join(f"line {i}" for i in range(100)), encoding="utf-8")
    text = tail_text(path, 60)
    assert text.endswith("line 99")
    assert "line 0" not in text
