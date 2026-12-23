# Puts the Visual C++ 2015-2022 x64 runtime in the install tree, from Microsoft's own download.
#
#   pwsh tools/release/stage-redist.ps1 [-Dist dist]
#
# The setup runs dist\vc_redist.x64.exe on a machine that lacks the runtime, so the file has to be in the tree before
# iscc compiles installer\QassimzDraft.iss. Anything that builds a setup calls this first, so the file is fetched once,
# in one place, with one set of checks.
#
# The check is the file's signature, not a pinned SHA-256: https://aka.ms/vs/17/release/vc_redist.x64.exe points at
# whatever the current release is, so a hash written down here would start failing the day Microsoft ships the next
# runtime, and a check that fails on a good file gets deleted rather than fixed. A valid Authenticode signature from
# Microsoft Corporation says the same thing a hash does - this is the file Microsoft published, unaltered - and it
# keeps saying it after the next release. If a hash is wanted for a particular release, put it in
# tools\release\vc_redist.x64.sha256 (one lowercase hex line) and it is checked as well.

param(
    [string]$Dist = "dist"
)

$ErrorActionPreference = "Stop"
$distPath = [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $Dist))
if (-not (Test-Path $distPath)) { throw "no install tree at $distPath - run cmake --install first" }
$target = Join-Path $distPath "vc_redist.x64.exe"
$url = "https://aka.ms/vs/17/release/vc_redist.x64.exe"
$pinned = Join-Path $PSScriptRoot "vc_redist.x64.sha256"

function Get-RedistProblem([string]$path) {
    if (-not (Test-Path $path)) { return "it is not there" }
    $size = (Get-Item $path).Length
    if ($size -lt 1MB) { return "it is $size bytes, which is not the runtime" }
    $sig = Get-AuthenticodeSignature -FilePath $path
    if (-not $sig) { return "its signature could not be read" }
    if ($sig.Status -ne "Valid") { return "its signature is $($sig.Status), not Valid" }
    if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Subject -notmatch "O=Microsoft Corporation") {
        return "it is signed by '$($sig.SignerCertificate.Subject)', not by Microsoft Corporation"
    }
    if (Test-Path $pinned) {
        $want = (Get-Content $pinned -TotalCount 1).Trim().ToLower()
        $got = (Get-FileHash -Path $path -Algorithm SHA256).Hash.ToLower()
        if ($want -and $want -ne $got) { return "its SHA-256 is $got, not the $want pinned in tools\release\vc_redist.x64.sha256" }
    }
    return $null
}

$problem = Get-RedistProblem $target
if (-not $problem) {
    Write-Host "vc_redist.x64.exe: already staged, signed by Microsoft Corporation"
    return
}
if (Test-Path $target) {
    Write-Host "vc_redist.x64.exe: staged but $problem - fetching it again"
    Remove-Item $target -Force
}

Write-Host "Downloading the Visual C++ 2015-2022 x64 runtime from Microsoft..."
try {
    Invoke-WebRequest -Uri $url -OutFile $target -UseBasicParsing
} catch {
    throw ("Could not download the Visual C++ runtime from $url ($($_.Exception.Message)). The setup cannot be built " +
           "without it: download that address into $distPath by hand, as vc_redist.x64.exe, and run this again.")
}

$problem = Get-RedistProblem $target
if ($problem) {
    if (Test-Path $target) { Remove-Item $target -Force }
    throw ("What Microsoft's address returned is not the Visual C++ runtime: $problem. It has been deleted. " +
           "Download $url into $distPath by hand if you trust it.")
}
$size = (Get-Item $target).Length
Write-Host "vc_redist.x64.exe: $size bytes, signed by Microsoft Corporation"
