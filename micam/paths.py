"""Filesystem locations used by MiCam."""

from __future__ import annotations

import os
import sys
from pathlib import Path


def project_root() -> Path:
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent.parent


def data_dir() -> Path:
    override = os.environ.get("MICAM_DATA_DIR")
    if override:
        path = Path(override)
    else:
        base = os.environ.get("LOCALAPPDATA")
        if not base:
            base = str(Path.home() / "AppData" / "Local")
        path = Path(base) / "MiCam"
    path.mkdir(parents=True, exist_ok=True)
    return path


def snapshot_dir() -> Path:
    override = os.environ.get("MICAM_SNAPSHOT_DIR")
    if override:
        return Path(override)
    base = os.environ.get("USERPROFILE") or str(Path.home())
    return Path(base) / "Pictures" / "MiCam"


def log_dir() -> Path:
    path = data_dir() / "logs"
    path.mkdir(parents=True, exist_ok=True)
    return path


def go2rtc_exe() -> Path:
    return project_root() / "bin" / "go2rtc.exe"


def web_dir() -> Path:
    return project_root() / "web"


def config_path() -> Path:
    return data_dir() / "go2rtc.yaml"


def catalog_path() -> Path:
    return data_dir() / "catalog.json"
