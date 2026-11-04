@echo off
setlocal
set "HERE=%~dp0"
set "PY=%HERE%.venv\Scripts\pythonw.exe"
if not exist "%PY%" (
    echo Run setup.ps1 first.
    pause
    exit /b 1
)
start "" "%PY%" "%HERE%keychron_battery.pyw"
