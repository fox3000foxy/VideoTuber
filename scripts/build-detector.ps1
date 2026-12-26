[CmdletBinding()]
param([string]$Python = '3.12')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$detector = Join-Path $root 'detector'
$venv = Join-Path $detector '.venv'
$exe = Join-Path $venv 'Scripts\python.exe'
$uv = (Get-Command 'uv' -ErrorAction Stop).Source
if (!(Test-Path $exe)) {
    & $uv venv --python $Python $venv
    if ($LASTEXITCODE -ne 0) { throw 'uv venv failed' }
}
& $uv pip install --python $exe 'mediapipe==1.5.0' 'pyinstaller==6.17.0'
if ($LASTEXITCODE -ne 0) { throw 'Detector dependencies could not be installed' }
$model = Join-Path $detector 'models\face_landmarker.task'
New-Item -ItemType Directory -Force (Split-Path $model) | Out-Null
if (!(Test-Path $model)) {
    Invoke-WebRequest -UseBasicParsing -Uri 'https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/latest/face_landmarker.task' -OutFile $model
}
$actual = (Get-FileHash $model -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actual -ne '64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff') {
    throw "Unexpected model SHA256: $actual"
}
Push-Location $detector
try {
    $args = @('-m','PyInstaller','--noconfirm','--clean','--onefile','--console','--name','videotuber-detect',
              '--add-data','models\face_landmarker.task;.','--collect-all','mediapipe',
              '--collect-binaries','cv2','--distpath',(Join-Path $detector 'dist'),
              '--workpath',(Join-Path $detector 'build'),(Join-Path $detector 'detect.py'))
    & $exe @args
    if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed' }
}
finally { Pop-Location }
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
Copy-Item (Join-Path $detector 'dist\videotuber-detect.exe') (Join-Path $dist 'videotuber-detect.exe') -Force
Write-Host "Standalone detector: $dist\videotuber-detect.exe"
