# Qassimz Draft - clone/update qassimz-draft-core, build (MSVC + Ninja + vcpkg), run qd-tests on the real GPU.
# Logs: build-windows.log (steps) and qd-tests.log, next to this script. The log is opened per line with
# shared access and retried, so reading it while the build runs never breaks the build.
param([string]$Branch = 'windows-build')
$ErrorActionPreference = 'Continue'
$Root = $PSScriptRoot
# A branch.txt next to this script overrides the default branch (double-click friendly).
$bt = Join-Path $PSScriptRoot 'branch.txt'
if ((Test-Path $bt) -and -not $PSBoundParameters.ContainsKey('Branch')) { $Branch = (Get-Content $bt -Raw).Trim() }
$Log = Join-Path $Root 'build-windows.log'
$Src = Join-Path $Root 'qassimz-draft-core'

function Out-Log([string]$line) {
    for ($i = 0; $i -lt 50; $i++) {
        try {
            $fs = [IO.File]::Open($Log, 'Append', 'Write', 'ReadWrite')
            $sw = New-Object IO.StreamWriter($fs, (New-Object Text.UTF8Encoding($false)))
            $sw.WriteLine($line); $sw.Close(); return
        } catch { Start-Sleep -Milliseconds 100 }
    }
}
function Step([string]$s) { $m = "--- $s  $(Get-Date -Format HH:mm:ss) ---"; Write-Host $m -ForegroundColor Cyan; Out-Log $m }
# Run a command line through cmd, stream its output to the console and the log, return its exit code.
function Run([string]$cmdline) {
    & cmd.exe /d /c "$cmdline 2>&1" | ForEach-Object { Write-Host $_; Out-Log $_ }
    return $LASTEXITCODE
}
function Fail([string]$why) {
    Out-Log "BUILD FAILED: $why  $(Get-Date -Format HH:mm:ss)"
    Write-Host "BUILD FAILED: $why" -ForegroundColor Red
    exit 1
}

Set-Content -Path $Log -Value "=== Qassimz Draft Windows build  $(Get-Date -Format s)  branch $Branch ===" -Encoding utf8

# ---- tools
$env:VCPKG_ROOT = 'E:\vcpkg'
$env:VCPKG_DEFAULT_BINARY_CACHE = 'E:\vcpkg-cache'
$env:VCPKG_DOWNLOADS = 'E:\vcpkg-downloads'
$env:VCPKG_DISABLE_METRICS = '1'
$vk = [Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine')
$cands = @($vk, 'E:\VulkanSDK') + @(Get-ChildItem 'E:\VulkanSDK', 'C:\VulkanSDK' -Directory -ErrorAction SilentlyContinue | ForEach-Object FullName)
$env:VULKAN_SDK = $cands | Where-Object { $_ -and (Test-Path "$_\Bin\glslangValidator.exe") } | Select-Object -First 1
Out-Log "VULKAN_SDK=$env:VULKAN_SDK"
Out-Log "VCPKG_ROOT=$env:VCPKG_ROOT"
if (-not $env:VULKAN_SDK) { Fail 'Vulkan SDK not found' }
$env:PATH = "$env:VULKAN_SDK\Bin;$env:PATH"

# Import the MSVC x64 environment (vcvars64) into this PowerShell process.
$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
& cmd.exe /d /c "`"$vcvars`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
}
# vcvars points VCPKG_ROOT at Visual Studio's own vcpkg; use ours on E:.
$env:VCPKG_ROOT = 'E:\vcpkg'
$env:PATH = "$env:VULKAN_SDK\Bin;$env:PATH"
foreach ($t in 'cl', 'cmake', 'ninja', 'glslangValidator', 'git') {
    $p = (Get-Command $t -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    Out-Log "$t = $p"
    if (-not $p) { Fail "$t not found" }
}

# ---- source. source-folder.txt next to this script moves the clone and its build elsewhere: qcore (merged from
# qassimz-core) refuses to start its isolated decode worker from a path that passes through a junction, link or
# mounted folder (error 2003, a deliberate protection), and C:\ExtraSpace is a whole disk mounted as a folder.
$sf = Join-Path $PSScriptRoot 'source-folder.txt'
if (Test-Path $sf) {
    $want = (Get-Content $sf -Raw).Trim()
    if ($want) { $Src = $want; Out-Log "source folder: $Src (from source-folder.txt)" }
}
$parent = Split-Path $Src
if (-not (Test-Path $parent)) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
if (-not (Test-Path "$Src\.git")) {
    Step 'clone'
    if ((Run "git clone https://github.com/ahmedqassimtv-commits/qassimz-draft-core.git `"$Src`"") -ne 0) { Fail 'git clone' }
}
Set-Location $Src
Step "checkout $Branch"
if ((Run 'git fetch origin') -ne 0) { Fail 'git fetch' }
if ((Run "git checkout $Branch") -ne 0) { Fail "git checkout $Branch" }
# The branch on GitHub is what is tested. A branch that was rebased (force-pushed) cannot be fast-forwarded: with no
# local changes here, the clone is moved to GitHub's branch; with local changes the run stops rather than testing
# old code without a word (it happened with #74: the run built the commit from before the rebase).
if ((Run 'git pull --ff-only') -ne 0) {
    $dirty = & git status --porcelain --untracked-files=no 2>$null
    if ($dirty) { Fail "the branch on GitHub moved (rebased) and this clone has local changes: not tested" }
    if ((Run "git checkout -B $Branch origin/$Branch") -ne 0) { Fail "git checkout -B $Branch origin/$Branch" }
}
$want = (& git rev-parse "origin/$Branch").Trim()
if ((& git rev-parse HEAD).Trim() -ne $want) { Fail "the clone is not at origin/$Branch ($want): not tested" }
Run 'git log --oneline -n 3' | Out-Null

# ---- configure (first run: vcpkg builds the libraries, 40-60 min), build
Step 'configure'
$cache = Join-Path $Src 'build\windows-release\CMakeCache.txt'
if ((Test-Path $cache) -and (Select-String -Path $cache -SimpleMatch 'BuildTools/VC/vcpkg' -Quiet)) { Remove-Item $cache; Out-Log 'removed stale CMakeCache (VS vcpkg)' }
$ninja = (Get-Command ninja).Source
# Qt (for the FilmDraft Pro interface) when install-qt.bat has put it on the machine.
$qt = ''
$qtFile = Join-Path $Root 'qt-path.txt'
if (Test-Path $qtFile) { $qt = (Get-Content $qtFile -Raw).Trim() }
$qtArg = ''
if ($qt -and (Test-Path "$qt\bin\windeployqt.exe")) { $qtArg = " -DCMAKE_PREFIX_PATH=`"$qt`""; Out-Log "Qt: $qt" } else { Out-Log 'Qt: not installed (interface not built)' }
# Adobe After Effects SDK (personal-use experiment): unpacked outside the repository, never committed.
$aeZip = Join-Path $PSScriptRoot 'adobe-sdk\AfterEffectsSDK_27.0.0_win.zip'
$aeRoot = 'E:\QassimzDraft\ae-sdk'
$aeArg = ''
if (Test-Path $aeZip) {
    if (-not (Test-Path "$aeRoot\AfterEffectsSDK\Examples\Headers\AE_Effect.h")) {
        Out-Log "unpacking the After Effects SDK to $aeRoot"
        Expand-Archive -Path $aeZip -DestinationPath $aeRoot -Force
    }
    $aeArg = " -DQD_AE_SDK_DIR=`"$aeRoot\AfterEffectsSDK\Examples`""
    Out-Log "After Effects SDK: $aeRoot"
} else { Out-Log 'After Effects SDK: not found (Adobe effect host not built)' }
# A fresh configure (which rebuilds everything) only when the build has never been configured, the configure
# arguments changed, or a CMake input changed since the last configure; otherwise ninja rebuilds what changed.
$cfgArgs = "-DCMAKE_MAKE_PROGRAM=`"$ninja`"$qtArg$aeArg"
$cfgFile = Join-Path $Root 'last-configure.txt'
$head = (& git rev-parse HEAD).Trim()
$fresh = $true
if ((Test-Path $cache) -and (Test-Path $cfgFile)) {
    $last = Get-Content $cfgFile
    if ($last.Count -ge 2 -and $last[1] -eq $cfgArgs) {
        $cmakeChanged = & git diff --name-only $last[0] $head -- 'CMakeLists.txt' '*/CMakeLists.txt' '*.cmake' 'CMakePresets.json' 'vcpkg.json' 2>$null
        if ($LASTEXITCODE -eq 0 -and -not $cmakeChanged) { $fresh = $false }
    }
}
$freshArg = if ($fresh) { ' --fresh' } else { '' }
Out-Log ("configure: " + $(if ($fresh) { 'fresh (full rebuild)' } else { 'incremental' }))
if ((Run "cmake --preset windows-release$freshArg $cfgArgs") -ne 0) { Fail 'configure' }
Set-Content -Path $cfgFile -Value @($head, $cfgArgs) -Encoding UTF8
Step 'build'
# A program left in the build folder by an earlier branch must not be tested with this branch's libraries (a branch
# from before FilmDraftPro2027 met a newer exe: "entry point qd_account_device_id not found"). The exes are removed
# first, so only what this branch builds is there to test.
foreach ($exe in @('FilmDraftPro2027.exe', 'FilmDraftPro.exe')) {
    $old = Join-Path $Src ('build\windows-release\' + $exe)
    if (Test-Path $old) { Remove-Item $old -Force -ErrorAction SilentlyContinue }
}
if ((Run 'cmake --build --preset windows-release') -ne 0) { Fail 'build' }

# ---- FilmDraft Pro interface: Qt DLLs next to the exe (LGPL: shared libraries), then a picture of the window
# The program sits next to QassimzDraftCore.dll and the FFmpeg DLLs (older branches built it in apps\filmdraft-pro).
$ui = Join-Path $Src 'build\windows-release\FilmDraftPro.exe'
if (-not (Test-Path $ui)) { $ui = Join-Path $Src 'build\windows-release\apps\filmdraft-pro\FilmDraftPro.exe' }
# The program now builds next to the engine. Remove the old copy (built in apps\filmdraft-pro before) so it is never
# opened by mistake, and keep a "FilmDraft Pro" shortcut next to this script pointing at the current build.
$oldUi = Join-Path $Src 'build\windows-release\apps\filmdraft-pro\FilmDraftPro.exe'
if ((Test-Path $oldUi) -and ($ui -ne $oldUi)) { Remove-Item $oldUi -Force -ErrorAction SilentlyContinue; Out-Log "removed old copy $oldUi" }
# FilmDraft Pro 2027 (the interface built from the boards, apps\filmdraft-2027) is the program now: the shortcut and
# every check below open it. The Qt build (FilmDraftPro.exe) is the old interface and is no longer opened.
$newUi = Join-Path $Src 'build\windows-release\FilmDraftPro2027.exe'
$qtUi = $ui
if (Test-Path $newUi) { $ui = $newUi; Out-Log "interface: $ui" } else { Out-Log 'FilmDraftPro2027.exe was not built: the checks use the old interface' }
if (Test-Path $ui) {
    $lnk = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $Root 'FilmDraft Pro.lnk'))
    $lnk.TargetPath = $ui
    $lnk.WorkingDirectory = Split-Path $ui
    $lnk.Save()
    Out-Log "shortcut: FilmDraft Pro.lnk -> $ui"
}
# run-mode.txt next to this script: 'fast' = build + qd-tests only (about 5-7 minutes), for a change that does not
# touch the graphics card, audio, plugins or interface. Anything else, or no file = the full run.
$rm = Join-Path $Root 'run-mode.txt'
$fast = (Test-Path $rm) -and ((Get-Content $rm -Raw) -match 'fast')
if ($fast) { Out-Log 'run-mode.txt: fast run (build + qd-tests only)' }
if (($qtArg -or $ui -eq $newUi) -and (Test-Path $ui) -and -not $fast) {
    Step 'FilmDraft Pro interface'
    if ($qtArg -and (Test-Path $qtUi)) {
        $qml = Join-Path $Src 'apps\filmdraft-pro\qml'
        if ((Run "`"$qt\bin\windeployqt.exe`" --qmldir `"$qml`" --no-translations --release `"$qtUi`"") -ne 0) { Out-Log 'windeployqt failed' }
    }
    $shot = Join-Path $Root 'filmdraft-ui.png'
    if (Test-Path $shot) { Remove-Item $shot }
    $env:FILMDRAFT_SHOT = $shot
    $p = Start-Process -FilePath $ui -PassThru
    if (-not $p.WaitForExit(60000)) { $p.Kill(); Out-Log 'interface did not finish in 60 s' }
    Remove-Item Env:FILMDRAFT_SHOT
    Out-Log "interface exit code $($p.ExitCode), picture: $(Test-Path $shot)"
    $splashShot = Join-Path $Root 'filmdraft-splash.png'
    if (Test-Path $splashShot) { Remove-Item $splashShot }
    $env:FILMDRAFT_SPLASH_SHOT = $splashShot
    $p = Start-Process -FilePath $ui -PassThru
    if (-not $p.WaitForExit(30000)) { $p.Kill(); Out-Log 'start-up screen did not finish in 30 s' }
    Remove-Item Env:FILMDRAFT_SPLASH_SHOT
    Out-Log "start-up screen exit code $($p.ExitCode), picture: $(Test-Path $splashShot)"
}

# plugin-test-only.txt next to this script: build, then only the Adobe plugin test (quick rounds on one plugin).
$qf = Join-Path $Root 'plugin-test-only.txt'
$quick = (Test-Path $qf) -and ((Get-Content $qf -Raw) -match 'quick')
if ($quick) { Out-Log 'plugin-test-only.txt found: the test suites are skipped this run' }
if (-not $quick) {
# ---- tests on the real GPU
Step 'qd-tests'
Set-Location "$Src\build\windows-release"
$testLog = Join-Path $Root 'qd-tests.log'
& .\qd-tests.exe *> $testLog
$rc = $LASTEXITCODE
Out-Log "qd-tests exit code $rc"
Select-String -Path $testLog -Pattern 'checks,' | ForEach-Object { Out-Log $_.Line }
if (-not $fast) {
# ---- benchmark (when the branch has it): machine, adaptive profile, decode/render/playback/export speed
# Speed numbers are measured on main, when the change touches decoding, rendering, effects, the GPU or the
# benchmark itself, or when bench-request.txt is next to this script; other runs skip them (they are not tests).
$benchReq = Join-Path $Root 'bench-request.txt'
$benchWanted = ($Branch -eq 'main') -or (Test-Path $benchReq)
if (-not $benchWanted) {
    $touched = & git diff --name-only origin/main...HEAD 2>$null
    $benchWanted = [bool]($touched | Where-Object { $_ -match '^(engine/(src|include/qd)/(render|gpu|effects|media|playback|graph|color|image|perf|scopes)/|engine/shaders/|tools/qd_bench/)' })
}
if (-not $benchWanted) { Out-Log 'qd-bench skipped: the change does not touch decoding, rendering, effects or the GPU' }
if ($benchWanted -and (Test-Path '.\qd-bench.exe')) {
    if (Test-Path $benchReq) { Remove-Item $benchReq -Force }
    Step 'qd-bench'
    $benchLog = Join-Path $Root 'qd-bench.log'
    $benchJson = Join-Path $Root 'qd-bench.json'
    & .\qd-bench.exe --recalibrate --out $benchJson *> $benchLog
    Out-Log "qd-bench exit code $LASTEXITCODE"
}
# ---- qcore modules (merged from qassimz-core): their Google Test suites through ctest
$qcoreDir = Join-Path $Src 'build\windows-release\qcore'
if (Test-Path $qcoreDir) {
    Step 'qcore tests'
    # qcore refuses to start its isolated worker from a path that passes through a junction, symbolic link or
    # mounted folder (reparse point). Log every folder above the build so a refusal (code 2003) is explained.
    # [IO.Path]::GetDirectoryName climbs one folder per step and returns $null at the drive root; at most 32 steps.
    $p = [IO.Path]::GetFullPath($Src)
    for ($n = 0; $p -and $n -lt 32; $n++) {
        $i = Get-Item -LiteralPath $p -Force -ErrorAction SilentlyContinue
        if ($i) {
            $isReparse = [bool]($i.Attributes -band [IO.FileAttributes]::ReparsePoint)
            Out-Log ("folder {0}: reparse={1} type={2}" -f $p, $isReparse, $i.LinkType)
        }
        $p = [IO.Path]::GetDirectoryName($p)
    }
    $junit = Join-Path $Root 'qcore-junit.xml'
    $qlog = Join-Path $Root 'qcore-tests.log'
    & ctest --test-dir $qcoreDir -j 4 --timeout 300 --output-junit $junit *> $qlog
    Out-Log "qcore ctest exit code $LASTEXITCODE"
    # qcore-repeat.txt next to this script (one test name or regex per line): each is run 200 times alone, then its
    # whole suite 30 times four at a time, with the full output of every failure, to catch a failure that only
    # shows up now and then.
    $rep = Join-Path $Root 'qcore-repeat.txt'
    if (Test-Path $rep) {
        $rlog = Join-Path $Root 'qcore-repeat.log'
        Set-Content $rlog "=== $(Get-Date -Format s)"
        foreach ($t in Get-Content $rep | Where-Object { $_.Trim() -ne '' }) {
            $t = $t.Trim()
            Add-Content $rlog "--- $t alone, until it fails (200 at most)"
            & ctest --test-dir $qcoreDir -R $t --repeat until-fail:200 --timeout 120 --output-on-failure *>> $rlog
            Out-Log "qcore repeat $t alone exit code $LASTEXITCODE"
            $suite = ($t -split '\.')[0]
            Add-Content $rlog "--- suite $suite, four at a time, until it fails (30 at most)"
            & ctest --test-dir $qcoreDir -R "^$suite\." -j 4 --repeat until-fail:30 --timeout 120 --output-on-failure *>> $rlog
            Out-Log "qcore repeat suite $suite exit code $LASTEXITCODE"
        }
    }
    if (Test-Path $junit) {
        [xml]$x = Get-Content $junit
        $cases = @($x.SelectNodes('//testcase'))
        $failed = @($x.SelectNodes('//testcase[failure or error]'))
        Out-Log ("qcore tests: {0} cases, {1} failed" -f $cases.Count, $failed.Count)
        foreach ($f in $failed | Select-Object -First 15) { Out-Log ("  failed: " + $f.classname + "." + $f.name) }
    }
}
# ---- FilmDraft Pro on the real engine: create a project, import the test clips qd-tests made, add a bin, save
if (($qtArg -or $ui -eq $newUi) -and (Test-Path $ui)) {
    Step 'FilmDraft Pro project check'
    $check = Join-Path $Root 'ui-check'
    if (Test-Path $check) { Remove-Item $check -Recurse -Force }
    New-Item -ItemType Directory -Path $check | Out-Null
    $clipA = Join-Path $env:TEMP 'qd_panel_a.mp4'
    $clipB = Join-Path $env:TEMP 'qd_panel_b.mp4'
    $steps = @(
        @('project.create', @{ name = 'Engine Check'; location = $check; template = 'Interview' }),
        @('media.import', @{ files = @($clipA, $clipB) }),
        @('media.newBin', @{}),
        @('sequence.fromMedia', @{}),
        @('project.save', @{})
    )
    $scriptFile = Join-Path $check 'steps.json'
    ConvertTo-Json -InputObject $steps -Depth 6 | Set-Content -Path $scriptFile -Encoding UTF8
    $projShot = Join-Path $Root 'filmdraft-project.png'
    if (Test-Path $projShot) { Remove-Item $projShot }
    $env:FILMDRAFT_SCRIPT = $scriptFile
    $env:FILMDRAFT_SHOT = $projShot
    $p = Start-Process -FilePath $ui -PassThru
    if (-not $p.WaitForExit(60000)) { $p.Kill(); Out-Log 'project check did not finish in 60 s' }
    Remove-Item Env:FILMDRAFT_SCRIPT
    Remove-Item Env:FILMDRAFT_SHOT
    $saved = Join-Path $check 'Engine Check.qdmovie'
    if ($ui -eq $newUi) { $saved = Join-Path $check 'Engine Check.fdproj' }
    $errFile = $projShot + '.error.txt'
    if (Test-Path $errFile) { Out-Log ("project check failed: " + (Get-Content $errFile -Raw)) }
    Out-Log "project check exit code $($p.ExitCode), picture: $(Test-Path $projShot), project saved: $(Test-Path $saved)"
}
}  # not fast
}
if (-not $fast) {
# ---- install layout (cmake --install, the folder the installer packs) and the installer when Inno Setup is there
if (Test-Path (Join-Path $Src 'tools\ci\check_dist.py')) {
    Step 'install'
    Set-Location $Src
    $dist = Join-Path $Src 'dist'
    if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
    $rc = Run "cmake --install build\windows-release --prefix `"$dist`""
    Out-Log "install exit code $rc"
    # The first Python that really runs: the Microsoft Store alias "python.exe" exists but only opens the Store (9009).
    $py = $null
    foreach ($cand in @('py', 'python')) {
        $src = (Get-Command $cand -ErrorAction SilentlyContinue | Select-Object -First 1).Source
        if ($src) { & $src --version *> $null; if ($LASTEXITCODE -eq 0) { $py = $src; break } }
    }
    if (-not $py) {
        Out-Log 'python: none runs; installing Python 3.12 for this user (winget)'
        $rc = Run 'winget install --id Python.Python.3.12 -e --scope user --silent --accept-package-agreements --accept-source-agreements'
        Out-Log "python install exit code $rc"
        $cand = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'
        if (Test-Path $cand) { $py = $cand }
    }
    if ($py) { Out-Log "python: $py" }
    if ($py) {
        $appArg = if (Test-Path (Join-Path $Src 'build\windows-release\FilmDraftPro.exe')) { ' --with-app' } else { '' }
        $rc = Run "`"$py`" tools\ci\check_dist.py `"$dist`" --windows$appArg"
        Out-Log "install layout check exit code $rc"
    } else { Out-Log 'install layout check skipped: no python' }
    $isccPlaces = @((Get-Command iscc -ErrorAction SilentlyContinue).Source, 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files\Inno Setup 6\ISCC.exe', (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'))
    $iscc = $isccPlaces | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
    if (-not $iscc) {
        Out-Log 'Inno Setup 6 not found; installing it for this user (winget)'
        $rc = Run 'winget install --id JRSoftware.InnoSetup -e --scope user --silent --accept-package-agreements --accept-source-agreements'
        Out-Log "Inno Setup install exit code $rc"
        $iscc = $isccPlaces | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
    }
    if ($iscc) {
        $rc = Run "`"$iscc`" /Q installer\QassimzDraft.iss /O`"$Root\installer-out`""
        Out-Log "installer (iscc) exit code $rc"
    } else { Out-Log 'installer not built: Inno Setup 6 is not installed' }
}

# ---- real Adobe effect plugins (personal test): each folder listed in plugin-test-folders.txt is scanned and every
# effect in it is rendered on a test picture into plugin-test\ (qdraft-cli adobe). Log: plugin-test.log.
$ptList = Join-Path $Root 'plugin-test-folders.txt'
$cli = Join-Path $Src 'build\windows-release\qdraft-cli.exe'
if ((Test-Path $ptList) -and (Test-Path $cli)) {
    Step 'Adobe plugin test'
    $ptOut = Join-Path $Root 'plugin-test'
    if (Test-Path $ptOut) { Remove-Item $ptOut -Recurse -Force }
    New-Item -ItemType Directory -Path $ptOut | Out-Null
    $ptLog = Join-Path $Root 'plugin-test.log'
    if (Test-Path $ptLog) { Remove-Item $ptLog }
    $env:QD_AEX_TRACE = '1'
    $env:QD_AEX_PROBE = '1'
    foreach ($folder in Get-Content $ptList | Where-Object { $_.Trim() -ne '' }) {
        $one = Join-Path $ptOut 'one.log'
        $p = Start-Process -FilePath $cli -ArgumentList @('adobe', ('"' + $folder.Trim() + '"'), ('"' + $ptOut + '"')) `
            -RedirectStandardOutput $one -RedirectStandardError ($one + '.err') -NoNewWindow -PassThru
        $null = $p.Handle  # keeps the process handle, without it ExitCode comes back empty after the exit
        if (-not $p.WaitForExit(300000)) { $p.Kill(); Add-Content $ptLog "timed out after 300 s: $folder" }
        else { $p.WaitForExit() }  # lets the redirected output finish
        Add-Content $ptLog "=== $folder (exit $($p.ExitCode))"
        Get-Content $one, ($one + '.err') -ErrorAction SilentlyContinue | Add-Content $ptLog
        Remove-Item $one, ($one + '.err') -ErrorAction SilentlyContinue
        Out-Log "plugin test $folder exit code $($p.ExitCode)"
    }
    Remove-Item Env:QD_AEX_TRACE
    Remove-Item Env:QD_AEX_PROBE
}
# ---- interchange: a timeline of the qd-tests clips, exported to every format, each read back by the engine.
#      The .prproj is then opened in an Adobe program by hand (After Effects: File > Import > Premiere Pro project).
$cli = Join-Path $Src 'build\windows-release\qdraft-cli.exe'
$clipA = Join-Path $env:TEMP 'qd_panel_a.mp4'
$clipB = Join-Path $env:TEMP 'qd_panel_b.mp4'
if ((Test-Path $cli) -and (Test-Path $clipA) -and (Test-Path $clipB)) {
    Step 'interchange files'
    $ix = Join-Path $Root 'interchange'
    if (Test-Path $ix) { Remove-Item $ix -Recurse -Force }
    New-Item -ItemType Directory -Path $ix | Out-Null
    Copy-Item $clipA, $clipB $ix
    $a = (Join-Path $ix 'qd_panel_a.mp4') -replace '\\', '/'
    $b = (Join-Path $ix 'qd_panel_b.mp4') -replace '\\', '/'
    function RT($v) { return @{ OTIO_SCHEMA = 'RationalTime.1'; rate = 25; value = $v } }
    function Clip($name, $path, $len) {
        return @{ OTIO_SCHEMA = 'Clip.1'; name = $name
                  source_range = @{ OTIO_SCHEMA = 'TimeRange.1'; start_time = (RT 0); duration = (RT $len) }
                  media_reference = @{ OTIO_SCHEMA = 'ExternalReference.1'; target_url = ('file:///' + $path) } }
    }
    $tl = @{ OTIO_SCHEMA = 'Timeline.1'; name = 'Interchange Check'
             tracks = @{ OTIO_SCHEMA = 'Stack.1'; children = @(
                 @{ OTIO_SCHEMA = 'Track.1'; kind = 'Video'; name = 'V1'; children = @((Clip 'A' $a 25), (Clip 'B' $b 50)) },
                 @{ OTIO_SCHEMA = 'Track.1'; kind = 'Audio'; name = 'A1'; children = @((Clip 'A' $a 25), (Clip 'B' $b 50)) }) } }
    $otio = Join-Path $ix 'Interchange Check.otio'
    [IO.File]::WriteAllText($otio, (ConvertTo-Json -InputObject $tl -Depth 12))
    $ixLog = Join-Path $Root 'interchange.log'
    Set-Content $ixLog "=== $(Get-Date -Format s)"
    foreach ($ext in 'prproj', 'xml', 'fcpxml', 'edl', 'otio') {
        $out = Join-Path $ix ("Interchange Check (exported)." + $ext)
        $o1 = & $cli convert $otio $out 2>&1 | Out-String
        $e1 = $LASTEXITCODE
        $o2 = & $cli import $out 2>&1 | Out-String
        $e2 = $LASTEXITCODE
        Add-Content $ixLog "--- $ext  export exit $e1, read back exit $e2, size $((Get-Item $out -ErrorAction SilentlyContinue).Length)"
        Add-Content $ixLog $o1
        Add-Content $ixLog $o2
        Out-Log "interchange $ext export exit code $e1, read back exit code $e2"
    }
}
# ---- audio/picture sync (docs/PLAYBACK_OUTPUT.md step C): clicks through the speakers, heard by the output's
# loopback and, when avsync-mic.txt exists next to this script, by the microphone placed next to the speaker.
if (Test-Path $cli) {
    Step 'audio/picture sync'
    $avLog = Join-Path $Root 'avsync.log'
    $modes = @('loopback')
    if (Test-Path (Join-Path $Root 'avsync-mic.txt')) { $modes += 'mic' }
    "=== $(Get-Date -Format s)" | Set-Content $avLog
    foreach ($m in $modes) {
        $args2 = @('avsync', '4'); if ($m -eq 'mic') { $args2 += 'mic' }
        $out = & $cli @args2 2>&1 | Out-String
        Add-Content $avLog "--- $m (exit $LASTEXITCODE)"
        Add-Content $avLog $out
        Out-Log "avsync $m exit code $LASTEXITCODE"
    }
}
}  # not fast
Out-Log "BUILD DONE  $(Get-Date -Format HH:mm:ss)"
Write-Host "Done. See build-windows.log and qd-tests.log" -ForegroundColor Green
exit $rc
