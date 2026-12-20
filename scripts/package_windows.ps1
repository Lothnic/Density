# Build LumenDesk-<version>-x64.zip with MSVC: vcpkg (manifest vcpkg.json) for the libraries, Qt from
# $env:QT (Qt installer kit, e.g. C:\Qt\6.12.1\msvc2022_64), windeployqt through `cmake --install`.
# Needs Visual Studio 2022, $env:VCPKG_ROOT and $env:QT. Then smoke-tests the staged install.
# Untested: written on Linux, never run on Windows.
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent $PSScriptRoot)
foreach ($v in 'QT', 'VCPKG_ROOT') { if (-not (Get-Item "env:$v" -ErrorAction SilentlyContinue)) { throw "set `$env:$v" } }
$ver = (Select-String -Path CMakeLists.txt -Pattern 'project\(lumendesk2 VERSION ([0-9.]+)').Matches[0].Groups[1].Value

cmake --preset windows-msvc; if ($LASTEXITCODE) { throw 'configure failed' }
cmake --build --preset windows-msvc; if ($LASTEXITCODE) { throw 'build failed' }
ctest --preset windows-msvc; if ($LASTEXITCODE) { throw 'tests failed' }

$stage = "build/win/LumenDesk-$ver"
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
cmake --install build/win --config Release --prefix $stage; if ($LASTEXITCODE) { throw 'install failed' }
# vulkan-1.dll belongs to the GPU driver install; a private copy can mismatch the host's drivers.
Remove-Item -Force "$stage/bin/vulkan-1.dll" -ErrorAction SilentlyContinue

$cli = "$stage/bin/lumen-cli.exe"
if ((& $cli --version) -ne "lumen-cli $ver") { throw 'lumen-cli --version' }
$smoke = Join-Path $env:TEMP 'lumendesk-smoke.png'
& $cli render Test_chart.png $smoke Stock=GOLD_200 Grain=32 Physical=1 Halation=18
if ($LASTEXITCODE -or -not (Test-Path $smoke)) { throw 'CLI render failed' }

$zip = "build/LumenDesk-$ver-x64.zip"
Compress-Archive -Force -Path $stage -DestinationPath $zip
"wrote $zip"
