# Builds app/build/compagnon.e16app. Finds arm-none-eabi-gcc and ninja even in a
# shell opened before they were installed (winget: Arm.ArmGnuToolchain, Ninja-build.Ninja).
$ErrorActionPreference = 'Stop'
$app = $PSScriptRoot
if (-not (Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue)) {
    $gcc = Get-ChildItem 'C:\Program Files (x86)\Arm GNU Toolchain*', 'C:\Program Files\Arm GNU Toolchain*' -Recurse `
        -Filter arm-none-eabi-gcc.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $gcc) { throw 'arm-none-eabi-gcc not found: winget install Arm.ArmGnuToolchain' }
    $env:PATH = "$($gcc.DirectoryName);$env:PATH"
}
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    $env:PATH = "$env:LOCALAPPDATA\Microsoft\WinGet\Links;$env:PATH"
}
cmake -S $app -B "$app\build" -G Ninja
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build "$app\build"
exit $LASTEXITCODE
