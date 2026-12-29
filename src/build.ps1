param(
    [string]$Bin = (Join-Path $PSScriptRoot '..\tools\llvm-mingw-20261215-msvcrt-x86_64\bin'),
    [ValidateSet('x64','x86','both')][string]$Arch = 'both',
    [string]$Out = (Join-Path $PSScriptRoot '..\dist'),
    [switch]$Tests
)
$ErrorActionPreference='Stop'
$Bin=(Resolve-Path $Bin).Path
$Out=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
New-Item -ItemType Directory -Force -Path $Out | Out-Null
Push-Location $PSScriptRoot
try {
    foreach ($a in 'x64','x86'){
        if ($Arch -ne 'both' -and $Arch -ne $a) { continue }
        $target=if($a -eq 'x64'){'x86_64'}else{'i686'}
        $prefix=Join-Path $Bin "$target-w64-mingw32"
        $res=Join-Path $Out "$a.res.o"
        & "$prefix-windres.exe" -c 65001 app.rc -O coff -o $res
        if($LASTEXITCODE){throw 'Resource compilation failed'}
        $options=@('-std=c++17','-DUNICODE','-D_UNICODE','-DNOMINMAX','-D_WIN32_WINNT=0x0601','-DWINVER=0x0601','-DNTDDI_VERSION=0x06010000','-Wall','-Wextra','-Wno-missing-field-initializers','-municode','-mwindows','-static','-s','-Wl,--major-os-version,6,--minor-os-version,1,--major-subsystem-version,6,--minor-subsystem-version,1,--stack,8388608,--dynamicbase,--nxcompat,--no-insert-timestamp')
        $exe=Join-Path $Out "CodeDesk7-$a.exe"
        if ($Tests) { $options+='-DTEST_UI'; $options+='-O0'; $exe=Join-Path $Out "Test-$a.exe" } else { $options+='-Os' }
        & "$prefix-g++.exe" @options main.cpp $res -o $exe -lcomdlg32 -lgdi32 -lgdiplus -lcomctl32 -lole32 -luuid -lshell32 -lshlwapi -lcrypt32 -lwinhttp -ladvapi32 -luser32 -lbcrypt -lws2_32
        if($LASTEXITCODE){throw "Compilation failed $a"}
        Get-FileHash -Algorithm SHA256 $exe
    }
} finally {Pop-Location}
