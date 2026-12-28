"""Desktop window: WebView2 through pywebview, with Edge / browser fallback."""

from __future__ import annotations

import logging
import os
import subprocess
import time
import webbrowser
from pathlib import Path

log = logging.getLogger(__name__)


def _find_edge() -> Path | None:
    roots = [
        os.environ.get("ProgramFiles(x86)"),
        os.environ.get("ProgramFiles"),
        os.environ.get("LOCALAPPDATA"),
    ]
    for root in roots:
        if not root:
            continue
        candidate = Path(root) / "Microsoft" / "Edge" / "Application" / "msedge.exe"
        if candidate.is_file():
            return candidate
    return None


def run_browser(url: str, data_dir: Path) -> str:
    edge = _find_edge()
    if edge is not None:
        profile = Path(data_dir) / "edge-app"
        try:
            proc = subprocess.Popen(
                [
                    str(edge),
                    f"--app={url}",
                    f"--user-data-dir={profile}",
                    "--no-first-run",
                    "--no-default-browser-check",
                    "--window-size=1340,860",
                ],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except OSError as exc:
            log.warning("Could not start the Edge app window: %s", exc)
        else:
            log.info("Opened MiCam in an Edge app window")
            proc.wait()
            return "edge-app"
    webbrowser.open(url)
    print(f"MiCam is running at {url}\nPress Ctrl+C to quit.", flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        return "browser"


def run_desktop(url: str, data_dir: Path) -> str:
    try:
        import webview
    except Exception as exc:
        log.warning("pywebview is not available: %s", exc)
        return run_browser(url, data_dir)
    try:
        webview.create_window(
            "MiCam for Windows",
            url,
            width=1340,
            height=860,
            min_size=(1020, 660),
            background_color="#0b0f14",
            text_select=True,
            confirm_close=False,
        )
        storage = Path(data_dir) / "webview"
        webview.start(gui="edgechromium", private_mode=False, storage_path=str(storage))
        return "webview"
    except Exception as exc:
        log.exception("WebView2 failed to start: %s", exc)
        return run_browser(url, data_dir)
