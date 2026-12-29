# Windows PowerShell 5.1+. All model and identity data are synthetic.
# The complete suite uses loopback sockets only. -NoLoopback runs without sockets.
# Examples:
#   .\tests\check.ps1 -Bin $llvmBin -Arch both
#   .\tests\check.ps1 -Bin $llvmBin -Only workspace_mock,gittools_mock,automation,srvtest
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Bin,
    [ValidateSet('x64','x86','both')][string]$Arch='both',
    [ValidateSet('ui','browser_mock','api_mock','loop_mock','identity_test','lt',
                 'srvtest','workspace_mock','gittools_mock','automation','memory_mock','import_mock','sync_mock')]
    [string[]]$Only=@('ui','browser_mock','api_mock','loop_mock','identity_test','lt',
                     'srvtest','workspace_mock','gittools_mock','automation','memory_mock','import_mock','sync_mock'),
    [switch]$NoLoopback,
    [string]$Git,
    [string]$Node
)
$ErrorActionPreference='Stop'
$Bin=(Resolve-Path -LiteralPath $Bin).ProviderPath
$src=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\src')).ProviderPath

function Resolve-TestTool([string]$Path,[string]$FileName) {
    if (-not $Path) {
        $tool=Get-Command -Name $FileName -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if (-not $tool) { throw "Install $FileName or pass its full path." }
        $Path=$tool.Source
    }
    $resolved=(Resolve-Path -LiteralPath $Path).ProviderPath
    if ([IO.Path]::GetFileName($resolved) -ine $FileName) { throw "Expected $FileName." }
    return $resolved
}

# Pass only a small system environment to test executables. Never change the
# calling shell's home directory, user profile, Git config or credentials.
function Invoke-TestProcess {
    param(
        [Parameter(Mandatory=$true)][string]$File,
        [string[]]$Arguments=@(),
        [string]$InputText,
        [switch]$Capture
    )
    $spec=New-Object System.Diagnostics.ProcessStartInfo
    $spec.FileName=$File
    $spec.WorkingDirectory=$scratch
    $spec.UseShellExecute=$false
    $spec.CreateNoWindow=$true
    $spec.WindowStyle=[System.Diagnostics.ProcessWindowStyle]::Hidden
    # ProcessStartInfo.ArgumentList is unavailable on .NET Framework 4.x.
    # All arguments here are fixed switches or Windows file paths.
    $quoted=foreach ($value in $Arguments) {
        if ($value.Contains('"') -or $value.EndsWith('\')) { throw 'Unexpected test argument.' }
        '"'+$value+'"'
    }
    $spec.Arguments=$quoted -join ' '
    $spec.EnvironmentVariables.Clear()
    foreach ($key in @('SystemRoot','windir','ComSpec','SystemDrive','Path','PATHEXT',
        'ProgramFiles','ProgramFiles(x86)','ProgramW6432','CommonProgramFiles',
        'CommonProgramFiles(x86)','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS')) {
        $value=[Environment]::GetEnvironmentVariable($key,'Process')
        if ($value) { $spec.EnvironmentVariables[$key]=$value }
    }
    foreach ($key in @('HOME','USERPROFILE','APPDATA','LOCALAPPDATA','CODEX_HOME','TEMP','TMP')) {
        $spec.EnvironmentVariables[$key]=$scratch
    }
    $spec.EnvironmentVariables['GIT_CONFIG_NOSYSTEM']='1'
    $spec.EnvironmentVariables['GIT_CONFIG_GLOBAL']=(Join-Path $scratch 'empty.gitconfig')
    $spec.EnvironmentVariables['GIT_TERMINAL_PROMPT']='0'
    $spec.EnvironmentVariables['GIT_ALLOW_PROTOCOL']='none'
    $spec.EnvironmentVariables['GIT_ATTR_NOSYSTEM']='1'
    $spec.RedirectStandardInput=$PSBoundParameters.ContainsKey('InputText')
    $spec.RedirectStandardOutput=$true
    $spec.RedirectStandardError=$true
    $spec.StandardOutputEncoding=[Text.Encoding]::UTF8
    $spec.StandardErrorEncoding=[Text.Encoding]::UTF8
    $proc=[Diagnostics.Process]::Start($spec)
    try {
        $stdout=$proc.StandardOutput.ReadToEndAsync()
        $stderr=$proc.StandardError.ReadToEndAsync()
        if ($spec.RedirectStandardInput) {
            $proc.StandardInput.Write($InputText)
            $proc.StandardInput.Close()
        }
        if (-not $proc.WaitForExit(120000)) {
            $proc.Kill()
            throw "Test timed out: $File"
        }
        $result=$stdout.GetAwaiter().GetResult()
        $errors=$stderr.GetAwaiter().GetResult()
        if ($errors) { Write-Host $errors.TrimEnd() }
        if (-not $Capture -and $result) { Write-Host $result.TrimEnd() }
        if ($proc.ExitCode -ne 0) { throw "$File failed with exit code $($proc.ExitCode)." }
        if ($Capture) { return $result }
    } finally { $proc.Dispose() }
}

function Initialize-TestRepository {
    # Never use the caller's repository, a network clone or real commit metadata.
    $fixture=Join-Path $scratch 'fixture'
    $template=Join-Path $scratch 'empty-template'
    New-Item -ItemType Directory -Path $template | Out-Null
    Invoke-TestProcess -File $Git -Arguments @('init','-q',"--template=$template",$fixture)
    Set-Content -LiteralPath (Join-Path $fixture '.cd7-local-test') -Value 'test' -Encoding Ascii
    Invoke-TestProcess -File $Git -Arguments @('-C',$fixture,'-c','user.name=CodeDesk Test',
        '-c','user.email=test@example.invalid','-c','commit.gpgSign=false','-c','core.hooksPath=NUL',
        '-c','protocol.allow=never','commit','--allow-empty','-q','-m','Local fixture')
}

if ($NoLoopback) {
    # lt.cpp uses a loopback ping to exercise process cancellation.
    $Only=@($Only | Where-Object { $_ -notin @('browser_mock','api_mock','loop_mock','lt') })
    if (-not $Only.Count) { throw 'The selected tests all require loopback.' }
}
if ($Only -contains 'gittools_mock') { $Git=Resolve-TestTool $Git 'git.exe' }
if (($Only -contains 'ui' -and -not $NoLoopback) -or $Only -contains 'identity_test') {
    $Node=Resolve-TestTool $Node 'node.exe'
}
$arches=if ($Arch -eq 'both') { @('x64','x86') } else { @($Arch) }
if (($arches -contains 'x64') -and -not [Environment]::Is64BitOperatingSystem) {
    throw 'Use -Arch x86 to run on 32-bit Windows.'
}
foreach ($a in $arches) {
    $target=if ($a -eq 'x64') {'x86_64'} else {'i686'}
    $cpp=Join-Path $Bin "$target-w64-mingw32-g++.exe"
    if (-not (Test-Path -LiteralPath $cpp -PathType Leaf)) { throw "Compiler not found: $cpp" }
    $out=Join-Path $PSScriptRoot "build-$a"
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $scratch=Join-Path $out ('run-'+[Guid]::NewGuid().ToString('N').Substring(0,12))
    New-Item -ItemType Directory -Path $scratch | Out-Null
    foreach ($part in $Only) {
        Write-Host "[$a] $part"
        if ($part -eq 'ui') {
            & (Join-Path $src 'build.ps1') -Bin $Bin -Arch $a -Tests -Out $out
            $app=Join-Path $out "Test-$a.exe"
            if ($NoLoopback) { Invoke-TestProcess -File $app }
            else { Invoke-TestProcess -File $Node -Arguments @((Join-Path $PSScriptRoot 'ui-test.js'),$app) }
            continue
        }
        $opts=@('-std=c++17','-DUNICODE','-D_UNICODE','-DNOMINMAX','-D_WIN32_WINNT=0x0601',
            '-DWINVER=0x0601','-DNTDDI_VERSION=0x06010000','-static','-O0','-s',
            '-Wl,--stack,8388608,--major-os-version,6,--minor-os-version,1,--major-subsystem-version,6,--minor-subsystem-version,1')
        if ($part -in @('srvtest','gittools_mock')) { $opts+='-municode' }
        $exe=Join-Path $out "$part.exe"
        $source=Join-Path $PSScriptRoot "$part.cpp"
        & $cpp @opts -I $src $source -o $exe -lws2_32 -lbcrypt -lcrypt32 -lwinhttp -lshell32 -lole32 -luser32 -lgdi32 -lcomdlg32 -lcomctl32 -luuid -lshlwapi -ladvapi32
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $part ($a)." }
        switch ($part) {
            'identity_test' {
                $fixtureData=Invoke-TestProcess -File $Node -Arguments @((Join-Path $PSScriptRoot 'identity_data.js')) -Capture
                Invoke-TestProcess -File $exe -InputText $fixtureData
            }
            'gittools_mock' {
                Initialize-TestRepository
                Invoke-TestProcess -File $exe -Arguments @($Git)
            }
            default {
                # srvtest.exe with NO arguments starts its own synthetic app-server.
                Invoke-TestProcess -File $exe
            }
        }
    }
    Write-Host "Passed $a ($($Only.Count) groups)."
}
