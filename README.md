# MiCam for Windows

A portable desktop app for Windows 10/11 that shows live video from Xiaomi Home (Mi Home) CCTV cameras.

It is a native Windows counterpart to the Xiaomi Home Android app (`com.xiaomi.smarthome`) for the camera-viewing part: sign in with a Mi account, list the cameras paired in Mi Home, pick cameras on your local network, and watch them in a live grid.

MiCam is a standalone C++ executable. Keep it in one folder with `go2rtc.exe`. It needs no installer, no Python, and no runtime dependencies.

![MiCam live view](docs/screenshot-live.png)

## Features

- **Mi account sign-in** with captcha and email/SMS verification code, plus a server region selector (same region as Mi Home).
- **Camera list from your account.** MiCam loads cameras from the Mi Home device list and lets you add the ones that are on the same local network as the PC.
- **Live view grid** with automatic, 1, 2, or 3 column layouts.
- **WebRTC video** with automatic MSE fallback, through a bundled [go2rtc](https://github.com/AlexxIT/go2rtc) engine.
- **Focus mode** for one camera (double-click a tile or click it in the sidebar), fullscreen with `F11`, and `Esc` to step back.
- **Snapshots** saved to `snapshots` in the MiCam folder, **mute/unmute**, and per-camera settings: name, video quality, and lens channel for dual-lens models.
- **Account and camera removal** that also clears stored session tokens and streams.
- **Windows Firewall helper** that adds a rule for the camera engine with a UAC prompt.
- **Logs viewer** for troubleshooting.
- **Local only.** The UI and API listen on `127.0.0.1` on a random port. Camera video flows over your LAN; the cloud is used only for sign-in, the device list, and session keys.

## Requirements

- Windows 10 or Windows 11, x64.
- Microsoft Edge for the app window. It is preinstalled on Windows 10 and 11. Without Edge, MiCam opens the default browser.
- No Python and no runtime libraries are needed to run MiCam. The executable is statically linked and uses only Windows system DLLs.

## Quick start

The `dist\MiCam` folder is the portable app:

```text
dist\MiCam\
  MiCam.exe
  go2rtc.exe
  LICENSE-go2rtc.txt
```

1. Copy the `dist\MiCam` folder anywhere you like, for example to a USB drive.
2. Double-click `MiCam.exe`.
3. Click **Sign in**, enter your Mi account, password, and server region, then complete the captcha or verification code if Xiaomi asks for one.
4. Click **Add camera**, then **Add** next to the cameras that are on the same network as this PC.
5. If the sidebar shows **Firewall · Action needed**, click it and approve the administrator prompt. Some cameras cannot send video without this rule.

Command-line options:

| Option | Effect |
| --- | --- |
| `--browser` | Open the UI in the default browser instead of an Edge app window. |
| `--headless` | Run only the local server and print its URL. Type `quit` on standard input or press Ctrl+C to stop it. |
| `--port N` | Use a fixed local UI port (default: automatic). |
| `--data-dir DIR` | Store settings, logs, and engine config in `DIR`. |
| `--snapshot-dir DIR` | Store snapshots in `DIR`. |
| `--version` | Print the version and exit. |
| `--help` | Print the options and exit. |

## How it works

```mermaid
flowchart LR
  UI["MiCam UI<br/>Edge app window / browser"] -->|"HTTP + WebSocket on 127.0.0.1"| SRV["MiCam.exe C++ server<br/>(state, catalog, snapshots)"]
  SRV -->|"local API"| ENG["go2rtc engine<br/>(go2rtc.exe in the same folder)"]
  ENG -->|"cloud API: sign-in, device list, keys"| XIAOMI["Xiaomi cloud"]
  ENG <-->|"LAN stream: CS2 / TUTK / RTP"| CAM["Xiaomi camera"]
```

- `MiCam.exe` owns the camera catalog, sign-in flow, snapshots, firewall rule, and the embedded web UI. It starts `go2rtc.exe` from the same folder on loopback ports and registers one stream per camera.
- The browser UI (`web/`) is plain HTML, CSS, and JavaScript and is embedded in the executable. `web/video-rtc.js` is the MIT-licensed player from go2rtc. The WebSocket at `/g2r/ws` is relayed to the engine, so the engine keeps its origin checks.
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

By default MiCam stores its data in the same folder as the executable, so the folder stays portable:

| What | Where |
| --- | --- |
| Settings, catalog, engine config, logs | `data` beside `MiCam.exe` (`go2rtc.yaml`, `catalog.json`, `logs\app.log`, `logs\go2rtc.log`). If the folder is read-only, `%LOCALAPPDATA%\MiCam` instead. |
| Snapshots | `snapshots` beside `MiCam.exe`. If the folder is read-only, `%USERPROFILE%\Pictures\MiCam`. |
| Edge app window profile | `data\edge-app` |
| Overrides | Environment variables `MICAM_DATA_DIR` and `MICAM_SNAPSHOT_DIR`, or the `--data-dir` and `--snapshot-dir` options. |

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
- **App does not open:** run `MiCam.exe --help` in a terminal, or check `logs\app.log` in the data folder.
- **The engine is missing:** `MiCam.exe` prints a message or shows a dialog when `go2rtc.exe` is not in the same folder. Some antivirus programs quarantine `go2rtc.exe`. Restore it from quarantine, or download the [go2rtc v1.11.0 win64 build](https://github.com/AlexxIT/go2rtc/releases/tag/v1.11.0) and put `go2rtc.exe` beside `MiCam.exe`.
- **MiCam is already running:** each data folder allows one instance. Use `--data-dir` to run a second instance with another folder.

## Build from source

MiCam is written in C++20 and uses only the Windows SDK and Winsock. The build script uses LLVM-MinGW (clang++ and llvm-windres):

```bat
winget install MartinStorsjo.LLVM-MinGW.UCRT
build.bat
```

`build.bat` finds `clang++` and `llvm-windres` on `PATH`, or in the default WinGet package folder. It compiles `src\*.cpp` with static linking, embeds `web\*` and the manifest as resources, and writes `dist\MiCam\MiCam.exe`. The resulting `MiCam.exe` imports only Windows system DLLs.

The source layout:

| Path | Contents |
| --- | --- |
| `src\main.cpp` | Entry point, command-line options, data folders, single-instance lock, shutdown. |
| `src\server.cpp` | Loopback HTTP server, embedded static files, API routes, WebSocket tunnel. |
| `src\service.cpp` | Camera catalog, sign-in flow, snapshots, firewall, folder actions. |
| `src\go2rtc.cpp` | Engine process control (job object), config file, API client, log tail. |
| `src\catalog.cpp` | Camera model and catalog persistence. |
| `src\net.cpp`, `src\common.cpp`, `src\json.hpp` | HTTP client, JSON, paths, logging, crypto helpers. |
| `src\desktop.cpp` | Edge app window and default browser launcher. |
| `web\` | HTML, CSS, and JavaScript UI, embedded in the executable. |
| `res\` | Resource script, application manifest, version info. |
| `tests\` | Black-box tests that drive `dist\MiCam\MiCam.exe`. |

## Development

The test suite drives the built `dist\MiCam\MiCam.exe` as a black box. It needs Python 3.10+ with `pytest` and `pyyaml`:

```bat
build.bat
py -3 -m venv .venv
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest
```

The tests start the real executable in `--headless` mode with a temporary data folder, then check the CLI, the HTTP API, origin and header checks, the embedded UI and security headers, snapshot capture, the WebSocket media tunnel, camera CRUD through the engine config, sign-in validation, logout with an engine restart, logs, and startup with a corrupt catalog. Tests that need `ffmpeg` or `node` are skipped when those tools are not on `PATH`.

## Third-party components

| Component | License | Location |
| --- | --- | --- |
| [go2rtc](https://github.com/AlexxIT/go2rtc) v1.11.0 engine | MIT | `dist\MiCam\go2rtc.exe`, `dist\MiCam\LICENSE-go2rtc.txt` |
| `video-rtc.js` from go2rtc | MIT | `web\video-rtc.js` |
