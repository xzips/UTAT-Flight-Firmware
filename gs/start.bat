@echo off
REM Gigafloss EGSE Controller launcher.
REM First run: creates a local venv and installs aiohttp + pyserial.
REM Subsequent runs: just launches the server.
REM
REM Usage:
REM   start.bat                       autodetect serial port
REM   start.bat --port COM7           use a specific port
REM   start.bat --port MOCK           run with synthetic traffic (no hardware)
REM   start.bat --list-ports          enumerate ports and exit
REM   start.bat --http-port 8080      override the web UI port

setlocal
set "HERE=%~dp0"
cd /d "%HERE%"

if not exist ".venv" (
  echo Creating virtual environment...
  py -3 -m venv .venv
  if errorlevel 1 (
    echo Failed to create venv. Make sure Python 3.10 or newer is installed.
    pause
    exit /b 1
  )
)

call .venv\Scripts\activate.bat

REM Install/upgrade deps only when requirements.txt has been touched.
if not exist ".venv\.deps.stamp" goto :install
fc /b requirements.txt .venv\.deps.stamp >nul 2>&1
if errorlevel 1 goto :install
goto :run

:install
echo Installing dependencies...
python -m pip install --upgrade pip >nul
python -m pip install -r requirements.txt
if errorlevel 1 (
  echo pip install failed.
  pause
  exit /b 1
)
copy /y requirements.txt .venv\.deps.stamp >nul

:run
REM Open the browser to the UI after a brief delay so the server is ready.
start "" cmd /c "timeout /t 2 /nobreak >nul & start http://127.0.0.1:8765/"

REM Defaults match the current FMC build: RS-422 at 460800, UI on 8765.
REM Anything in %* overrides (argparse takes the last value), e.g. --port COM3.
python server.py --http-port 8765 --baud 460800 %*
