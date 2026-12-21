# Builds the Windows setup from a staged install tree, the way a release does: stage the one file the setup packs
# that the build does not produce, check the tree against the install gate, compile installer\QassimzDraft.iss, and
# fail on anything iscc reports.
#
#   pwsh tools/release/build-setup.ps1 [-Dist dist]
#
# Run after `cmake --install <build> --prefix dist`. CI runs this on every pull request: a setup script nothing
# compiles is a broken installer waiting for the first person who downloads it, and no test of the build can see it.

param(
    [string]$Dist = "dist"
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$distPath = [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $Dist))
$iss = Join-Path $repo "installer\QassimzDraft.iss"

if (-not (Test-Path $distPath)) { throw "no install tree at $distPath - run cmake --install first" }
if (-not (Test-Path $iss)) { throw "the setup script is not at $iss" }

# --- the Visual C++ runtime the setup runs -------------------------------------------------------------
# The setup packs dist\vc_redist.x64.exe and starts it before the program; nothing in the build produces it, so it is
# staged here, from Microsoft's own download, on every path that builds a setup. The setup is the only place that
# knows the file matters, and a missing one is a compile error, not a runtime surprise.
# stage-redist.ps1 owns the download and its checks, so a build that compiles the installer another way gets the same
# file from the same place. It throws with a sentence when it cannot.
# A PowerShell script that ends with `return` does not set $LASTEXITCODE, so checking it here reads whatever the last
# native command left behind - a stale number from cmake or choco reads as a failure of a step that just succeeded.
# The script throws on its own failures, and $ErrorActionPreference is Stop, so an exception is the signal.
try {
    & (Join-Path $PSScriptRoot "stage-redist.ps1") -Dist $Dist
} catch {
    throw "tools\release\stage-redist.ps1 failed: $($_.Exception.Message)"
}

# --- the tree the setup packs is the tree the gate approves --------------------------------------------
Write-Host "Checking the install layout..."
$python = "python"
if (-not (Get-Command python -ErrorAction SilentlyContinue)) {
    if (Get-Command python3 -ErrorAction SilentlyContinue) { $python = "python3" } else { $python = "py" }
}
& $python (Join-Path $repo "tools\ci\check_dist.py") $distPath --windows --with-app
if ($LASTEXITCODE -ne 0) { throw "the install tree does not pass tools/ci/check_dist.py --windows --with-app" }

# --- iscc ----------------------------------------------------------------------------------------------
$iscc = $null
foreach ($candidate in @(
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 5\ISCC.exe"))) {
    if ($candidate -and (Test-Path $candidate)) { $iscc = $candidate; break }
}
if (-not $iscc) {
    $onPath = Get-Command iscc.exe -ErrorAction SilentlyContinue
    if ($onPath) { $iscc = $onPath.Source }
}
if (-not $iscc) { throw "iscc.exe was not found - install Inno Setup 6 (choco install innosetup) or put ISCC on PATH" }
Write-Host "iscc: $iscc"

$log = Join-Path ([System.IO.Path]::GetTempPath()) "iscc-setup.log"
& $iscc $iss 2>&1 | Tee-Object -FilePath $log
$code = $LASTEXITCODE
$lines = Get-Content $log

# iscc returns 0 for warnings, so the exit code alone does not say the setup is whole. Any line it marks as an error,
# or a compilation that aborted, fails this too.
$reported = @($lines | Where-Object { $_ -match '^\s*Error\b' -or $_ -match 'Compilation aborted' -or $_ -match '^\s*Fatal error' })
if ($reported.Count -gt 0) {
    $reported | ForEach-Object { Write-Host $_ }
    throw "iscc reported $($reported.Count) error line(s); the setup did not compile"
}
if ($code -ne 0) { throw "iscc exited $code" }

# --- the setup it produced ------------------------------------------------------------------------------
$setup = @(Get-ChildItem -Path (Join-Path $repo "installer") -Filter "*.exe" -Recurse -ErrorAction SilentlyContinue |
           Where-Object { $_.Name -like "FilmDraftPro2027-Setup-*" })
if ($setup.Count -ne 1) { throw "expected one FilmDraftPro2027-Setup-*.exe under installer\, found $($setup.Count)" }
$setupSize = $setup[0].Length
Write-Host "setup: $($setup[0].FullName) ($([math]::Round($setupSize / 1MB, 1)) MB)"
if ($setupSize -lt 5MB) { throw "the setup is only $setupSize bytes - it does not hold the program and its folders" }

Write-Host "setup compiled from $distPath"
