@echo off
setlocal
cd /d "%~dp0"

if not exist ".venv\Scripts\pythonw.exe" (
  echo Setting up MiCam for the first time...
  where py >nul 2>nul
  if not errorlevel 1 (
    py -3 -m venv .venv
  ) else (
    python -m venv .venv
  )
  if not exist ".venv\Scripts\python.exe" (
    echo.
    echo Python 3.10 or newer was not found.
    echo Install it from https://www.python.org/downloads/windows/ and enable "Add python.exe to PATH".
    pause
    exit /b 1
  )
  ".venv\Scripts\python.exe" -m pip install --upgrade pip
  ".venv\Scripts\python.exe" -m pip install -r requirements.txt
  if errorlevel 1 (
    echo.
    echo Could not install the Python packages. Check your internet connection and try again.
    pause
    exit /b 1
  )
)

start "" ".venv\Scripts\pythonw.exe" -m micam %*
endlocal
