# Host tests for the portable core: builds test/core_test.c with clang and runs it.
# Uses clang from PATH, else the one bundled with Visual Studio (VC\Tools\Llvm).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$clang = (Get-Command clang -ErrorAction SilentlyContinue).Source
if (-not $clang) {
    $vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -property installationPath
    $clang = Join-Path $vs 'VC\Tools\Llvm\x64\bin\clang.exe'
}
$build = Join-Path $root 'build-host'
New-Item -ItemType Directory -Force $build | Out-Null
$exe = Join-Path $build 'core_test.exe'
$src = @(
    "$root\test\core_test.c",
    "$root\src\core\model.c", "$root\src\core\accel.c", "$root\src\core\ctl.c",
    "$root\src\core\out.c", "$root\src\core\proto.c", "$root\src\core\router.c",
    "$root\src\core\store.c", "$root\src\core\editor.c",
    "$root\src\core\clock.c", "$root\src\core\loop.c", "$root\src\core\perf.c",
    "$root\src\core\sxq.c", "$root\src\core\menu.c", "$root\src\scene_uroboros.c"
)
& $clang -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-missing-field-initializers `
    '-fsanitize=address,undefined' '-fno-sanitize-recover=undefined' `
    -I "$root\src\core" @src -o $exe
if ($LASTEXITCODE -ne 0) {
    # MSVC-hosted clang can lack the sanitizer runtimes: retry without them
    & $clang -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-missing-field-initializers -I "$root\src\core" @src -o $exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
# the sanitizer runtime DLL lives next to clang's own libs
$rt = Get-ChildItem (Join-Path (Split-Path -Parent (Split-Path -Parent $clang)) 'lib\clang') -Recurse `
    -Filter 'clang_rt.asan_dynamic-x86_64.dll' -ErrorAction SilentlyContinue | Select-Object -First 1
if ($rt) { $env:PATH = "$($rt.DirectoryName);$env:PATH" }
& $exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# The web editor's JS codec against the C core (needs Node).
$node = (Get-Command node -ErrorAction SilentlyContinue).Source
if (-not $node) { Write-Host 'codec: skipped (no node on PATH)'; exit 0 }
$dump = Join-Path $build 'blobdump.exe'
$dsrc = @("$root\test\blobdump.c") + ($src | Where-Object { $_ -notlike '*core_test.c' })
& $clang -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-missing-field-initializers `
    '-fsanitize=address,undefined' '-fno-sanitize-recover=undefined' `
    -I "$root\src\core" @dsrc -o $dump
if ($LASTEXITCODE -ne 0) {
    & $clang -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-missing-field-initializers -I "$root\src\core" @dsrc -o $dump
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$ref = Join-Path $build 'ref'
New-Item -ItemType Directory -Force $ref | Out-Null
& $dump dump $ref
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $node "$root\test\editor_codec_test.mjs" $dump $ref
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# The MCP server (app/mcp) against the simulated E16 (needs npm install in app/mcp).
if (Test-Path "$root\mcp\node_modules") {
    & $node "$root\mcp\test.mjs"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else { Write-Host 'mcp: skipped (npm install in app/mcp)' }

# ui.c on the host: build-host/uirender.png shows the OLED frames and rings.
$sdk = Join-Path $root '..\reference\e16-sdk-examples'
$usrc = @("$root\test\uirender.c", "$root\src\ui.c", "$sdk\src\ui\font.c") +
    ($src | Where-Object { $_ -notlike '*core_test.c' -and $_ -notlike '*proto.c' -and $_ -notlike '*editor.c' })
$ui = Join-Path $build 'uirender.exe'
& $clang -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-missing-field-initializers `
    -I "$root\src" -I "$root\src\core" -I "$sdk\src\apps" -I "$sdk\apps\sdk" -I "$sdk\src\ui" @usrc -o $ui
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $ui (Join-Path $build 'uirender.bin')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$py = (Get-Command python -ErrorAction SilentlyContinue).Source
if ($py) { & $py -I "$root\test\uirender.py" (Join-Path $build 'uirender.bin') (Join-Path $build 'uirender.png') }
exit $LASTEXITCODE
