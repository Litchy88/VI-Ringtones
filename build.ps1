param([string]$Zig = 'zig')
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build | Out-Null
$flags = 'cc', '-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra', '-Werror'
& $Zig @flags -shared src/ringtones.c -luser32 -lole32 -lmfplat -lmfreadwrite -lmfuuid -o build/VI_Ringtones.dll
if ($LASTEXITCODE) { throw 'build failed' }
& $Zig @flags tests/test_ringtones.c -o build/test_ringtones.exe
if ($LASTEXITCODE) { throw 'test build failed' }
Move-Item build\VI_Ringtones.dll build\VI_Ringtones.asi -Force
& build\test_ringtones.exe build\VI_Ringtones.asi build
if ($LASTEXITCODE) { throw 'tests failed' }
