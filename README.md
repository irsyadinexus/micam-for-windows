# MiCam for Windows

A desktop app for Windows 10/11 that shows live video from Xiaomi Home (Mi Home) CCTV cameras.

It is a native Windows counterpart to the Xiaomi Home Android app (`com.xiaomi.smarthome`) for the camera-viewing part: sign in with a Mi account, list the cameras paired in Mi Home, pick cameras on your local network, and watch them in a live grid.

![MiCam live view](docs/screenshot-live.png)

## Features

- **Mi account sign-in** with captcha and email/SMS verification code, plus a server region selector (same region as Mi Home).
- **Camera list from your account.** MiCam loads cameras from the Mi Home device list and lets you add the ones that are on the same local network as the PC.
- **Live view grid** with automatic, 1, 2, or 3 column layouts.
- **WebRTC video** with automatic MSE fallback, through a bundled [go2rtc](https://github.com/AlexxIT/go2rtc) engine.
- **Focus mode** for one camera (double-click a tile or click it in the sidebar), fullscreen with `F11`, and `Esc` to step back.
- **Snapshots** saved to `Pictures\MiCam`, **mute/unmute**, and per-camera settings: name, video quality, and lens channel for dual-lens models.
- **Account and camera removal** that also clears stored session tokens and streams.
- **Windows Firewall helper** that adds a rule for the camera engine with a UAC prompt.
- **Logs viewer** for troubleshooting.
- **Local only.** The UI and API listen on `127.0.0.1` on a random port. Camera video flows over your LAN; the cloud is used only for sign-in, the device list, and session keys.

## Requirements

- Windows 10 or Windows 11, x64.
- Python 3.10 or newer (tested with Python 3.12).
- Microsoft Edge WebView2 Runtime. It is preinstalled on Windows 11; on Windows 10 install the Evergreen runtime from Microsoft.
- `ffmpeg` on `PATH` only for the test suite's synthetic video source. Real Xiaomi cameras use the protocols built into the bundled engine.

## Quick start

1. Clone the repository and open the folder.
2. Double-click `run.bat`. On the first run it creates `.venv` and installs the two Python packages.
3. Click **Sign in**, enter your Mi account, password, and server region, then complete the captcha or verification code if Xiaomi asks for one.
4. Click **Add camera**, then **Add** next to the cameras that are on the same network as this PC.
5. If the sidebar shows **Firewall · Action needed**, click it and approve the administrator prompt. Some cameras cannot send video without this rule.

Manual start (PowerShell or cmd in the repository folder):

```bat
py -3.12 -m venv .venv
.venv\Scripts\python.exe -m pip install -r requirements.txt
.venv\Scripts\python.exe -m micam
```

Command-line options:

| Option | Effect |
| --- | --- |
| `--browser` | Open the UI in an Edge app window or the default browser instead of the WebView2 window. |
| `--headless` | Run only the local server and print its URL. |
| `--port N` | Use a fixed local UI port (default: automatic). |
| `--data-dir DIR` | Store settings, logs, and engine config in `DIR` instead of `%LOCALAPPDATA%\MiCam`. |

## How it works

```mermaid
flowchart LR
  UI["MiCam UI<br/>WebView2 / Edge"] -->|"HTTP + WebSocket on 127.0.0.1"| SRV["MiCam Python server<br/>(state, catalog, snapshots)"]
  SRV -->|"local API"| ENG["go2rtc engine<br/>(bundled bin/go2rtc.exe)"]
  ENG -->|"cloud API: sign-in, device list, keys"| XIAOMI["Xiaomi cloud"]
  ENG <-->|"LAN stream: CS2 / TUTK / RTP"| CAM["Xiaomi camera"]
```

- The Python server (`micam/`) owns the camera catalog, sign-in flow, snapshots, and firewall rule. It starts the bundled go2rtc engine on loopback ports and registers one stream per camera.
- The browser UI (`web/`) is plain HTML, CSS, and JavaScript. `web/video-rtc.js` is the MIT-licensed player from go2rtc. The WebSocket at `/g2r/ws` is relayed to the engine, so the engine keeps its origin checks.
- The engine uses go2rtc's Xiaomi cloud client and protocols: CS2, TUTK, and Xiaomi's local RTP variants. See [go2rtc Xiaomi devices](https://github.com/AlexxIT/go2rtc/blob/master/internal/xiaomi/DEVICES.md) for the full model list.

## Supported cameras

MiCam supports the cameras that go2rtc's Xiaomi client supports. Common families:

| Family | Example models | Notes |
| --- | --- | --- |
| Xiaomi Smart Camera C-series | C200, C300 (`xiaomi.camera.c01a01`), C400 (`chuangmi.camera.039a04`), C500, C700 | CS2 protocol |
| Mi 360 Home Security Camera | 2K (`chuangmi.camera.029a02`), 2K Pro (`chuangmi.camera.021a04`) | CS2, HEVC |
| Xiaomi Smart Camera PTZ | 2K (`chuangmi.camera.ip029a`), 2 PTZ (`chuangmi.camera.039c01`), 3 PTZ (`chuangmi.camera.069a01`) | CS2, some use TCP |
| Mi Camera 2K / 1080p | `isa.camera.hlc7`, `isa.camera.hlc6` | CS2 + UDP, HEVC |
| Xiaomi Outdoor Camera | AW200, AW300, CW300, CW400 (`isa.camera.hlc8`), CW500 | HEVC, Opus |
| Smart Doorbell / cateye | Xiaomi Smart Doorbell 1S (`loock.cateye.v06`), Doorbell 2 (`madv.cateye.miowlv2`) | CS2 |
| Legacy cameras | `chuangmi.camera.ipc009`, `ipc019` | TUTK / older firmware, limited support |

See **Add camera** in the app for the models reported by your account. Some cameras need a quality setting other than Automatic (`hd`, `sd`, or a numeric level); use **Camera settings** on the tile.

## Data and privacy

| What | Where |
| --- | --- |
| Settings, catalog, engine config, logs | `%LOCALAPPDATA%\MiCam` (engine config: `go2rtc.yaml`, app log: `logs\app.log`, engine log: `logs\go2rtc.log`) |
| Snapshots | `%USERPROFILE%\Pictures\MiCam` |
| WebView2 profile | `%LOCALAPPDATA%\MiCam\webview` |

- `go2rtc.yaml` stores your Mi account session tokens so you stay signed in. Keep this folder private. **Remove Mi account** in the sidebar deletes the token and the cameras that belong to that account.
- The local UI port is random and serves only loopback clients. POST endpoints require the `X-MiCam` header and a matching `Origin` header. Camera stream sources are never sent to the browser.
- MiCam is not affiliated with Xiaomi. It uses Xiaomi's cloud endpoints the same way go2rtc does; account features may change without notice.

## Limitations

- No remote viewing: cameras must be on the same local network as the PC.
- No pan/tilt/zoom controls, two-way audio, SD-card playback, event history, or motion notifications.
- No local recording or NVR. Snapshots are single JPEG frames.
- Battery cameras that connect through a hub are not supported yet (they need a sub-device ID that the UI does not ask for).
- HEVC (H.265) cameras need a PC and browser that can decode HEVC. Most Xiaomi cameras send HEVC; if the tile stays black, try a quality setting and make sure the Microsoft HEVC Video Extensions are installed.
- Camera behavior follows go2rtc v1.11.0. Real-camera compatibility is not guaranteed for every firmware version.

## Troubleshooting

- Open **Logs** in the sidebar. The modal shows both the MiCam log and the go2rtc engine log.
- **Empty camera list:** pick the same server region as Mi Home. Sign out and sign in again to change it.
- **Camera added but no video:** confirm that the camera IP shown in **Add camera** is on the same LAN, click **Firewall** to allow the engine, and try another quality setting in **Camera settings**.
- **Sign-in fails:** Xiaomi may ask for a captcha or a verification code. Use **Start over** in the sign-in dialog if the code expires.
- **App does not open:** start it from a terminal with `.venv\Scripts\python.exe -m micam` to see the error, or check `%LOCALAPPDATA%\MiCam\logs\app.log`.
- **The engine is missing:** some antivirus programs quarantine `bin\go2rtc.exe`. Restore it from quarantine, or download the [go2rtc v1.11.0 win64 build](https://github.com/AlexxIT/go2rtc/releases/tag/v1.11.0) and put `go2rtc.exe` in `bin\`.

## Development

```bat
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest
```

The test suite starts the real go2rtc engine with a temporary data folder and a virtual `ffmpeg` test source, then checks the HTTP API, origin and header checks, snapshot capture, WebSocket media tunnel, camera CRUD, sign-in steps with a mocked engine response, and account logout with an engine restart. Tests that need `ffmpeg` or `node` are skipped when those tools are not on `PATH`.

## Third-party components

| Component | License | Location |
| --- | --- | --- |
| [go2rtc](https://github.com/AlexxIT/go2rtc) v1.11.0 engine | MIT | `bin/go2rtc.exe`, `bin/LICENSE-go2rtc.txt` |
| `video-rtc.js` from go2rtc | MIT | `web/video-rtc.js` |
| [pywebview](https://pywebview.flowrl.com/) | BSD-3-Clause | Python package |
| [PyYAML](https://pyyaml.org/) | MIT | Python package |
