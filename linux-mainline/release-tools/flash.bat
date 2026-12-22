@echo off
chcp 65001 >nul
setlocal enabledelayedexpansion

echo ========================================================
echo   Gree G0345D Mainline Linux (Denial 0.7.6) Flasher
echo   Version: v1.0 (2026-12-22)
echo ========================================================
echo.

set "PKG=%~dp0"
set "FB="

if exist "%PKG%fastboot.exe" (
    set "FB=%PKG%fastboot.exe"
) else if exist "C:\platform-tools\fastboot.exe" (
    set "FB=C:\platform-tools\fastboot.exe"
) else (
    for /f "delims=" %%i in ('where fastboot 2^>nul') do (
        set "FB=%%i"
        goto :found_fb
    )
)
:found_fb
if "%FB%"=="" (
    echo [ERROR] fastboot.exe not found!
    echo Please place fastboot.exe in this folder, install to C:\platform-tools\, or add it to PATH.
    pause
    exit /b 1
)

echo Using fastboot: %FB%
for %%f in ("boot.img" "system-swap-3g.sparse" "userdata.sparse") do (
    if not exist "%PKG%%%~f" (
        echo [ERROR] Missing required file: %%~f
        pause
        exit /b 1
    )
)

echo.
echo Checking for fastboot device...
"%FB%" devices
echo.
echo WARNING: This script will overwrite:
echo   - boot     (mainline Linux 7.3.8 + initrd + DTB)
echo   - system   (3 GiB physical swap, LABEL=G0345D_SWAP)
echo   - userdata (~55 GiB Debian 13 + Denial 0.7.6 + apps)
echo.
echo Untouched: recovery, modem, persist, dsp, fsg, GPT.
echo Only flash on Gree G0345D (Snapdragon 820 / MSM8996)!
echo.
set /p "CONFIRM=Type YES to start flashing: "
if /i not "%CONFIRM%"=="YES" (
    echo Cancelled.
    pause
    exit /b 0
)

echo.
echo [1/3] Flashing boot...
"%FB%" flash boot "%PKG%boot.img" || goto :fail

echo.
echo [2/3] Flashing system (3 GiB swap header)...
"%FB%" flash system "%PKG%system-swap-3g.sparse" || goto :fail

echo.
echo [3/3] Flashing userdata (Debian 13 + Denial 0.7.6, ~2-3 min)...
"%FB%" flash userdata "%PKG%userdata.sparse" || goto :fail

echo.
echo Rebooting device...
"%FB%" reboot || goto :fail

echo.
echo ========================================================
echo   Flashing complete!
echo   First boot takes ~60 seconds.
echo   A First-Boot Setup window will open automatically so
echo   you can set your own root password and username.
echo ========================================================
pause
exit /b 0

:fail
echo.
echo [ERROR] Flashing failed! Check USB cable / fastboot driver.
pause
exit /b 1
