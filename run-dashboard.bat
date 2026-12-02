@echo off
setlocal DisableDelayedExpansion

set "DASHBOARD_DIR=%~dp0dashboard"
set "VENV_DIR=%DASHBOARD_DIR%\.venv"
set "PYTHON=%VENV_DIR%\Scripts\python.exe"

if /I "%~1"=="--help" (
    echo Usage: run-dashboard.bat [--sim ^| --pico] [--com COM6] [--no-browser]
    echo Chay khong tham so de chon che do.
    exit /b 0
)

if not exist "%PYTHON%" (
    echo Dang tao moi truong Python 3.12...
    call :create_venv
    if errorlevel 1 goto :setup_error
)

"%PYTHON%" -c "import fastapi, uvicorn, paho.mqtt.client, amqtt" >nul 2>&1
if errorlevel 1 (
    echo Dang cai goi phu thuoc cho dashboard...
    "%PYTHON%" -m pip install -r "%DASHBOARD_DIR%\requirements-test.txt"
    if errorlevel 1 goto :setup_error
)

set "PYTHONUTF8=1"
"%PYTHON%" "%DASHBOARD_DIR%\launch.py" %*
set "DASHBOARD_EXIT=%errorlevel%"
if not "%DASHBOARD_EXIT%"=="0" pause
exit /b %DASHBOARD_EXIT%

:create_venv
py -3.12 -m venv "%VENV_DIR%" >nul 2>&1
if not errorlevel 1 exit /b 0
python -c "import sys; raise SystemExit(sys.version_info[:2] != (3,12))" >nul 2>&1
if errorlevel 1 exit /b 1
python -m venv "%VENV_DIR%"
exit /b %errorlevel%

:setup_error
echo.
echo Khong cai dat duoc dashboard. Kiem tra Python 3.12 va ket noi Internet cho lan cai dau.
echo Xem docs\huong-dan-dashboard.md de cai thu cong.
pause
exit /b 1
