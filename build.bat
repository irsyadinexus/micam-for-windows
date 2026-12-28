@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "CXX="
set "WINDRES="
where clang++ >nul 2>nul && set "CXX=clang++"
where llvm-windres >nul 2>nul && set "WINDRES=llvm-windres"
if not defined CXX (
  for /d %%D in ("%LOCALAPPDATA%\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW.UCRT_*") do (
    for /d %%E in ("%%~fD\llvm-mingw-*") do (
      if exist "%%~fE\bin\clang++.exe" (
        set "CXX=%%~fE\bin\clang++.exe"
        set "WINDRES=%%~fE\bin\llvm-windres.exe"
      )
    )
  )
)
if not defined CXX (
  echo LLVM-MinGW was not found.
  echo Install it with: winget install MartinStorsjo.LLVM-MinGW.UCRT
  exit /b 1
)
if not defined WINDRES set "WINDRES=llvm-windres"

if not exist build mkdir build
if not exist dist\MiCam mkdir dist\MiCam

echo [1/3] Compiling resources...
"%WINDRES%" -I src -I . res\app.rc -O coff -o build\app.res
if errorlevel 1 exit /b 1

echo [2/3] Compiling C++ sources...
set "SOURCES=common net catalog go2rtc firewall service server desktop main"
for %%F in (%SOURCES%) do (
  "%CXX%" -std=c++20 -O2 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Wall -Wextra -Wno-unused-parameter -c src\%%F.cpp -o build\%%F.o
  if errorlevel 1 exit /b 1
)

echo [3/3] Linking MiCam.exe...
"%CXX%" -o dist\MiCam\MiCam.exe build\common.o build\net.o build\catalog.o build\go2rtc.o build\firewall.o build\service.o build\server.o build\desktop.o build\main.o build\app.res -mwindows -static -s -lws2_32 -lshell32 -lole32 -lbcrypt
if errorlevel 1 exit /b 1

if not exist "dist\MiCam\go2rtc.exe" (
  echo WARNING: dist\MiCam\go2rtc.exe is missing.
  echo Download go2rtc v1.11.0 win64 from https://github.com/AlexxIT/go2rtc/releases/tag/v1.11.0
  echo and put go2rtc.exe in dist\MiCam next to MiCam.exe.
)

echo.
echo Build complete: dist\MiCam\MiCam.exe
echo Portable folder: dist\MiCam\ (MiCam.exe + go2rtc.exe + LICENSE-go2rtc.txt)
exit /b 0
