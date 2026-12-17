param(
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$Soak,
    [int]$Runs = 3,
    [double]$Seconds = 15.0,
    [double]$Warmup = 3.0,
    [double]$ProfileSeconds = 8.0
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

function Find-CMakeTools {
    $candidates = @(
        "D:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin",
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
    )
    foreach ($dir in $candidates) {
        if ((Test-Path (Join-Path $dir "cmake.exe")) -and (Test-Path (Join-Path $dir "ctest.exe"))) {
            return @{ CMake = (Join-Path $dir "cmake.exe"); CTest = (Join-Path $dir "ctest.exe") }
        }
    }
    $cmake = Get-Command cmake.exe -ErrorAction SilentlyContinue
    $ctest = Get-Command ctest.exe -ErrorAction SilentlyContinue
    if ($cmake -and $ctest) { return @{ CMake = $cmake.Source; CTest = $ctest.Source } }
    throw "cmake.exe / ctest.exe not found. Install Visual Studio C++ Build Tools with CMake components."
}

$tools = Find-CMakeTools
$cmake = $tools.CMake
$ctest = $tools.CTest
$exe = Join-Path $root "build\engine\engine\Release\cse_demo.exe"
$reports = Join-Path $root "reports"
New-Item -ItemType Directory -Force -Path $reports | Out-Null
$started = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
$results = [ordered]@{
    schema = "cse.windows_acceptance.v1"
    started_utc = $started
    host = [ordered]@{
        computer = $env:COMPUTERNAME
        logical_processors = [Environment]::ProcessorCount
    }
    parameters = [ordered]@{ runs = $Runs; seconds = $Seconds; warmup = $Warmup; profile_seconds = $ProfileSeconds; soak = [bool]$Soak }
    build = @{ executed = $false; pass = $true }
    tests = @{ executed = $false; pass = $true; exit_code = 0 }
    selftest = @{ executed = $false; pass = $false; exit_code = 1 }
    profile = @{ executed = $false; pass = $false; exit_code = 1; report = "reports/profile.json" }
    benchmark_runs = @()
    soak = @{ executed = $false; pass = $false; exit_code = 1 }
}
$failures = New-Object System.Collections.Generic.List[string]

# 1) Incremental Release build of the engine demo and tests in build/engine.
if (-not $SkipBuild) {
    $results.build.executed = $true
    # Always re-run configure so newly added test directories/options are picked up.
    & $cmake -S $root -B (Join-Path $root "build\engine") -G "Visual Studio 17 2022" -A x64 `
        -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_CSE_ENGINE=ON *> (Join-Path $reports "acceptance_configure.log")
    $cfgCode = $LASTEXITCODE
    & $cmake --build (Join-Path $root "build\engine") --config Release --target cse_demo -- /m:1 /p:TrackFileAccess=false *> (Join-Path $reports "acceptance_build.log")
    $buildCode = $LASTEXITCODE
    if ((Test-Path (Join-Path $root "engine\tests\CMakeLists.txt")) -and ($cfgCode -eq 0)) {
        & $cmake --build (Join-Path $root "build\engine") --config Release --target cse_tests -- /m:1 /p:TrackFileAccess=false *>> (Join-Path $reports "acceptance_build.log")
        $testBuildCode = $LASTEXITCODE
    } else {
        $testBuildCode = 0
    }
    if ($cfgCode -ne 0 -or $buildCode -ne 0 -or $testBuildCode -ne 0) {
        $results.build.pass = $false
        $failures.Add("build")
        Write-Host "BUILD FAILED (see reports/acceptance_configure.log / reports/acceptance_build.log)"
    }
}
if (-not (Test-Path $exe)) {
    Write-Error "cse_demo.exe not found at $exe"
    exit 2
}

# 2) CTest automation suite (when engine/tests has been configured into build/engine).
if (-not $SkipTests -and (Test-Path (Join-Path $root "engine\tests\CMakeLists.txt"))) {
    $results.tests.executed = $true
    $listOutput = & $ctest --test-dir (Join-Path $root "build\engine") -C Release -N 2>&1 | Out-String
    $registered = 0
    if ($listOutput -match "Total Tests:\s*(\d+)") { $registered = [int]$Matches[1] }
    $results.tests.registered = $registered
    if ($registered -lt 1) {
        $results.tests.pass = $false
        $results.tests.exit_code = 1
        $failures.Add("ctest_not_registered")
        Write-Host "CTEST: FAIL (no tests registered in build/engine)"
        Set-Content -Encoding UTF8 (Join-Path $reports "ctest.txt") $listOutput
    } else {
    & $ctest --test-dir (Join-Path $root "build\engine") -C Release --output-on-failure *> (Join-Path $reports "ctest.txt")
    $results.tests.exit_code = $LASTEXITCODE
        $results.tests.pass = ($LASTEXITCODE -eq 0)
    if (-not $results.tests.pass) { $failures.Add("ctest") }
    Write-Host ("CTEST: " + $(if ($results.tests.pass) { "PASS" } else { "FAIL" }))
    }
}

# 3) In-app self-test with real window/audio/presentation and result-page screenshot.
& $exe --selftest --resources resources --report (Join-Path $reports "selftest.json") --screenshot (Join-Path $reports "selftest.png") *> (Join-Path $reports "selftest_console.txt")
$results.selftest.executed = $true
$results.selftest.exit_code = $LASTEXITCODE
if (Test-Path (Join-Path $reports "selftest.json")) {
    $sel = Get-Content -Raw -Encoding UTF8 (Join-Path $reports "selftest.json") | ConvertFrom-Json
    $results.selftest.pass = ($LASTEXITCODE -eq 0 -and [bool]$sel.pass)
    $results.selftest.passed_checks = $sel.passed
    $results.selftest.total_checks = $sel.total
} else {
    $results.selftest.pass = $false
}
if (-not $results.selftest.pass) { $failures.Add("selftest") }
Write-Host ("SELFTEST: " + $(if ($results.selftest.pass) { "PASS" } else { "FAIL" }))

# 4) Instrumented profile run (not used as a pass/fail performance gate; report is informational).
& $exe --benchmark --seconds $ProfileSeconds --warmup 2 --label "win32-profile-instrumental" --resources resources `
    --report (Join-Path $reports "profile.json") --screenshot (Join-Path $reports "profile.png") --profile --no-thresholds *> (Join-Path $reports "profile.txt")
$results.profile.executed = $true
$results.profile.exit_code = $LASTEXITCODE
$results.profile.pass = ($LASTEXITCODE -eq 0 -and (Test-Path (Join-Path $reports "profile.json")))
Write-Host ("PROFILE: " + $(if ($results.profile.pass) { "captured" } else { "FAILED" }))

function Read-BenchmarkReport([string]$path) {
    $r = Get-Content -Raw -Encoding UTF8 $path | ConvertFrom-Json
    return [ordered]@{
        label = $r.label
        average_fps = $r.metrics.average_fps
        worst_one_second_fps = $r.metrics.worst_one_second_fps
        p95_ms = $r.metrics.p95_ms
        p99_ms = $r.metrics.p99_ms
        max_ms = $r.metrics.max_ms
        slow_frame_ratio = $r.metrics.slow_frame_ratio
        slow_frame_count = $r.metrics.slow_frame_count
        frame_count = $r.metrics.frame_count
        elapsed_seconds = $r.metrics.elapsed_seconds
        last_minute_avg_fps = $r.metrics.last_minute_avg_fps
        audio_ready = $r.audio_ready
        music_playing = $r.music_playing
        window_visible = $r.window_visible
        present_failures = $r.present_failures
        steady_memory_growth_mb = $r.process_memory.steady_growth_mb
        has_steady_marker = $r.process_memory.has_steady_marker
        pass = [bool]$r.pass
    }
}

# 5) Formal uncapped benchmark runs. Commands are sequential; no other heavy work should run concurrently.
for ($i = 1; $i -le $Runs; $i++) {
    $reportPath = Join-Path $reports ("benchmark_run{0}.json" -f $i)
    $shotPath = Join-Path $reports ("benchmark_run{0}.png" -f $i)
    $consolePath = Join-Path $reports ("benchmark_run{0}.txt" -f $i)
    & $exe --benchmark --seconds $Seconds --warmup $Warmup --label ("win32-2c4t-960x540-run{0}" -f $i) `
        --resources resources --report $reportPath --screenshot $shotPath *> $consolePath
    $code = $LASTEXITCODE
    if (Test-Path $reportPath) {
        $summary = Read-BenchmarkReport $reportPath
        $summary["run"] = $i
        $summary["exit_code"] = $code
        $results.benchmark_runs += $summary
        if (-not $summary.pass -or $code -ne 0) { $failures.Add("benchmark_run$i") }
        Write-Host ("BENCHMARK run{0}: avg={1:N2} FPS worst1s={2:N0} p95={3:N2} ms slow={4:P3} -> {5}" -f `
            $i, $summary.average_fps, $summary.worst_one_second_fps, $summary.p95_ms, $summary.slow_frame_ratio, $(if ($summary.pass) { "PASS" } else { "FAIL" }))
    } else {
        $results.benchmark_runs += [ordered]@{ run = $i; pass = $false; exit_code = $code }
        $failures.Add("benchmark_run$i")
        Write-Host ("BENCHMARK run{0}: NO REPORT (exit {1})" -f $i, $code)
    }
}

# 6) Optional 30-minute soak with memory stability criterion.
if ($Soak) {
    $results.soak.executed = $true
    Write-Host "SOAK: starting 1800 s measurement (+5 s warmup); avoid all other heavy work on this host..."
    & $exe --benchmark --soak --seconds 1800 --warmup 5 --label "win32-2c4t-960x540-soak30" `
        --resources resources --report (Join-Path $reports "soak_30min.json") --screenshot (Join-Path $reports "soak_30min.png") `
        --csv (Join-Path $reports "soak_30min_frames.csv") *> (Join-Path $reports "soak_30min.txt")
    $soakCode = $LASTEXITCODE
    $results.soak.exit_code = $soakCode
    if (Test-Path (Join-Path $reports "soak_30min.json")) {
        $s = Read-BenchmarkReport (Join-Path $reports "soak_30min.json")
        $results.soak["metrics"] = $s
        $results.soak.pass = ($soakCode -eq 0 -and $s.pass)
    } else {
        $results.soak.pass = $false
    }
    if (-not $results.soak.pass) { $failures.Add("soak_30min") }
    Write-Host ("SOAK: " + $(if ($results.soak.pass) { "PASS" } else { "FAIL" }))
}

$overall = ($failures.Count -eq 0)
$formalComplete = ($overall -and $Runs -ge 3 -and $Seconds -ge 15.0 -and [bool]$Soak -and $results.tests.executed -and -not $SkipTests)
$results["overall_pass_executed_steps"] = $overall
$results["formal_windows_acceptance_complete"] = $formalComplete
$results["failures"] = @($failures)
$results["finished_utc"] = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
$results | ConvertTo-Json -Depth 8 | Set-Content -Encoding UTF8 (Join-Path $reports "acceptance_summary.json")
Write-Host ("WINDOWS ACCEPTANCE: overall=" + $(if ($overall) { "PASS" } else { "FAIL" }) + " formal_complete=" + $formalComplete + " failures=" + ($failures -join ","))
if ($overall) { exit 0 } else { exit 1 }
