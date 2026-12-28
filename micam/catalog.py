"""Persistent catalog of accounts and cameras shown by MiCam."""

from __future__ import annotations

import json
import os
import secrets
from pathlib import Path
from urllib.parse import quote, urlencode

SUBTYPE_VALUES = {"", "auto", "sd", "hd", "0", "1", "2", "3", "4", "5"}


def normalize_subtype(value) -> str:
    if value is None:
        return ""
    text = str(value).strip().lower()
    if text not in SUBTYPE_VALUES:
        raise ValueError("Unsupported quality setting.")
    return text


def normalize_channel(value) -> int:
    if value in (None, "", 0, "0"):
        return 0
    try:
        channel = int(value)
    except (TypeError, ValueError):
        raise ValueError("Unsupported camera channel.") from None
    if channel not in (1, 2):
        raise ValueError("Unsupported camera channel.")
    return channel


def camera_source(cam: dict) -> str:
    """Build the go2rtc source URL for a catalog camera."""
    override = cam.get("source")
    if override:
        return str(override)
    uid = quote(str(cam["uid"]), safe="")
    region = quote(str(cam["region"]), safe="")
    params = {"did": cam["did"], "model": cam["model"]}
    if cam.get("subtype"):
        params["subtype"] = str(cam["subtype"])
    if cam.get("channel"):
        params["channel"] = str(cam["channel"])
    return f"xiaomi://{uid}:{region}@{cam['ip']}?{urlencode(params)}"


def _atomic_write(path: Path, text: str) -> None:
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)


class Catalog:
    def __init__(self, path: Path):
        self.path = Path(path)
        self.data = {"version": 1, "account_regions": {}, "cameras": []}
        self._load()

    def _load(self) -> None:
        try:
            raw = self.path.read_text(encoding="utf-8")
        except FileNotFoundError:
            return
        except OSError:
            return
        try:
            data = json.loads(raw)
        except (ValueError, TypeError):
            # Keep the damaged file for inspection.
            try:
                os.replace(self.path, self.path.with_suffix(".corrupt.json"))
            except OSError:
                pass
            return
        if not isinstance(data, dict):
            return
        cameras = data.get("cameras")
        regions = data.get("account_regions")
        self.data = {
            "version": 1,
            "account_regions": {str(k): str(v) for k, v in regions.items()} if isinstance(regions, dict) else {},
            "cameras": [self._clean_camera(c) for c in cameras if isinstance(c, dict)] if isinstance(cameras, list) else [],
        }
        self.data["cameras"] = [c for c in self.data["cameras"] if c]

    @staticmethod
    def _clean_camera(cam: dict) -> dict | None:
        required = ("id", "stream", "name", "did", "model", "ip", "uid", "region")
        if any(not isinstance(cam.get(k), str) or not cam.get(k) for k in required):
            return None
        try:
            subtype = normalize_subtype(cam.get("subtype"))
            channel = normalize_channel(cam.get("channel"))
        except ValueError:
            subtype, channel = "", 0
        clean = {
            "id": cam["id"],
            "stream": cam["stream"],
            "name": cam["name"],
            "did": cam["did"],
            "model": cam["model"],
            "ip": cam["ip"],
            "uid": cam["uid"],
            "region": cam["region"],
            "subtype": subtype,
            "channel": channel,
        }
        if isinstance(cam.get("source"), str) and cam["source"]:
            clean["source"] = cam["source"]
        return clean

    def save(self) -> None:
        _atomic_write(self.path, json.dumps(self.data, indent=2, ensure_ascii=False) + "\n")

    @property
    def cameras(self) -> list[dict]:
        return self.data["cameras"]

    def get_region(self, uid: str) -> str | None:
        return self.data["account_regions"].get(str(uid))

    def set_region(self, uid: str, region: str) -> None:
        self.data["account_regions"][str(uid)] = region

    def drop_account(self, uid: str) -> list[dict]:
        uid = str(uid)
        self.data["account_regions"].pop(uid, None)
        removed = [c for c in self.cameras if c["uid"] == uid]
        self.data["cameras"] = [c for c in self.cameras if c["uid"] != uid]
        return removed

    def camera(self, cid: str) -> dict | None:
        for cam in self.cameras:
            if cam["id"] == cid:
                return cam
        return None

    def find_camera(self, uid: str, did: str) -> dict | None:
        for cam in self.cameras:
            if cam["uid"] == uid and cam["did"] == did:
                return cam
        return None

    def new_identity(self) -> tuple[str, str]:
        existing = {c["id"] for c in self.cameras}
        while True:
            cid = secrets.token_hex(4)
            if cid not in existing:
                return cid, f"micam_{cid}"

    def upsert(self, cam: dict) -> dict:
        for i, existing in enumerate(self.cameras):
            if existing["id"] == cam["id"]:
                self.cameras[i] = cam
                self.save()
                return cam
        self.cameras.append(cam)
        self.save()
        return cam

    def remove(self, cid: str) -> dict | None:
        cam = self.camera(cid)
        if cam is None:
            return None
        self.data["cameras"] = [c for c in self.cameras if c["id"] != cid]
        self.save()
        return cam
