param([string]$Compiler = 'clang++', [string]$OutputDirectory = $PSScriptRoot)
$ErrorActionPreference = 'Stop'
$common = @('-std=c++23', '-O2', '-static', '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-target', 'x86_64-w64-mingw32', '-Wall', '-Wextra')
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
& $Compiler @common (Join-Path $PSScriptRoot 'clock-tests.cpp') -o (Join-Path $OutputDirectory 'clock-tests.exe') -luser32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'Clock test build failed.' }
& (Join-Path $OutputDirectory 'clock-tests.exe')
if ($LASTEXITCODE -ne 0) { throw 'Clock tests failed.' }
& $Compiler @common -shared (Join-Path $PSScriptRoot 'clock-hook.cpp') -o (Join-Path $OutputDirectory 'NativeDualClockHook-2.2.0.dll') -luser32 -ladvapi32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'Clock DLL build failed.' }
& $Compiler @common -municode -mwindows (Join-Path $PSScriptRoot 'clock-runner.cpp') -o (Join-Path $OutputDirectory 'NativeDualClock.exe') -luser32
if ($LASTEXITCODE -ne 0) { throw 'Clock runner build failed.' }
