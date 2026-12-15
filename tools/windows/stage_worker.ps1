# Draft Core: stages the isolated decode worker beside the programs that start it (FilmDraftPro.exe, qd-tests.exe):
# qassimz-ipc-worker.exe, worker-codecs\ (the FFmpeg runtime closure, each file pinned by SHA-256 in the worker)
# and worker-codecs.sha256. It runs qcore's own packaging step (merged from qassimz-core) unchanged, including its
# final proof that the staged worker's compiled pin equals exactly the set staged here. Called by the build.
param(
  [Parameter(Mandatory)][string]$Worker,
  [Parameter(Mandatory)][string]$VcpkgBin,
  [Parameter(Mandatory)][string]$StageDir
)
$ErrorActionPreference = 'Stop'
# Dot-sourcing runs qcore's script in this scope, and its own param block (VcpkgBin, Output, RedistRoots,
# EmitPinList) resets same-named variables to empty: keep this script's arguments under other names first.
$workerExe = $Worker
$vcpkgBinDir = $VcpkgBin
$stageDirectory = $StageDir
. (Join-Path $PSScriptRoot '..\..\qcore\.github\scripts\stage_worker_ffmpeg.ps1')
Stage-WorkerFfmpeg -Worker $workerExe -VcpkgBin $vcpkgBinDir -StageDir $stageDirectory
