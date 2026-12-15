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
. (Join-Path $PSScriptRoot '..\..\qcore\.github\scripts\stage_worker_ffmpeg.ps1')
Stage-WorkerFfmpeg -Worker $Worker -VcpkgBin $VcpkgBin -StageDir $StageDir
