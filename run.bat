@echo off
setlocal
cd /d "%~dp0"

if not exist "dist\MiCam\MiCam.exe" (
  echo MiCam.exe was not found. Building it first...
  call build.bat
  if errorlevel 1 (
    pause
    exit /b 1
  )
)

start "" "dist\MiCam\MiCam.exe" %*
endlocal
