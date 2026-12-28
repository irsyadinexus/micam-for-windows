"""Entry point: python -m micam."""

from __future__ import annotations

import argparse
import ctypes
import logging
import logging.handlers
import os
import sys
import threading
import time
from pathlib import Path

from . import APP_NAME, __version__


def _message_box(text: str, error: bool = False) -> None:
    if os.name == "nt":
        try:
            flags = 0x10 if error else 0x40  # MB_ICONERROR / MB_ICONINFORMATION
            ctypes.windll.user32.MessageBoxW(None, text, APP_NAME, flags)
            return
        except Exception:
            pass
    print(text, file=sys.stderr if error else sys.stdout)


def _setup_logging(data_dir: Path) -> None:
    log_dir = data_dir / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    root = logging.getLogger()
    root.setLevel(logging.INFO)
    formatter = logging.Formatter("%(asctime)s %(levelname)s %(name)s: %(message)s")
    handler = logging.handlers.RotatingFileHandler(
        log_dir / "app.log", maxBytes=512 * 1024, backupCount=2, encoding="utf-8"
    )
    handler.setFormatter(formatter)
    root.addHandler(handler)
    if sys.stderr is not None and getattr(sys.stderr, "isatty", lambda: False)():
        stream = logging.StreamHandler()
        stream.setFormatter(formatter)
        root.addHandler(stream)


def _acquire_lock(data_dir: Path):
    """Return a file handle when this instance owns the data folder, False if busy."""
    if os.name != "nt":
        return None
    import msvcrt

    lock_path = data_dir / "app.lock"
    try:
        handle = open(lock_path, "r+b")
    except FileNotFoundError:
        handle = open(lock_path, "w+b")
    except OSError:
        return None
    try:
        handle.seek(0)
        msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        handle.close()
        return False
    handle.seek(0)
    handle.truncate()
    handle.write(str(os.getpid()).encode("ascii"))
    handle.flush()
    return handle


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="micam", description="MiCam for Windows - Xiaomi Home CCTV viewer")
    parser.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    parser.add_argument(
        "--browser",
        action="store_true",
        help="Use an Edge app window or your default browser instead of the built-in WebView2 window",
    )
    parser.add_argument("--headless", action="store_true", help="Run only the local server (no window)")
    parser.add_argument("--port", type=int, default=0, help="Local UI port (default: automatic)")
    parser.add_argument("--data-dir", default=None, help="Folder for settings, logs and engine config")
    return parser


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    if args.data_dir:
        os.environ["MICAM_DATA_DIR"] = str(Path(args.data_dir).resolve())

    from . import paths
    from .desktop import run_browser, run_desktop
    from .server import create_server
    from .service import MiCamService

    data_dir = paths.data_dir()
    _setup_logging(data_dir)
    log = logging.getLogger("micam")
    lock = _acquire_lock(data_dir)
    if lock is False:
        _message_box("MiCam for Windows is already running.\n\nLook for its window on the taskbar.")
        return 2

    service = None
    httpd = None
    try:
        service = MiCamService()
        try:
            service.start()
        except Exception as exc:
            log.exception("Camera engine failed to start")
            _message_box(f"MiCam could not start its camera engine.\n\n{exc}", error=True)
            return 1

        try:
            httpd = create_server(service, paths.web_dir(), port=args.port)
        except OSError as exc:
            log.exception("Could not bind the local interface server")
            _message_box(f"MiCam could not open its local interface.\n\n{exc}", error=True)
            return 1

        port = httpd.server_address[1]
        url = f"http://127.0.0.1:{port}/"
        threading.Thread(target=httpd.serve_forever, name="micam-http", daemon=True).start()
        log.info("MiCam %s started; UI at %s", __version__, url)

        if args.headless:
            print(f"MiCam is running at {url}. Press Ctrl+C to quit.", flush=True)
            try:
                while True:
                    time.sleep(1)
            except KeyboardInterrupt:
                pass
        elif args.browser:
            run_browser(url, data_dir)
        else:
            run_desktop(url, data_dir)
        return 0
    finally:
        if httpd is not None:
            try:
                httpd.shutdown()
                httpd.server_close()
            except Exception:
                pass
        if service is not None:
            try:
                service.stop()
            except Exception:
                log.exception("Error while stopping the camera engine")
        if lock not in (None, False):
            try:
                lock.close()
            except Exception:
                pass


if __name__ == "__main__":
    sys.exit(main())
