# Build the GPL encoder process and stage it beside the program for a release.
#
# Run after the app is installed into dist (cmake --install build\windows-release --prefix dist), before iscc.
# What it does, and why each step is here, is in encoder-gpl/BUILD.md.
#
#   pwsh tools/release/build-gpl-encoder.ps1 [-Dist dist] [-Triplet x64-windows-release] [-SkipBuild]
#
# -SkipBuild reuses a process that was already built (an incremental release), and still re-stages it.
param(
    [string]$Dist = "dist",
    [string]$Triplet = "x64-windows-release",
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$encoder = Join-Path $repo "encoder-gpl"
$appDir = $Dist   # the install prefix is the program's own folder
$licenceDir = Join-Path $Dist "Common\licenses\encoder-gpl"

if (-not (Test-Path $appDir)) { throw "the app is not installed into $appDir - run cmake --install first" }
if (-not $VcpkgRoot -or -not (Test-Path $VcpkgRoot)) { throw "VCPKG_ROOT is not set; the process needs a vcpkg checkout" }

$exe = Join-Path $encoder "build\$Triplet\draft-gpl-encoder.exe"

if (-not $SkipBuild) {
    # The process's own manifest: FFmpeg with x264 and x265, GPL, installed into a folder of its own. The engine's
    # manifest must never contain this, and the boundary gate fails the build if the two are ever mixed.
    Write-Host "Installing the GPL FFmpeg for the encoder process (this takes a while the first time)..."
    & "$VcpkgRoot\vcpkg.exe" install --triplet $Triplet --x-manifest-root="$encoder" --x-install-root="$encoder\vcpkg_installed"
    if ($LASTEXITCODE -ne 0) { throw "vcpkg could not install the process's dependencies" }

    Write-Host "Building draft-gpl-encoder..."
    $toolchain = "$VcpkgRoot\scripts\buildsystems\vcpkg.cmake"
    cmake -S $encoder -B (Join-Path $encoder "build\$Triplet") -G Ninja `
        -DCMAKE_BUILD_TYPE=Release `
        -DCMAKE_TOOLCHAIN_FILE=$toolchain `
        -DVCPKG_TARGET_TRIPLET=$Triplet `
        -DVCPKG_MANIFEST_MODE=ON `
        -DVCPKG_INSTALLED_DIR="$encoder\vcpkg_installed"
    if ($LASTEXITCODE -ne 0) { throw "cmake could not configure the encoder process" }
    cmake --build (Join-Path $encoder "build\$Triplet")
    if ($LASTEXITCODE -ne 0) { throw "the encoder process did not build" }
}

if (-not (Test-Path $exe)) { throw "the encoder process was not produced at $exe" }

# Beside the program is exactly where the engine looks (QD_GPL_ENCODER, then beside the executable, then PATH).
Copy-Item $exe (Join-Path $appDir "draft-gpl-encoder.exe") -Force
Write-Host "Staged $appDir\draft-gpl-encoder.exe"

# The other half of the licence: whoever receives the binary receives the source of this exact build, plus the notice
# and the instructions that produced it. GPL-2.0 section 3.
New-Item -ItemType Directory -Force $licenceDir | Out-Null
Copy-Item (Join-Path $encoder "LICENSE") (Join-Path $licenceDir "LICENSE.txt") -Force
Copy-Item (Join-Path $encoder "BUILD.md") (Join-Path $licenceDir "BUILD.md") -Force
Copy-Item (Join-Path $encoder "PROTOCOL.md") (Join-Path $licenceDir "PROTOCOL.md") -Force
Copy-Item (Join-Path $encoder "README.md") (Join-Path $licenceDir "README.md") -Force

$sourceZip = Join-Path $licenceDir "encoder-gpl-source.zip"
if (Test-Path $sourceZip) { Remove-Item $sourceZip }
$stage = Join-Path $env:TEMP ("encoder-gpl-source-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force $stage | Out-Null
# The source of this build: the folder, without the build output or the vendored dependencies it fetched.
robocopy $encoder (Join-Path $stage "encoder-gpl") /E /XD build vcpkg_installed /NFL /NDL /NJH /NJS /NP | Out-Null
Compress-Archive -Path (Join-Path $stage "encoder-gpl") -DestinationPath $sourceZip
Remove-Item -Recurse -Force $stage
Write-Host "Published the source beside the binary: $sourceZip"

# A release that cannot carry the process must say so rather than ship a row that claims a quality setting.
$probe = & (Join-Path $appDir "draft-gpl-encoder.exe") --probe
if ($LASTEXITCODE -ne 0) { throw "the staged process does not answer --probe" }
Write-Host "Probe: $probe"
if ($probe -notmatch '"libx264":true' -or $probe -notmatch '"libx265":true') {
    throw "the staged process cannot encode both codings; do not ship it"
}
