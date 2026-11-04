param(
    [switch]$Rollback,
    [string]$Bin,
    [int]$WaitSeconds = 120,
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dfu = Join-Path $here 'tools\dfu-util.exe'

if (-not (Test-Path -LiteralPath $dfu)) {
    throw "dfu-util not found: $dfu"
}

if (-not $Bin) {
    if ($Rollback) {
        $Bin = Join-Path $here 'firmware\keychron_k1_pro_ansi_rgb_via_stock.bin'
    } else {
        $Bin = Join-Path $here 'firmware\keychron_k1_pro_ansi_rgb_via_battery.bin'
    }
}

if (-not (Test-Path -LiteralPath $Bin)) {
    throw "Firmware not found: $Bin"
}

$expected = @{
    'keychron_k1_pro_ansi_rgb_via_battery.bin' = '08B6C560DFDEB0A4C6338B270606217CB4DCA9F4CAB41EC279379D19F6693F80'
    'keychron_k1_pro_ansi_rgb_via_stock.bin'   = 'ADE2E7D40CE5F7D4189798B8C8E6D7612E5135098CAAEA123D42B2C4A7B820DD'
}
$name = Split-Path -Leaf $Bin
$hash = (Get-FileHash -LiteralPath $Bin -Algorithm SHA256).Hash
Write-Output "Firmware: $Bin"
Write-Output "SHA256:   $hash"
if ($expected.ContainsKey($name) -and $expected[$name] -ne $hash -and -not $Force) {
    throw "Unexpected SHA256 for $name. Refusing to flash. Use -Force to override."
}

Write-Output ""
Write-Output "Put the keyboard into DFU mode:"
Write-Output "  1. Slide the side switch to Off."
Write-Output "  2. Connect the USB cable."
Write-Output "  3. Hold Esc (or press the reset button under the space bar)."
Write-Output "  4. While holding Esc, slide the switch to Cable."
Write-Output ""
Write-Output "Waiting for the STM32 DFU device (0483:df11)..."

$deadline = (Get-Date).AddSeconds($WaitSeconds)
$found = $false
while ((Get-Date) -lt $deadline) {
    $out = & $dfu -l 2>&1 | Out-String
    if ($out -match '0483:df11') {
        $found = $true
        Write-Output $out.Trim()
        break
    }
    Start-Sleep -Milliseconds 750
}

if (-not $found) {
    throw "DFU device not found within $WaitSeconds seconds."
}

Write-Output ""
Write-Output "Flashing..."
& $dfu -a 0 -s 0x08000000:leave -D $Bin
if ($LASTEXITCODE -ne 0) {
    throw "dfu-util failed with exit code $LASTEXITCODE"
}

Write-Output ""
Write-Output "Done. Disconnect and reconnect the keyboard, then switch to Bluetooth."
