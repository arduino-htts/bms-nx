@echo off
rem One-click BGA converter for bms-nx.
rem Drag a song folder onto this file, or run it and it will ask for the path.
setlocal
cd /d "%~dp0"

set TARGET=%~1
if "%TARGET%"=="" (
    echo Drag a BMS folder onto this file, or type its path below.
    set /p TARGET=Folder: 
)

if "%TARGET%"=="" (
    echo No folder given.
    pause
    exit /b 1
)

echo.
echo Converting video BGA in: %TARGET%
echo The first run downloads ffmpeg automatically (about 80 MB, once).
echo.

python "%~dp0tools\convert_bga.py" "%TARGET%"
if errorlevel 1 (
    echo.
    echo Something went wrong. If python is missing, install it from python.org,
    echo or put a portable ffmpeg.exe into tools\bin\ and rerun.
)

echo.
pause
