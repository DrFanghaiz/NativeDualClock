param(
    [string]$Compiler = 'clang++',
    [string]$Windres = 'llvm-windres',
    [string]$OutputDirectory = $PSScriptRoot
)
$ErrorActionPreference = 'Stop'
$common = @('-std=c++23', '-Oz', '-flto', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-s', '-static', '-DUNICODE', '-D_UNICODE', '-D_WIN32_WINNT=0x0A00', '-target', 'x86_64-w64-mingw32', '-Wall', '-Wextra')
$hookName = 'NativeDualClockHook-2.2.2.dll'
$output = [IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $output -Force | Out-Null

& $Compiler @common (Join-Path $PSScriptRoot 'clock-tests.cpp') -o (Join-Path $output 'clock-tests.exe') -luser32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'Clock test build failed.' }
& (Join-Path $output 'clock-tests.exe')
if ($LASTEXITCODE -ne 0) { throw 'Clock tests failed.' }

$hookPath = Join-Path $output $hookName
& $Compiler @common -shared (Join-Path $PSScriptRoot 'clock-hook.cpp') -o $hookPath -luser32 -ladvapi32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'Clock DLL build failed.' }

$scratch = Join-Path $output 'portable-resources'
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
Copy-Item -LiteralPath $hookPath -Destination (Join-Path $scratch $hookName) -Force

Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'dualclock.ico') -Destination $scratch -Force

$manifest = Join-Path $scratch 'portable.manifest'
@"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0" xmlns:asmv3="urn:schemas-microsoft-com:asm.v3">
  <dependency>
    <dependentAssembly>
      <assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0" processorArchitecture="*" publicKeyToken="6595b64144ccf1df" language="*"/>
    </dependentAssembly>
  </dependency>
  <asmv3:application>
    <asmv3:windowsSettings>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
    </asmv3:windowsSettings>
  </asmv3:application>
</assembly>
"@ | Set-Content -LiteralPath $manifest -Encoding UTF8

$rc = Join-Path $scratch 'portable-resources.rc'
@"
#include <winres.h>
1 ICON "dualclock.ico"
1 24 "portable.manifest"
101 RCDATA "$hookName"

1 VERSIONINFO
FILEVERSION 2,2,2,0
PRODUCTVERSION 2,2,2,0
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "CompanyName", "NativeDualClock"
            VALUE "FileDescription", "NativeDualClock - Dual Time Zone Clock"
            VALUE "FileVersion", "2.2.2.0"
            VALUE "InternalName", "NativeDualClockPortable"
            VALUE "OriginalFilename", "NativeDualClockPortable.exe"
            VALUE "ProductName", "NativeDualClock Portable"
            VALUE "ProductVersion", "2.2.2.0"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x409, 1200
    END
END
"@ | Set-Content -LiteralPath $rc -Encoding ASCII

$resource = Join-Path $scratch 'portable-resources.o'
Push-Location $scratch
try {
    & $Windres -O coff -I . -o $resource (Split-Path -Leaf $rc)
    if ($LASTEXITCODE -ne 0) { throw 'Resource compilation failed.' }
} finally {
    Pop-Location
}

& $Compiler @common -municode -mwindows -I $PSScriptRoot `
    (Join-Path $PSScriptRoot 'clock-runner-portable.cpp') $resource `
    -o (Join-Path $output 'NativeDualClockPortable.exe') -luser32 -ladvapi32 -lversion
if ($LASTEXITCODE -ne 0) { throw 'Portable runner build failed.' }
