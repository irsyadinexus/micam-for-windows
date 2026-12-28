"""Application logic: accounts, camera catalog, streaming engine, snapshots."""

from __future__ import annotations

import ipaddress
import logging
import os
import re
import time
from datetime import datetime
from pathlib import Path

from . import __version__
from .catalog import Catalog, camera_source, normalize_channel, normalize_subtype
from .firewall import Firewall
from .go2rtc import Go2RTC, Go2RTCError, clean_message, parse_device_source, tail_text

log = logging.getLogger(__name__)

REGIONS = ("cn", "de", "i2", "in", "ru", "sg", "tw", "us")
_RE_DID = re.compile(r"^[A-Za-z0-9_.\-]{1,80}$")
_RE_UID = re.compile(r"^[A-Za-z0-9_.\-@]{1,80}$")
_RE_IPV4 = re.compile(r"^\d{1,3}(\.\d{1,3}){3}$")
_RE_CONTROL = re.compile(r"[\x00-\x1f\x7f]")
_RE_MAC = re.compile(r"mac:\s*([0-9A-Fa-f:]{11,17})")


class ServiceError(Exception):
    """A problem that should be shown to the user."""


def _clean_name(value) -> str:
    if not isinstance(value, str):
        raise ServiceError("Camera name is required.")
    name = _RE_CONTROL.sub("", value).strip()
    if not name:
        raise ServiceError("Camera name is required.")
    if len(name) > 60:
        raise ServiceError("Camera name is too long (maximum 60 characters).")
    return name


def _clean_did(value) -> str:
    if not isinstance(value, str) or not _RE_DID.match(value.strip()):
        raise ServiceError("The camera DID is missing or invalid.")
    return value.strip()


def _clean_model(value) -> str:
    if not isinstance(value, str) or not _RE_DID.match(value.strip()):
        raise ServiceError("The camera model is missing or invalid.")
    return value.strip()


def _clean_uid(value) -> str:
    if not isinstance(value, str) or not _RE_UID.match(value.strip()):
        raise ServiceError("The Mi account ID is missing or invalid.")
    return value.strip()


def _clean_ip(value) -> str:
    if not isinstance(value, str):
        raise ServiceError("The camera IP address is required.")
    try:
        return str(ipaddress.IPv4Address(value.strip()))
    except ValueError:
        raise ServiceError("The camera IP address is not a valid IPv4 address.") from None


def _clean_region(value) -> str:
    if not isinstance(value, str) or value.strip() not in REGIONS:
        raise ServiceError("Select a valid account region.")
    return value.strip()


def _public_camera(cam: dict) -> dict:
    return {
        "id": cam["id"],
        "stream": cam["stream"],
        "name": cam["name"],
        "did": cam["did"],
        "model": cam["model"],
        "ip": cam["ip"],
        "uid": cam["uid"],
        "region": cam["region"],
        "subtype": cam.get("subtype", ""),
        "channel": cam.get("channel", 0),
    }


class MiCamService:
    def __init__(self, data_dir: Path | None = None, snapshot_dir: Path | None = None, exe: Path | None = None):
        if data_dir is None:
            from . import paths

            data_dir = paths.data_dir()
        if snapshot_dir is None:
            from . import paths

            snapshot_dir = paths.snapshot_dir()
        if exe is None:
            from . import paths

            exe = paths.go2rtc_exe()
        self.data_dir = Path(data_dir)
        self.snapshot_dir = Path(snapshot_dir)
        self.data_dir.mkdir(parents=True, exist_ok=True)
        exe = Path(exe).resolve()
        self.log_dir = self.data_dir / "logs"
        self.log_dir.mkdir(parents=True, exist_ok=True)
        self.catalog = Catalog(self.data_dir / "catalog.json")
        self.go2rtc = Go2RTC(exe, self.data_dir / "go2rtc.yaml", self.log_dir / "go2rtc.log")
        self.firewall = Firewall(exe)
        self.pending_login: dict | None = None
        self._fw_cache: tuple[float, bool] | None = None

    # -- lifecycle -----------------------------------------------------

    def start(self) -> None:
        self.go2rtc.start()
        self._register_cameras()

    def stop(self) -> None:
        self.go2rtc.stop()

    def _register_cameras(self) -> None:
        for cam in self.catalog.cameras:
            try:
                self.go2rtc.add_stream(cam["stream"], camera_source(cam))
            except Go2RTCError as exc:
                log.error("Could not register camera %s (%s): %s", cam["id"], cam["name"], exc)

    def _require_engine(self) -> None:
        if not self.go2rtc.alive():
            raise ServiceError("The camera engine is not running. Restart MiCam.")

    # -- state ---------------------------------------------------------

    def firewall_status(self) -> dict:
        now = time.monotonic()
        if self._fw_cache is not None and now - self._fw_cache[0] < 5.0:
            present = self._fw_cache[1]
        else:
            present = self.firewall.is_present()
            self._fw_cache = (now, present)
        return {"rule": Firewall.RULE_NAME, "present": present, "program": str(self.firewall.exe)}

    def state(self) -> dict:
        running = self.go2rtc.alive()
        accounts = []
        if running:
            try:
                uids = self.go2rtc.account_ids()
            except Go2RTCError as exc:
                log.warning("Could not list accounts: %s", exc)
                uids = []
            for uid in uids:
                region = self.catalog.get_region(uid) or "cn"
                accounts.append(
                    {
                        "uid": uid,
                        "region": region,
                        "cameras": sum(1 for c in self.catalog.cameras if c["uid"] == uid),
                    }
                )
        return {
            "status": "ok",
            "version": __version__,
            "go2rtc": {"running": running, "version": self.go2rtc.version},
            "accounts": accounts,
            "cameras": [_public_camera(c) for c in self.catalog.cameras],
            "firewall": self.firewall_status(),
            "paths": {"data": str(self.data_dir), "snapshots": str(self.snapshot_dir)},
            "loginPending": self.pending_login is not None,
        }

    # -- account sign-in ----------------------------------------------

    def login(self, payload: dict) -> dict:
        if not isinstance(payload, dict):
            raise ServiceError("Invalid request.")
        self._require_engine()
        captcha = payload.get("captcha")
        verify = payload.get("verify")

        if captcha is not None or verify is not None:
            pending = self.pending_login
            if pending is None:
                raise ServiceError("The sign-in session expired. Start again.")
            region = pending["region"]
            before = pending["before"]
            value = str(captcha if captcha is not None else verify).strip()
            if not value:
                raise ServiceError("Enter the verification code." if verify is not None else "Enter the captcha text.")
            form = {"captcha": value} if captcha is not None else {"verify": value}
        else:
            username = payload.get("username")
            password = payload.get("password")
            if not isinstance(username, str) or not username.strip():
                raise ServiceError("Enter your Mi account name.")
            if not isinstance(password, str) or not password:
                raise ServiceError("Enter your Mi account password.")
            region = _clean_region(payload.get("region") or "cn")
            try:
                before = set(self.go2rtc.account_ids())
            except Go2RTCError as exc:
                raise ServiceError(str(exc)) from None
            self.pending_login = {"region": region, "before": before}
            form = {"username": username.strip(), "password": password}

        try:
            status, data = self.go2rtc.login(form)
        except Go2RTCError as exc:
            raise ServiceError(str(exc)) from None

        if status == 401 and isinstance(data, dict):
            captcha_image = data.get("captcha")
            if captcha_image:
                if isinstance(captcha_image, bytes):
                    import base64

                    captcha_image = base64.b64encode(captcha_image).decode("ascii")
                return {"status": "captcha", "captcha": "data:image/jpeg;base64," + str(captcha_image)}
            email = str(data.get("verify_email") or "")
            phone = str(data.get("verify_phone") or "")
            hint = email or phone
            if not hint:
                return {"status": "error", "error": "Xiaomi asked for extra verification. Try again."}
            self.pending_login = {"region": region, "before": before}
            return {"status": "verify", "hint": hint, "email": email, "phone": phone}

        if not (200 <= status < 300):
            message = clean_message(data) if isinstance(data, (str, bytes)) else ""
            return {"status": "error", "error": message or "Sign-in failed. Check the account name and password."}

        try:
            after = set(self.go2rtc.account_ids())
        except Go2RTCError:
            after = set()
        new_ids = sorted(after - before)
        if new_ids:
            uid = new_ids[0]
        elif len(after) == 1:
            uid = next(iter(after))
        else:
            uid = ""
        if uid:
            self.catalog.set_region(uid, region)
            self.catalog.save()
            log.info("Signed in Mi account %s (region %s)", uid, region)
        self.pending_login = None
        return {"status": "ok", "uid": uid, "region": region}

    def logout(self, payload: dict) -> dict:
        uid = _clean_uid(payload.get("uid"))
        tokens = self.go2rtc.read_tokens()
        was_running = self.go2rtc.alive()
        if uid in tokens:
            if was_running:
                self.go2rtc.stop()
            tokens.pop(uid, None)
            self.go2rtc.set_tokens(tokens)
            removed = self.catalog.drop_account(uid)
            self.catalog.save()
            if was_running:
                self.go2rtc.start()
                self._register_cameras()
            log.info("Removed account %s and %d camera(s)", uid, len(removed))
            return {"status": "ok", "removed": len(removed)}
        removed = self.catalog.drop_account(uid)
        self.catalog.save()
        return {"status": "ok", "removed": len(removed)}

    # -- device list ---------------------------------------------------

    def devices(self, payload: dict) -> dict:
        uid = _clean_uid(payload.get("uid"))
        self._require_engine()
        region = self.catalog.get_region(uid) or "cn"
        try:
            sources = self.go2rtc.devices(uid, region)
        except Go2RTCError as exc:
            raise ServiceError(str(exc)) from None
        added = {(c["uid"], c["did"]) for c in self.catalog.cameras}
        devices = []
        seen = set()
        for item in sources:
            raw_url = item.get("url")
            if not isinstance(raw_url, str):
                continue
            parsed = parse_device_source(raw_url)
            did = parsed["did"]
            model = parsed["model"]
            ip = parsed["ip"]
            if not did:
                continue
            key = (uid, did)
            if key in seen:
                continue
            seen.add(key)
            name = str(item.get("name") or f"{model} {did[-4:]}")
            info = str(item.get("info") or "")
            match = _RE_MAC.search(info)
            addable = bool(_RE_IPV4.match(ip) and _RE_DID.match(model) and _RE_DID.match(did))
            if addable:
                try:
                    ip = _clean_ip(ip)
                except ServiceError:
                    addable = False
            devices.append(
                {
                    "name": name,
                    "did": did,
                    "model": model,
                    "ip": ip,
                    "mac": match.group(1) if match else "",
                    "uid": uid,
                    "region": region,
                    "added": key in added,
                    "addable": addable,
                }
            )
        return {"status": "ok", "devices": devices}

    # -- camera management --------------------------------------------

    def add_camera(self, payload: dict) -> dict:
        if not isinstance(payload, dict):
            raise ServiceError("Invalid request.")
        uid = _clean_uid(payload.get("uid"))
        region = _clean_region(payload.get("region"))
        did = _clean_did(payload.get("did"))
        model = _clean_model(payload.get("model"))
        ip = _clean_ip(payload.get("ip"))
        name = _clean_name(payload.get("name") or model)
        try:
            subtype = normalize_subtype(payload.get("subtype"))
            channel = normalize_channel(payload.get("channel"))
        except ValueError as exc:
            raise ServiceError(str(exc)) from None

        existing = self.catalog.find_camera(uid, did)
        if existing:
            candidate = dict(existing)
            candidate.update(
                {"name": name, "model": model, "ip": ip, "region": region, "subtype": subtype, "channel": channel}
            )
        else:
            cid, stream = self.catalog.new_identity()
            candidate = {
                "id": cid,
                "stream": stream,
                "name": name,
                "did": did,
                "model": model,
                "ip": ip,
                "uid": uid,
                "region": region,
                "subtype": subtype,
                "channel": channel,
            }
            override = payload.get("source")
            if isinstance(override, str) and override.strip():
                candidate["source"] = override.strip()

        self._require_engine()
        try:
            self.go2rtc.add_stream(candidate["stream"], camera_source(candidate))
        except Go2RTCError as exc:
            raise ServiceError(str(exc)) from None
        saved = self.catalog.upsert(candidate)
        log.info("%s camera %s (%s)", "Updated" if existing else "Added", saved["id"], saved["name"])
        return {"status": "ok", "camera": _public_camera(saved), "created": existing is None}

    def update_camera(self, payload: dict) -> dict:
        if not isinstance(payload, dict):
            raise ServiceError("Invalid request.")
        cid = str(payload.get("id") or "").strip()
        cam = self.catalog.camera(cid)
        if cam is None:
            raise ServiceError("Camera not found.")
        candidate = dict(cam)
        if "name" in payload:
            candidate["name"] = _clean_name(payload.get("name"))
        if "subtype" in payload:
            try:
                candidate["subtype"] = normalize_subtype(payload.get("subtype"))
            except ValueError as exc:
                raise ServiceError(str(exc)) from None
        if "channel" in payload:
            try:
                candidate["channel"] = normalize_channel(payload.get("channel"))
            except ValueError as exc:
                raise ServiceError(str(exc)) from None
        self._require_engine()
        try:
            self.go2rtc.add_stream(candidate["stream"], camera_source(candidate))
        except Go2RTCError as exc:
            raise ServiceError(str(exc)) from None
        saved = self.catalog.upsert(candidate)
        log.info("Updated camera %s (%s)", saved["id"], saved["name"])
        return {"status": "ok", "camera": _public_camera(saved)}

    def remove_camera(self, payload: dict) -> dict:
        cid = str(payload.get("id") or "").strip()
        cam = self.catalog.camera(cid)
        if cam is None:
            raise ServiceError("Camera not found.")
        if self.go2rtc.alive():
            try:
                self.go2rtc.delete_stream(cam["stream"])
            except Go2RTCError as exc:
                log.warning("Could not remove stream %s: %s", cam["stream"], exc)
        self.catalog.remove(cid)
        log.info("Removed camera %s (%s)", cid, cam["name"])
        return {"status": "ok", "id": cid}

    # -- snapshots and tools ------------------------------------------

    def snapshot(self, payload: dict) -> dict:
        cid = str(payload.get("id") or "").strip()
        cam = self.catalog.camera(cid)
        if cam is None:
            raise ServiceError("Camera not found.")
        self._require_engine()
        try:
            jpeg = self.go2rtc.frame_jpeg(cam["stream"])
        except Go2RTCError as exc:
            raise ServiceError(f"Snapshot failed: {exc}") from None
        folder = self.snapshot_dir
        try:
            folder.mkdir(parents=True, exist_ok=True)
        except OSError as exc:
            raise ServiceError(f"Could not create the snapshot folder: {exc}") from None
        safe = re.sub(r"[^A-Za-z0-9._-]+", "_", cam["name"]).strip("._-") or cam["id"]
        stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
        target = folder / f"{safe}_{stamp}.jpg"
        counter = 1
        while target.exists():
            target = folder / f"{safe}_{stamp}_{counter}.jpg"
            counter += 1
        try:
            tmp = target.with_suffix(".jpg.tmp")
            tmp.write_bytes(jpeg)
            os.replace(tmp, target)
        except OSError as exc:
            raise ServiceError(f"Could not save the snapshot: {exc}") from None
        return {"status": "ok", "path": str(target)}

    def allow_firewall(self) -> dict:
        ok, message = self.firewall.allow()
        self._fw_cache = None
        if not ok:
            raise ServiceError(message)
        return {"status": "ok", "message": message, "present": self.firewall.is_present()}

    def logs(self, tail: int = 250) -> dict:
        tail = max(20, min(int(tail or 250), 2000))
        app_lines = tail_text(self.log_dir / "app.log", 96 * 1024).splitlines()[-80:]
        engine_lines = tail_text(self.go2rtc.log_path, 96 * 1024).splitlines()[-tail:]
        parts = []
        if app_lines:
            parts.append("# MiCam application log\n" + "\n".join(app_lines))
        parts.append(
            "# go2rtc engine log" + ("" if engine_lines else " (empty)") + "\n" + "\n".join(engine_lines)
        )
        return {"status": "ok", "logs": "\n\n".join(parts)}

    def open_folder(self, payload: dict) -> dict:
        target = str(payload.get("target") or "")
        mapping = {"data": self.data_dir, "snapshots": self.snapshot_dir, "logs": self.log_dir}
        if target not in mapping:
            raise ServiceError("Unknown folder.")
        path = mapping[target]
        path.mkdir(parents=True, exist_ok=True)
        if os.name != "nt":
            raise ServiceError("Opening folders is only supported on Windows.")
        try:
            os.startfile(str(path))  # type: ignore[attr-defined]
        except OSError as exc:
            raise ServiceError(f"Could not open the folder: {exc}") from None
        return {"status": "ok", "path": str(path)}
