param(
    [switch]$Build,
    [switch]$NoStart
)

$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$source = Join-Path $here 'KeychronBattery.exe'

if ($Build -or -not (Test-Path -LiteralPath $source)) {
    & (Join-Path $here 'build.ps1')
    if ($LASTEXITCODE -ne 0) {
        throw 'Build failed.'
    }
}

if (-not (Test-Path -LiteralPath $source)) {
    throw "Built executable not found: $source"
}

$installDir = Join-Path $env:LOCALAPPDATA 'Programs\KeychronBattery'
$installExe = Join-Path $installDir 'KeychronBattery.exe'

New-Item -ItemType Directory -Force -Path $installDir | Out-Null

Get-Process KeychronBattery, KeychronBatteryTest -ErrorAction SilentlyContinue |
    Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 400

Copy-Item -LiteralPath $source -Destination $installExe -Force
Unblock-File -LiteralPath $installExe -ErrorAction SilentlyContinue

$shell = New-Object -ComObject WScript.Shell
$desktop = [Environment]::GetFolderPath('Desktop')
$startMenu = [Environment]::GetFolderPath('Programs')

foreach ($shortcutPath in @(
    (Join-Path $desktop 'Keychron Battery.lnk'),
    (Join-Path $startMenu 'Keychron Battery.lnk')
)) {
    $shortcut = $shell.CreateShortcut($shortcutPath)
    $shortcut.TargetPath = $installExe
    $shortcut.WorkingDirectory = $installDir
    $shortcut.IconLocation = "$env:SystemRoot\System32\shell32.dll,320"
    $shortcut.Description = 'Keychron K1 Pro battery monitor'
    $shortcut.Save()
}

Write-Host "Installed: $installExe"
Write-Host "Shortcuts:"
Write-Host "  $desktop\Keychron Battery.lnk"
Write-Host "  $startMenu\Keychron Battery.lnk"
Write-Host ""
Write-Host "The app starts in the notification area."
Write-Host "If the icon is hidden, open the ^ overflow, then drag it to the taskbar"
Write-Host "or enable it in Settings -> Personalization -> Taskbar -> Other system tray icons."

if (-not $NoStart) {
    Start-Process -FilePath $installExe
    Write-Host "Started."
}
