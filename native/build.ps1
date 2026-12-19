param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$build = Join-Path $here 'build'

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (-not $cmake) {
    $candidate = 'C:\Program Files\CMake\bin\cmake.exe'
    if (Test-Path -LiteralPath $candidate) {
        $cmake = $candidate
    }
}
if (-not $cmake) {
    throw 'cmake not found in PATH.'
}

if ($Clean -and (Test-Path -LiteralPath $build)) {
    Remove-Item -LiteralPath $build -Recurse -Force
}

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
$generator = $null
if (Test-Path -LiteralPath $vswhere) {
    $version = & $vswhere -latest -products * -property installationVersion
    if ($version) {
        $major = [int]($version.Split('.')[0])
        switch ($major) {
            18 { $generator = 'Visual Studio 18 2026' }
            17 { $generator = 'Visual Studio 17 2022' }
            16 { $generator = 'Visual Studio 16 2019' }
        }
    }
}

if ($generator) {
    Write-Host "Using $generator"
    & $cmake -S $here -B $build -G $generator -A x64
    if ($LASTEXITCODE -ne 0) { throw 'cmake configure failed' }
    & $cmake --build $build --config Release
    if ($LASTEXITCODE -ne 0) { throw 'cmake build failed' }
    $exe = Join-Path $build 'Release\KeychronBattery.exe'
} else {
    $gpp = (Get-Command g++ -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    if (-not $gpp) {
        throw 'No C++ compiler found (install Visual Studio C++ tools or MinGW g++).'
    }

    $bin = Split-Path -Parent $gpp
    $make = Join-Path $bin 'mingw32-make.exe'
    if (-not (Test-Path -LiteralPath $make)) {
        $make = Join-Path $bin 'make.exe'
    }

    Write-Host "Using MinGW g++: $gpp"
    & $cmake -S $here -B $build -G 'MinGW Makefiles' `
        -DCMAKE_CXX_COMPILER="$gpp" `
        -DCMAKE_MAKE_PROGRAM="$make" `
        -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw 'cmake configure failed' }
    & $cmake --build $build
    if ($LASTEXITCODE -ne 0) { throw 'cmake build failed' }
    $exe = Join-Path $build 'KeychronBattery.exe'
}

if (-not (Test-Path -LiteralPath $exe)) {
    throw "Build finished but executable not found: $exe"
}

Get-Process KeychronBattery -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$out = Join-Path $here 'KeychronBattery.exe'
Copy-Item -LiteralPath $exe -Destination $out -Force
Write-Host ""
Write-Host "Built: $out"
Get-Item -LiteralPath $out | Select-Object FullName, Length, LastWriteTime | Format-List
