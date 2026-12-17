#requires -Version 5.1
<#
.SYNOPSIS
    Configure and build the CSE Windows desktop demo with Visual Studio 2022 (x64).

.DESCRIPTION
    Reproducible Windows build for the CSE demo.

    Uses the "Visual Studio 17 2022" generator (-A x64) in a dedicated build
    directory (default: <repo>\build\windows, independent of any build\engine
    directory used by other tooling), builds the cse_demo target, then copies
    cse_demo.exe and the resources\ tree into dist\windows\.
    MSBuild is invoked with /p:TrackFileAccess=false to avoid the TRK0002
    file-tracking failure seen earlier on this machine.

    The script only builds and stages the demo.  It does not run the GUI demo,
    self-tests or the acceptance suite; use the project's test/acceptance
    scripts for that.  With -BuildTests the script additionally builds all
    configured targets (including cse_tests when engine\tests\CMakeLists.txt
    exists).  Without it only cse_demo is built, so an unfinished/optional
    test target cannot block the demo build.

.PARAMETER Clean
    Delete the dedicated build directory before configuring (default
    <repo>\build\windows).  Only directories inside the repo or %TEMP% are
    accepted as clean targets.  dist\windows is refreshed on every run.

.PARAMETER BuildTests
    Build all configured targets instead of only cse_demo.  Only meaningful
    when engine\tests\CMakeLists.txt exists; otherwise the script reports that
    no tests are configured and still builds cse_demo.

.PARAMETER Configuration
    Visual Studio configuration: Release (default), Debug, RelWithDebInfo or
    MinSizeRel.

.PARAMETER BuildDir
    Dedicated build directory.  Default: <repo>\build\windows.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1 -Clean

.EXAMPLE
    pwsh -File scripts\build_windows.ps1 -BuildTests
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$BuildTests,
    [string]$Configuration = 'Release',
    [string]$BuildDir = ''
)

$ErrorActionPreference = 'Stop'

function Invoke-NativeLogged {
    param(
        [Parameter(Mandatory = $true)][string]$Label,
        [Parameter(Mandatory = $true)][string]$LogPath,
        [Parameter(Mandatory = $true)][string]$FilePath,
        [Parameter(Mandatory = $true)][string[]]$Arguments
    )
    Write-Host "==> $Label"
    $oldEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & $FilePath @Arguments 2>&1 | Tee-Object -FilePath $LogPath | ForEach-Object { Write-Host $_ }
    } finally {
        $ErrorActionPreference = $oldEap
    }
    $code = $LASTEXITCODE
    if ($code -ne 0) {
        throw "$Label failed with exit code $code (see $LogPath)"
    }
}

$scriptDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($scriptDir)) { $scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path }
$repo = [System.IO.Path]::GetFullPath((Join-Path $scriptDir '..'))
if ($repo.EndsWith('\')) { $repo = $repo.TrimEnd('\') }

$validConfigurations = @('Debug', 'Release', 'RelWithDebInfo', 'MinSizeRel')
if ($validConfigurations -notcontains $Configuration) {
    Write-Host "Invalid -Configuration '$Configuration'. Expected one of: $($validConfigurations -join ', ')"
    exit 2
}

if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $buildDir = Join-Path $repo 'build\windows'
} else {
    if ([System.IO.Path]::IsPathRooted($BuildDir)) { $buildDir = [System.IO.Path]::GetFullPath($BuildDir) } else { $buildDir = [System.IO.Path]::GetFullPath((Join-Path $repo $BuildDir)) }
    if ($buildDir.EndsWith('\')) { $buildDir = $buildDir.TrimEnd('\') }
}

# Refuse to clean anything except a dedicated build directory inside the repo or %TEMP%.
if ($Clean) {
    $driveRoot = [System.IO.Path]::GetPathRoot($buildDir).TrimEnd('\')
    $tempRoot = [System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\')
    $underRepo = $buildDir.StartsWith($repo + '\', [System.StringComparison]::OrdinalIgnoreCase)
    $underTemp = $buildDir.StartsWith($tempRoot + '\', [System.StringComparison]::OrdinalIgnoreCase)
    if ($buildDir -eq '' -or $buildDir -eq $repo -or $buildDir -eq $driveRoot -or (-not ($underRepo -or $underTemp))) {
        Write-Host "Refusing to clean unsafe BuildDir '$buildDir'. Use a directory inside '$repo\build' or %TEMP%."
        exit 2
    }
    if (Test-Path -LiteralPath $buildDir) {
        Write-Host "Cleaning build directory: $buildDir"
        Remove-Item -LiteralPath $buildDir -Recurse -Force
    }
}

$logDir = Join-Path $buildDir 'logs'
New-Item -ItemType Directory -Force -Path $buildDir, $logDir | Out-Null
$transcriptPath = Join-Path $logDir 'build_windows.log'
$transcriptStarted = $false
try {
    Start-Transcript -Path $transcriptPath -Force | Out-Null
    $transcriptStarted = $true
} catch {
    Write-Host "WARNING: could not start transcript: $($_.Exception.Message)"
}

$failure = $null
try {
    Write-Host "============================================================"
    Write-Host "CSE Windows x64 build - $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
    Write-Host "Repo: $repo"
    Write-Host "Build directory: $buildDir"
    Write-Host "Configuration: $Configuration"
    Write-Host "============================================================"

    # ---- locate Visual Studio + bundled CMake -----------------------------------
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { throw "vswhere.exe not found: $vswhere (Visual Studio 2022 with C++ build tools required)" }
    $vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1)
    if ([string]::IsNullOrWhiteSpace($vsPath)) { throw "No Visual Studio installation with MSVC x64 build tools was found by vswhere" }
    $vsPath = $vsPath.Trim()
    $cmake = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (-not (Test-Path -LiteralPath $cmake)) {
        $cmakeCmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
        if ($null -eq $cmakeCmd) { throw "cmake.exe was not found (looked for the Visual Studio bundled CMake and PATH)" }
        $cmake = $cmakeCmd.Source
    }
    Write-Host "Visual Studio: $vsPath"
    Write-Host "CMake: $cmake"

    # ---- configure ---------------------------------------------------------------
    $configureArgs = @(
        '-S', $repo,
        '-B', $buildDir,
        '-G', 'Visual Studio 17 2022',
        '-A', 'x64',
        # The CSE desktop demo is a software-rendered Win32 target: cse_demo/cse_win
        # are only created when PLATFORM=Win32 (engine\CMakeLists.txt).  The raylib
        # layer uses its "Software" OpenGL version as a pure presentation/input shell.
        '-DPLATFORM=Win32',
        '-DOPENGL_VERSION=Software',
        '-DBUILD_SHARED_LIBS=OFF',
        '-DBUILD_CSE_ENGINE=ON',
        '-DBUILD_EXAMPLES=OFF'
    )
    $configureLog = Join-Path $logDir 'cmake_configure.log'
    if (Test-Path -LiteralPath $configureLog) { Remove-Item -LiteralPath $configureLog -Force }
    Invoke-NativeLogged -Label 'CMake configure (Visual Studio 17 2022, x64)' -LogPath $configureLog -FilePath $cmake -Arguments $configureArgs

    # ---- build -------------------------------------------------------------------
    $testsConfigured = Test-Path -LiteralPath (Join-Path $repo 'engine\tests\CMakeLists.txt')
    $buildArgs = @('--build', $buildDir, '--config', $Configuration)
    if ($BuildTests) {
        if ($testsConfigured) {
            Write-Host "==> -BuildTests: building all configured targets (cse_demo + engine tests)"
        } else {
            Write-Host "==> -BuildTests: engine\tests\CMakeLists.txt not present; building cse_demo only"
            $buildArgs += @('--target', 'cse_demo')
        }
    } else {
        Write-Host "==> Building target cse_demo only (tests are not part of this script run)"
        $buildArgs += @('--target', 'cse_demo')
    }
    # Work around MSBuild TRK0002 ("could not find file ... track ...") on this host.
    $buildArgs += @('--', '/p:TrackFileAccess=false')
    $buildLog = Join-Path $logDir 'msbuild_build.log'
    if (Test-Path -LiteralPath $buildLog) { Remove-Item -LiteralPath $buildLog -Force }
    Invoke-NativeLogged -Label "CMake build (cse_demo, $Configuration)" -LogPath $buildLog -FilePath $cmake -Arguments $buildArgs

    # ---- locate and stage deliverables ------------------------------------------
    $exe = Join-Path $buildDir "engine\$Configuration\cse_demo.exe"
    if (-not (Test-Path -LiteralPath $exe)) {
        $found = Get-ChildItem -LiteralPath $buildDir -Recurse -Filter 'cse_demo.exe' -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($null -eq $found) { throw "Build finished but cse_demo.exe was not found under $buildDir" }
        $exe = $found.FullName
    }

    $distDir = Join-Path $repo 'dist\windows'
    $distExe = Join-Path $distDir 'cse_demo.exe'
    $distResources = Join-Path $distDir 'resources'
    New-Item -ItemType Directory -Force -Path $distDir | Out-Null
    Copy-Item -LiteralPath $exe -Destination $distExe -Force

    if (Test-Path -LiteralPath $distResources) { Remove-Item -LiteralPath $distResources -Recurse -Force }
    $roboArgs = @((Join-Path $repo 'resources'), $distResources, '/MIR', '/R:2', '/W:2', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/NC', '/NS')
    & robocopy.exe @roboArgs | Out-Null
    $rc = $LASTEXITCODE
    if ($rc -ge 8) { throw "robocopy failed to stage resources into $distResources (exit code $rc)" }

    if (-not (Test-Path -LiteralPath $distExe)) { throw "Failed to stage $distExe" }
    if (-not (Test-Path -LiteralPath (Join-Path $distResources 'data\demo_scene.json'))) { throw "Staged resources are incomplete: missing $distResources\data\demo_scene.json" }
    $exeItem = Get-Item -LiteralPath $distExe
    $exeHash = (Get-FileHash -LiteralPath $distExe -Algorithm SHA256).Hash.ToLower()
    $resourceFiles = @(Get-ChildItem -LiteralPath $distResources -Recurse -File)
    $builtAt = $exeItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')

    Write-Host ''
    Write-Host "============================================================"
    Write-Host "Windows build COMPLETE"
    Write-Host ("  EXE:            {0}" -f $distExe)
    Write-Host ("  EXE size:       {0} bytes ({1:N2} MiB)" -f $exeItem.Length, ($exeItem.Length / 1MB))
    Write-Host ("  EXE SHA-256:    {0}" -f $exeHash)
    Write-Host ("  EXE built:      {0}" -f $builtAt)
    Write-Host ("  Resources:      {0} files staged at {1}" -f $resourceFiles.Count, $distResources)
    Write-Host ("  Build dir:      {0}" -f $buildDir)
    Write-Host ("  Logs:           {0}" -f $logDir)
    Write-Host "  Note: build + staging only; run the demo / self-tests / acceptance via the project's own scripts."
    Write-Host "============================================================"
} catch {
    $failure = $_
    Write-Host ''
    Write-Host "============================================================"
    Write-Host "WINDOWS BUILD FAILED: $($_.Exception.Message)"
    Write-Host "============================================================"
} finally {
    if ($transcriptStarted) {
        try { Stop-Transcript | Out-Null } catch { }
    }
}

if ($null -ne $failure) { exit 1 }
exit 0
