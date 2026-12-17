#requires -Version 5.1
<#
.SYNOPSIS
    Build the CSE Android arm64-v8a native library and package the signed debug APK.

.DESCRIPTION
    Reproducible host-side Android build for the CSE demo.

    The repository path contains non-ASCII characters, which makes CMake / Ninja /
    NMake / the Android toolchain hang or crash.  This script therefore mirrors the
    source tree and the Android NDK into an ASCII staging directory
    (default: %TEMP%\cse-android), imports the Visual Studio x64 environment
    (vcvars64.bat) and configures the project with the Visual Studio bundled CMake
    using the "NMake Makefiles" generator and the NDK r28c CMake toolchain.
    It builds the cse_main target (engine\libmain.so) and then runs
    tools\cse_android_package.py, which compiles resources, runs javac + d8,
    assembles the APK (classes.dex + only lib/arm64-v8a/libmain.so), zipaligns it,
    signs it with v2 + v3 (debug key, v1 disabled) and performs host-side static
    validation.  The APK and the validation report are copied back into the repo.

    The output is a debug-signed, host-validated APK.  This script does NOT install
    or run it on a phone/emulator; device_runtime_tested is false and the Redmi
    K90 Ultra (K90) physical-device run remains a manual check.

.PARAMETER Clean
    Remove only the staging build/package directories (staging\build, staging\apkwork,
    staging\out, staging\logs) before building.  The NDK/source mirrors and the
    persistent keystore are kept.  Safe to combine with a fresh run.

.PARAMETER SkipBuild
    Reuse an already-built staging\build\engine\libmain.so and only re-run packaging
    and validation.  The source mirror is still refreshed, and the packager fails if
    any native source is newer than libmain.so (stale library guard).

.PARAMETER StagingRoot
    ASCII staging directory.  Default: <TEMP>\cse-android.  Must be ASCII.

.PARAMETER NdkPath
    Android NDK root.  Default: <repo>\.tools\android-ndk.  If that directory is
    missing, the official NDK r28c archive is downloaded with Python urllib from
    https://dl.google.com/android/repository/android-ndk-r28c-windows.zip into
    <repo>\.tools\downloads and extracted to <repo>\.tools\android-ndk.

.PARAMETER SdkPath
    Android SDK root.  Default: $env:ANDROID_HOME, else C:\Android\android-sdk.

.PARAMETER JdkPath
    JDK 17 root.  Default: $env:JAVA_HOME, else C:\Android\jdk-17.

.PARAMETER BuildToolsVersion
    Android build-tools version, default 35.0.0.

.PARAMETER Platform
    Android SDK platform (android.jar) used by aapt2/javac, default android-35.
    (The NDK native compile API level is fixed at android-29, matching minSdk 29.)

.PARAMETER KeystorePath
    Persistent debug keystore.  Default: <repo>\build\android-signing\debug.keystore.
    It is created with keytool if missing (alias androiddebugkey, store/key password
    "android", PKCS12) so debug builds keep a stable signing identity.

.PARAMETER ApkOutput
    Final APK path.  Default: <repo>\dist\cse-demo-android-arm64-v8a.apk.

.PARAMETER ReportOutput
    Final validation report path.  Default: <repo>\reports\android_apk_validation.json.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_android.ps1 -Clean

.EXAMPLE
    pwsh -File scripts\build_android.ps1 -SkipBuild
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$SkipBuild,
    [string]$StagingRoot = '',
    [string]$NdkPath = '',
    [string]$SdkPath = '',
    [string]$JdkPath = '',
    [string]$BuildToolsVersion = '35.0.0',
    [string]$Platform = 'android-35',
    [string]$KeystorePath = '',
    [string]$ApkOutput = '',
    [string]$ReportOutput = ''
)

$ErrorActionPreference = 'Stop'

$NDK_DOWNLOAD_URL = 'https://dl.google.com/android/repository/android-ndk-r28c-windows.zip'
$NATIVE_ANDROID_PLATFORM = 'android-29'

# --------------------------------------------------------------------------- helpers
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

function Resolve-RepoPath {
    param([string]$Value, [string]$DefaultRelative, [string]$BaseDir)
    if ([string]::IsNullOrWhiteSpace($Value)) { $Value = $DefaultRelative }
    if ([System.IO.Path]::IsPathRooted($Value)) { return [System.IO.Path]::GetFullPath($Value) }
    return [System.IO.Path]::GetFullPath((Join-Path $BaseDir $Value))
}

function Get-NdkSource {
    param([string]$RepoRoot, [string]$PythonExe)
    $ndkRoot = Join-Path $RepoRoot '.tools\android-ndk'
    $required = @(
        'source.properties',
        'build\cmake\android.toolchain.cmake',
        'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe',
        'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe',
        'sources\android\native_app_glue\android_native_app_glue.c'
    )
    $missing = @()
    foreach ($rel in $required) {
        if (-not (Test-Path -LiteralPath (Join-Path $ndkRoot $rel))) { $missing += $rel }
    }
    if ($missing.Count -eq 0) { return $ndkRoot }
    if (Test-Path -LiteralPath $ndkRoot) {
        throw "Existing NDK at $ndkRoot is incomplete (missing: $($missing -join ', ')). Refusing to overwrite it; repair or remove it manually."
    }

    Write-Host "Android NDK r28c was not found at $ndkRoot. Downloading the official archive..."
    $toolsDir = Join-Path $RepoRoot '.tools'
    $downloads = Join-Path $toolsDir 'downloads'
    $zip = Join-Path $downloads 'android-ndk-r28c-windows.zip'
    New-Item -ItemType Directory -Force -Path $downloads | Out-Null

    $needDownload = $true
    if (Test-Path -LiteralPath $zip) {
        $zipLen = (Get-Item -LiteralPath $zip).Length
        & $PythonExe -c "import sys, zipfile; sys.exit(0 if zipfile.is_zipfile(sys.argv[1]) else 1)" $zip | Out-Null
        if ($LASTEXITCODE -eq 0 -and $zipLen -gt 700000000) {
            Write-Host "Reusing cached NDK archive: $zip ($zipLen bytes)"
            $needDownload = $false
        }
    }
    if ($needDownload) {
        $downloadCode = @'
import os, sys, urllib.request
url, dest = sys.argv[1], sys.argv[2]
tmp = dest + ".part"
req = urllib.request.Request(url, headers={"User-Agent": "cse-build-android/1.0"})
with urllib.request.urlopen(req, timeout=180) as resp, open(tmp, "wb") as f:
    total = int(resp.headers.get("Content-Length") or 0)
    done = 0
    while True:
        chunk = resp.read(1048576)
        if not chunk:
            break
        f.write(chunk)
        done += len(chunk)
        if total:
            sys.stdout.write("\r  NDK download: %.1f / %.1f MiB (%d%%)" % (done / 1048576.0, total / 1048576.0, done * 100 // total))
            sys.stdout.flush()
if total and done != total:
    raise SystemExit("incomplete download: %d of %d bytes" % (done, total))
os.replace(tmp, dest)
print()
'@
        Write-Host "Downloading $NDK_DOWNLOAD_URL"
        & $PythonExe -c $downloadCode $NDK_DOWNLOAD_URL $zip
        if ($LASTEXITCODE -ne 0) { throw "Failed to download Android NDK r28c from $NDK_DOWNLOAD_URL" }
    }

    $extractRoot = Join-Path $toolsDir '_ndk_extract'
    if (Test-Path -LiteralPath $extractRoot) {
        $resolvedExtract = [System.IO.Path]::GetFullPath($extractRoot)
        if (-not $resolvedExtract.StartsWith(([System.IO.Path]::GetFullPath($toolsDir)).TrimEnd('\') + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing to clean unexpected path: $resolvedExtract"
        }
        Remove-Item -LiteralPath $resolvedExtract -Recurse -Force
    }
    $extractCode = @'
import sys, zipfile
zip_path, dest = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(zip_path) as z:
    z.extractall(dest)
'@
    Write-Host "Extracting NDK r28c to $extractRoot (this can take a minute)..."
    & $PythonExe -c $extractCode $zip $extractRoot
    if ($LASTEXITCODE -ne 0) { throw "Failed to extract NDK archive $zip" }
    $extracted = Join-Path $extractRoot 'android-ndk-r28c'
    if (-not (Test-Path -LiteralPath (Join-Path $extracted 'source.properties'))) {
        throw "Unexpected NDK archive layout: $extracted\source.properties not found"
    }
    Move-Item -LiteralPath $extracted -Destination $ndkRoot
    Remove-Item -LiteralPath $extractRoot -Recurse -Force

    $missing = @()
    foreach ($rel in $required) {
        if (-not (Test-Path -LiteralPath (Join-Path $ndkRoot $rel))) { $missing += $rel }
    }
    if ($missing.Count -ne 0) { throw "Extracted NDK is incomplete (missing: $($missing -join ', '))" }
    Write-Host "Android NDK r28c installed at $ndkRoot"
    return $ndkRoot
}

function Sync-NdkMirror {
    param([string]$SourceNdk, [string]$Destination, [string]$StagingDir)
    $prop = Join-Path $SourceNdk 'source.properties'
    $revision = ''
    foreach ($line in (Get-Content -LiteralPath $prop)) {
        if ($line -match '^\s*Pkg\.Revision\s*=\s*(\S+)') { $revision = $Matches[1]; break }
    }
    $propHash = (Get-FileHash -LiteralPath $prop -Algorithm SHA256).Hash
    $stampPath = Join-Path $StagingDir '.ndk-mirror.stamp'
    $desired = "$revision|$propHash"
    $needCopy = $true
    if ((Test-Path -LiteralPath (Join-Path $Destination 'source.properties')) -and
        (Test-Path -LiteralPath (Join-Path $Destination 'build\cmake\android.toolchain.cmake')) -and
        (Test-Path -LiteralPath $stampPath)) {
        $existing = (Get-Content -LiteralPath $stampPath -Raw).Trim()
        if ($existing -eq $desired) { $needCopy = $false }
    }
    if ($needCopy) {
        Write-Host "Mirroring Android NDK $revision to ASCII staging: $Destination"
        New-Item -ItemType Directory -Force -Path $Destination | Out-Null
        $roboArgs = @($SourceNdk, $Destination, '/MIR', '/MT:16', '/R:2', '/W:2', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/NC', '/NS')
        & robocopy.exe @roboArgs | Out-Null
        $rc = $LASTEXITCODE
        if ($rc -ge 8) { throw "robocopy failed to mirror the Android NDK (exit code $rc)" }
        $required = @(
            'build\cmake\android.toolchain.cmake',
            'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe',
            'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe',
            'sources\android\native_app_glue\android_native_app_glue.c'
        )
        foreach ($rel in $required) {
            if (-not (Test-Path -LiteralPath (Join-Path $Destination $rel))) { throw "NDK mirror is missing $rel" }
        }
        Set-Content -LiteralPath $stampPath -Value $desired -Encoding ASCII
    } else {
        Write-Host "Reusing ASCII NDK mirror: $Destination"
    }
    return $Destination
}

function Sync-SourceMirror {
    param([string]$RepoRoot, [string]$Destination)
    Write-Host "Mirroring source tree to ASCII staging: $Destination"
    $excludeDirs = @('.git', '.tools', 'build', 'dist', 'reports', 'saves', 'examples', 'projects', 'logo', '.github', 'tools', 'docs', 'node_modules')
    $excludePaths = @((Join-Path $RepoRoot 'engine\tests'), (Join-Path $RepoRoot 'engine\build'))
    $roboArgs = @($RepoRoot, $Destination, '/MIR', '/XD') + $excludeDirs + $excludePaths + @('/XF', '*.pdb', '*.exe', '*.obj', '*.ilk', '*.apk', '*.zip', '/R:2', '/W:2', '/NFL', '/NDL', '/NJH', '/NJS', '/NP', '/NC', '/NS')
    & robocopy.exe @roboArgs | Out-Null
    $rc = $LASTEXITCODE
    if ($rc -ge 8) { throw "robocopy failed to mirror the source tree (exit code $rc)" }
    $required = @('CMakeLists.txt', 'CMakeOptions.txt', 'cmake', 'src', 'engine\CMakeLists.txt', 'engine\src', 'android\AndroidManifest.xml', 'resources')
    foreach ($rel in $required) {
        if (-not (Test-Path -LiteralPath (Join-Path $Destination $rel))) { throw "Source mirror is missing $rel" }
    }
    if (Test-Path -LiteralPath (Join-Path $Destination 'engine\tests')) {
        throw "Source mirror unexpectedly contains engine\tests (should be excluded from the Android build)"
    }
}

function Import-VcVars {
    param([string]$VcVarsPath, [string]$CaptureDir)
    if (-not (Test-Path -LiteralPath $VcVarsPath)) { throw "vcvars64.bat not found at $VcVarsPath" }
    $captureCmd = Join-Path $CaptureDir 'capture_vcvars.cmd'
    $content = "@echo off`r`ncall `"$VcVarsPath`" >nul 2>&1`r`nif errorlevel 1 exit /b 1`r`nset`r`n"
    Set-Content -LiteralPath $captureCmd -Value $content -Encoding ASCII
    $lines = & cmd.exe /d /c $captureCmd
    if ($LASTEXITCODE -ne 0) { throw "vcvars64.bat failed to initialise the Visual Studio x64 environment" }
    foreach ($line in $lines) {
        $idx = $line.IndexOf('=')
        if ($idx -le 0) { continue }
        $name = $line.Substring(0, $idx)
        $value = $line.Substring($idx + 1)
        [Environment]::SetEnvironmentVariable($name, $value, 'Process')
    }
    if (-not (Get-Command nmake.exe -ErrorAction SilentlyContinue)) { throw "nmake.exe is not on PATH after importing vcvars64.bat" }
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { throw "cl.exe is not on PATH after importing vcvars64.bat" }
}

# --------------------------------------------------------------------------- main
$scriptDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($scriptDir)) { $scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path }
$repo = [System.IO.Path]::GetFullPath((Join-Path $scriptDir '..'))
if ($repo.EndsWith('\')) { $repo = $repo.TrimEnd('\') }

$logDir = Join-Path $repo 'build\android-signing\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$transcriptPath = Join-Path $logDir 'build_android.log'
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
    Write-Host "CSE Android arm64-v8a build - $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
    Write-Host "Repo: $repo"
    Write-Host "============================================================"

    # ---- paths -----------------------------------------------------------------
    if ([string]::IsNullOrWhiteSpace($StagingRoot)) {
        $tempBase = $env:TEMP
        if ([string]::IsNullOrWhiteSpace($tempBase)) { $tempBase = [System.IO.Path]::GetTempPath() }
        $staging = [System.IO.Path]::GetFullPath((Join-Path $tempBase 'cse-android'))
    } else {
        $staging = Resolve-RepoPath -Value $StagingRoot -DefaultRelative '' -BaseDir $repo
    }
    if ($staging.EndsWith('\')) { $staging = $staging.TrimEnd('\') }
    if ($staging -notmatch '^[\x20-\x7E]+$') {
        throw "StagingRoot must be an ASCII path because CMake/Ninja/NMake/toolchain choke on non-ASCII paths: $staging"
    }
    $driveRoot = [System.IO.Path]::GetPathRoot($staging).TrimEnd('\')
    if ($staging -eq $repo -or $staging -eq $driveRoot -or $repo.StartsWith($staging + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Unsafe StagingRoot: $staging"
    }

    $sourceMirror = Join-Path $staging 'src'
    $ndkMirror = Join-Path $staging 'android-ndk-r28c'
    $buildDir = Join-Path $staging 'build'
    $apkWork = Join-Path $staging 'apkwork'
    $outDir = Join-Path $staging 'out'
    $stageLogs = Join-Path $staging 'logs'

    $apkOut = Resolve-RepoPath -Value $ApkOutput -DefaultRelative 'dist\cse-demo-android-arm64-v8a.apk' -BaseDir $repo
    $reportOut = Resolve-RepoPath -Value $ReportOutput -DefaultRelative 'reports\android_apk_validation.json' -BaseDir $repo
    $keystore = Resolve-RepoPath -Value $KeystorePath -DefaultRelative 'build\android-signing\debug.keystore' -BaseDir $repo

    if ([string]::IsNullOrWhiteSpace($SdkPath)) {
        if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_HOME)) { $SdkPath = $env:ANDROID_HOME } else { $SdkPath = 'C:\Android\android-sdk' }
    }
    if ([string]::IsNullOrWhiteSpace($JdkPath)) {
        if (-not [string]::IsNullOrWhiteSpace($env:JAVA_HOME)) { $JdkPath = $env:JAVA_HOME } else { $JdkPath = 'C:\Android\jdk-17' }
    }
    $sdk = [System.IO.Path]::GetFullPath($SdkPath.Trim())
    $jdk = [System.IO.Path]::GetFullPath($JdkPath.Trim())
    $btDir = Join-Path $sdk "build-tools\$BuildToolsVersion"
    $androidJar = Join-Path $sdk "platforms\$Platform\android.jar"

    Write-Host "Staging: $staging"
    Write-Host "SDK: $sdk (build-tools $BuildToolsVersion, platform $Platform)"
    Write-Host "JDK: $jdk"
    Write-Host "Keystore: $keystore"
    Write-Host "APK output: $apkOut"
    Write-Host "Report output: $reportOut"

    # ---- toolchain preflight ----------------------------------------------------
    $pythonCmd = Get-Command python.exe -ErrorAction SilentlyContinue
    if ($null -eq $pythonCmd) { $pythonCmd = Get-Command python -ErrorAction SilentlyContinue }
    if ($null -eq $pythonCmd) { throw "Python 3 was not found on PATH (needed for tools\cse_android_package.py)" }
    $pythonExe = $pythonCmd.Source

    foreach ($rel in @('aapt2.exe', 'aapt.exe', 'zipalign.exe', 'lib\apksigner.jar', 'lib\d8.jar')) {
        if (-not (Test-Path -LiteralPath (Join-Path $btDir $rel))) { throw "Android build-tools $BuildToolsVersion is incomplete: missing $btDir\$rel" }
    }
    if (-not (Test-Path -LiteralPath $androidJar)) { throw "Android SDK platform jar not found: $androidJar" }
    foreach ($rel in @('bin\java.exe', 'bin\javac.exe', 'bin\keytool.exe')) {
        if (-not (Test-Path -LiteralPath (Join-Path $jdk $rel))) { throw "JDK is incomplete: missing $jdk\$rel" }
    }
    $packageScript = Join-Path $repo 'tools\cse_android_package.py'
    if (-not (Test-Path -LiteralPath $packageScript)) { throw "Packaging script not found: $packageScript" }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { throw "vswhere.exe not found: $vswhere (Visual Studio 2022 Build Tools required)" }
    $vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1)
    if ([string]::IsNullOrWhiteSpace($vsPath)) { throw "No Visual Studio installation with MSVC x64 build tools was found by vswhere" }
    $vsPath = $vsPath.Trim()
    $cmake = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (-not (Test-Path -LiteralPath $cmake)) {
        $cmakeCmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
        if ($null -eq $cmakeCmd) { throw "cmake.exe was not found (looked for the Visual Studio bundled CMake and PATH)" }
        $cmake = $cmakeCmd.Source
    }
    $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path -LiteralPath $vcvars)) { throw "vcvars64.bat not found: $vcvars" }
    Write-Host "Visual Studio: $vsPath"
    Write-Host "CMake: $cmake"
    Write-Host "Python: $pythonExe"

    # ---- clean staging build/package dirs only ----------------------------------
    if ($Clean) {
        foreach ($dir in @($buildDir, $apkWork, $outDir, $stageLogs)) {
            $full = [System.IO.Path]::GetFullPath($dir)
            if (-not $full.StartsWith($staging + '\', [System.StringComparison]::OrdinalIgnoreCase)) { throw "Refusing to clean path outside staging: $full" }
            if (Test-Path -LiteralPath $full) {
                Write-Host "Cleaning $full"
                Remove-Item -LiteralPath $full -Recurse -Force
            }
        }
    }
    New-Item -ItemType Directory -Force -Path $staging, $stageLogs | Out-Null

    # ---- locate (or download) NDK, mirror it + source into ASCII staging --------
    if (-not [string]::IsNullOrWhiteSpace($NdkPath)) {
        $ndkSource = Resolve-RepoPath -Value $NdkPath -DefaultRelative '' -BaseDir $repo
        foreach ($rel in @('source.properties', 'build\cmake\android.toolchain.cmake', 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe')) {
            if (-not (Test-Path -LiteralPath (Join-Path $ndkSource $rel))) { throw "NdkPath is incomplete: missing $ndkSource\$rel" }
        }
    } else {
        $ndkSource = Get-NdkSource -RepoRoot $repo -PythonExe $pythonExe
    }
    Sync-NdkMirror -SourceNdk $ndkSource -Destination $ndkMirror -StagingDir $staging | Out-Null
    Sync-SourceMirror -RepoRoot $repo -Destination $sourceMirror

    # ---- persistent debug keystore ----------------------------------------------
    if (-not (Test-Path -LiteralPath $keystore)) {
        $keytool = Join-Path $jdk 'bin\keytool.exe'
        $ksParent = Split-Path -Parent $keystore
        if (-not [string]::IsNullOrWhiteSpace($ksParent)) { New-Item -ItemType Directory -Force -Path $ksParent | Out-Null }
        Write-Host "Generating persistent debug keystore: $keystore"
        & $keytool -genkeypair -v -keystore $keystore -storetype PKCS12 -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -storepass android -keypass android -dname 'CN=CSE Debug, O=CloudOcean, C=CN' -noprompt
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $keystore)) { throw "keytool failed to generate the debug keystore at $keystore" }
    } else {
        Write-Host "Reusing persistent debug keystore (alias androiddebugkey): $keystore"
    }

    # ---- build libmain.so (NMake Makefiles + NDK r28c toolchain) ----------------
    $lib = Join-Path $buildDir 'engine\libmain.so'
    if ($SkipBuild) {
        if (-not (Test-Path -LiteralPath $lib)) { throw "-SkipBuild was requested but $lib does not exist; run without -SkipBuild first" }
        Write-Host "==> -SkipBuild: reusing existing $lib"
    } else {
        Write-Host "==> Importing Visual Studio x64 environment from $vcvars"
        Import-VcVars -VcVarsPath $vcvars -CaptureDir $stageLogs

        $toolchainFile = Join-Path $ndkMirror 'build\cmake\android.toolchain.cmake'
        $configureArgs = @(
            '-S', $sourceMirror,
            '-B', $buildDir,
            '-G', 'NMake Makefiles',
            "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile",
            '-DANDROID_ABI=arm64-v8a',
            "-DANDROID_PLATFORM=$NATIVE_ANDROID_PLATFORM",
            '-DCMAKE_BUILD_TYPE=Release',
            # raylib must be told this is its Android GLES 2.0 target; otherwise it
            # falls back to PLATFORM=Desktop (GLFW/X11) and configure fails looking
            # for X11.  These mirror the previously proven Android cache values.
            '-DPLATFORM=Android',
            '-DOPENGL_VERSION=ES 2.0',
            '-DBUILD_SHARED_LIBS=OFF',
            '-DBUILD_CSE_ENGINE=ON',
            '-DBUILD_EXAMPLES=OFF',
            '-DCMAKE_MAKE_PROGRAM=nmake'
        )
        $configureLog = Join-Path $stageLogs 'cmake_configure.log'
        if (Test-Path -LiteralPath $configureLog) { Remove-Item -LiteralPath $configureLog -Force }
        Invoke-NativeLogged -Label 'CMake configure (NMake Makefiles, NDK r28c arm64-v8a, android-29, Release)' `
            -LogPath $configureLog -FilePath $cmake -Arguments $configureArgs

        $buildLog = Join-Path $stageLogs 'cmake_build.log'
        if (Test-Path -LiteralPath $buildLog) { Remove-Item -LiteralPath $buildLog -Force }
        Invoke-NativeLogged -Label 'CMake build target cse_main (libmain.so)' `
            -LogPath $buildLog -FilePath $cmake -Arguments @('--build', $buildDir, '--target', 'cse_main')

        if (-not (Test-Path -LiteralPath $lib)) {
            $found = Get-ChildItem -LiteralPath $buildDir -Recurse -Filter 'libmain.so' -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
            if ($null -eq $found) { throw "cse_main build finished but libmain.so was not found under $buildDir" }
            $lib = $found.FullName
        }
    }
    if (-not (Test-Path -LiteralPath $lib)) { throw "libmain.so not found: $lib" }
    $libItem = Get-Item -LiteralPath $lib
    Write-Host ("libmain.so: {0} ({1} bytes, sha256={2})" -f $libItem.FullName, $libItem.Length, (Get-FileHash -LiteralPath $lib -Algorithm SHA256).Hash.ToLower())

    # ---- package + sign + validate ----------------------------------------------
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $stageOutApk = Join-Path $outDir ([System.IO.Path]::GetFileName($apkOut))
    $stageReport = Join-Path $outDir 'android_apk_validation.json'
    $packageArgs = @(
        $packageScript,
        '--source', $sourceMirror,
        '--library', $lib,
        '--work-dir', $apkWork,
        '--sdk', $sdk,
        '--jdk', $jdk,
        '--build-tools', $BuildToolsVersion,
        '--platform', $Platform,
        '--ndk', $ndkMirror,
        '--keystore', $keystore,
        '--out', $stageOutApk,
        '--report', $stageReport
    )
    $packageLog = Join-Path $stageLogs 'package.log'
    if (Test-Path -LiteralPath $packageLog) { Remove-Item -LiteralPath $packageLog -Force }
    Invoke-NativeLogged -Label 'Package, sign and statically validate APK (tools\cse_android_package.py)' `
        -LogPath $packageLog -FilePath $pythonExe -Arguments $packageArgs

    if (-not (Test-Path -LiteralPath $stageOutApk)) { throw "Packager did not produce $stageOutApk" }
    if (-not (Test-Path -LiteralPath $stageReport)) { throw "Packager did not produce $stageReport" }

    # ---- copy deliverables back to the repository -------------------------------
    foreach ($dest in @($apkOut, $reportOut)) {
        $parent = Split-Path -Parent $dest
        if (-not [string]::IsNullOrWhiteSpace($parent)) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
    }
    Copy-Item -LiteralPath $stageOutApk -Destination $apkOut -Force
    Copy-Item -LiteralPath $stageReport -Destination $reportOut -Force

    $finalHash = (Get-FileHash -LiteralPath $apkOut -Algorithm SHA256).Hash.ToLower()
    $stageHash = (Get-FileHash -LiteralPath $stageOutApk -Algorithm SHA256).Hash.ToLower()
    if ($finalHash -ne $stageHash) { throw "APK hash mismatch after copy to $apkOut" }
    $reportJson = Get-Content -LiteralPath $reportOut -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($reportJson.apk_sha256 -ne $finalHash) { throw "Report apk_sha256 does not match the copied APK" }
    if (-not $reportJson.pass) { throw "APK validation report is not PASS" }
    if ($null -eq $reportJson.native_library -or $reportJson.native_library.sha256 -ne (Get-FileHash -LiteralPath $lib -Algorithm SHA256).Hash.ToLower()) {
        throw "Packaged libmain.so does not match the freshly built library"
    }

    $apkItem = Get-Item -LiteralPath $apkOut
    Write-Host ''
    Write-Host "============================================================"
    Write-Host "Android build + package COMPLETE"
    Write-Host ("  APK:              {0}" -f $apkOut)
    Write-Host ("  APK size:         {0} bytes ({1:N2} MiB)" -f $apkItem.Length, ($apkItem.Length / 1MB))
    Write-Host ("  APK SHA-256:      {0}" -f $finalHash)
    Write-Host ("  Report:           {0} ({1}/{2} checks PASS)" -f $reportOut, $reportJson.passed_checks, $reportJson.total_checks)
    Write-Host ("  libmain.so SHA:   {0}" -f $reportJson.native_library.sha256)
    Write-Host ("  cse_app_android.c SHA: {0}" -f $reportJson.native_library.android_app_source_sha256)
    Write-Host ("  Signer cert SHA:  {0}" -f $reportJson.signer_certificate_sha256)
    Write-Host ("  Keystore:         {0} (alias androiddebugkey)" -f $keystore)
    Write-Host ("  Signing schemes:  v2={0}, v3={1}, v1={2}" -f $reportJson.signature_schemes.v2, $reportJson.signature_schemes.v3, $reportJson.signature_schemes.v1)
    Write-Host "  device_runtime_tested=false - NOT installed or run on a K90 phone/emulator; host-side validation only."
    Write-Host ("  Logs:             {0}" -f $stageLogs)
    Write-Host "============================================================"
} catch {
    $failure = $_
    Write-Host ''
    Write-Host "============================================================"
    Write-Host "ANDROID BUILD FAILED: $($_.Exception.Message)"
    Write-Host "============================================================"
} finally {
    if ($transcriptStarted) {
        try { Stop-Transcript | Out-Null } catch { }
    }
}

if ($null -ne $failure) { exit 1 }
exit 0
