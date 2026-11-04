$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$venv = Join-Path $here '.venv'

if (-not (Test-Path -LiteralPath $venv)) {
    Write-Host "Creating virtual environment..."
    python -m venv $venv
}

Write-Host "Installing dependencies..."
& (Join-Path $venv 'Scripts\python.exe') -m pip install --upgrade pip
& (Join-Path $venv 'Scripts\python.exe') -m pip install -r (Join-Path $here 'requirements.txt')

Write-Host ""
Write-Host "Done. Run run.cmd or keychron_battery.pyw."
