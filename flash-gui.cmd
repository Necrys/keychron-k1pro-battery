@echo off
setlocal
set "HERE=%~dp0"

where pyw >nul 2>&1
if not errorlevel 1 (
    start "" pyw -3 "%HERE%flash_gui.pyw"
    exit /b 0
)

where pythonw >nul 2>&1
if not errorlevel 1 (
    start "" pythonw "%HERE%flash_gui.pyw"
    exit /b 0
)

where py >nul 2>&1
if not errorlevel 1 (
    start "" py -3 "%HERE%flash_gui.pyw"
    exit /b 0
)

echo Python 3 was not found.
echo Install it from https://www.python.org/ and enable "Add python.exe to PATH".
pause
