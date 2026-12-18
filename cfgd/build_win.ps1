# Build cfgd.exe on Windows with MinGW-w64 GCC (MSYS2). No make required.
# Usage:  powershell -ExecutionPolicy Bypass -File build_win.ps1 [-Gcc <path-to-gcc.exe>]
param(
    [string]$Gcc = "C:\msys64\mingw64\bin\gcc.exe"
)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
if (-not (Test-Path $Gcc)) {
    $cand = Get-ChildItem "C:\msys64\*\bin\gcc.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $cand) { throw "gcc.exe not found (install MSYS2 MinGW-w64 or pass -Gcc)" }
    $Gcc = $cand.FullName
}
$env:PATH = (Split-Path $Gcc) + ";" + $env:PATH
$src = @(
    "src\main.c", "src\http.c", "src\json.c", "src\util.c",
    "src\profile.c", "src\proto.c", "src\browser.c", "src\webview_win.c", "src\hid_win.c",
    "src\mouse.c", "src\macros.c", "src\lua_engine.c"
)
$lua = Get-ChildItem "third_party\lua\*.c" | ForEach-Object { "third_party\lua\" + $_.Name }
$args = @("-O2", "-g", "-std=gnu99", "-Wall", "-Wextra", "-Wno-unused-parameter",
          "-Ithird_party\lua", "-DLUA_USE_WINDOWS",
          "-mwindows", "-o", "cfgd.exe") + $src + $lua + @(
    "-lws2_32", "-lsetupapi", "-lhid", "-luser32", "-lshell32", "-lgdi32", "-lole32", "-lbcrypt", "-lm"
)
& $Gcc @args
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "built: $(Join-Path $PSScriptRoot 'cfgd.exe')"
