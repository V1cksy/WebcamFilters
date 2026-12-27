param(
    [switch]$Run
)

$ErrorActionPreference = "Stop"

Write-Host "=== LuminaAR - Lightweight C++17 Build ===" -ForegroundColor Cyan

# Ensure CMake is found even in the same shell after fresh winget install
$cmakeBin = "C:\Program Files\CMake\bin"
if ((Test-Path $cmakeBin) -and ($env:Path -notlike "*$cmakeBin*")) {
    $env:Path = "$cmakeBin;$env:Path"
}

foreach ($tool in @("cmake", "git")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Write-Host "[ERROR] '$tool' not found in PATH." -ForegroundColor Red
        exit 1
    }
}

Write-Host "`n[1/2] Configuring CMake (GLFW, GLM, ImGui, stb)..." -ForegroundColor Green
cmake -B build

Write-Host "`n[2/2] Building LuminaAR (Release)..." -ForegroundColor Green
cmake --build build --config Release --parallel

$exePath = ".\build\Release\LuminaAR.exe"
if (Test-Path $exePath) {
    Write-Host "`n[OK] Build succeeded!" -ForegroundColor Cyan
    Write-Host "Executable: $exePath" -ForegroundColor White
    if ($Run) {
        Write-Host "`nLaunching LuminaAR..." -ForegroundColor Green
        & $exePath
    }
} else {
    Write-Host "[WARNING] Expected executable not found at $exePath." -ForegroundColor Yellow
}
