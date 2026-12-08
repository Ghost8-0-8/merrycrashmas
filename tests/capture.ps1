# Capture d'ecran du jeu sans y toucher (outil de dev, mode MCM_CAPTURE de src/main.cpp).
# Fenetre cachee et sans focus, son coupe, settings.cfg intact. Depuis la racine du repo :
#   powershell -NoProfile -File tests/capture.ps1 -Spec "level=9 t=0.5,2 banner=0" -Out shots/l9
# Options de -Spec : voir le commentaire de readCapture() dans src/main.cpp.
param(
    [string]$Spec = "level=0 t=1",
    [string]$Out = "capture",
    [string]$Exe = ""
)
$root = Split-Path -Parent $PSScriptRoot
if ($Exe -eq "") {
    $Exe = Join-Path $root "build/Release/merry_crash_mass.exe"
    if (-not (Test-Path $Exe)) { $Exe = Join-Path $root "build/merry_crash_mass" }
}
$outDir = Split-Path -Parent $Out
if ($outDir -ne "" -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }
if (-not [System.IO.Path]::IsPathRooted($Out)) { $Out = Join-Path (Get-Location) $Out }
$outAbs = [System.IO.Path]::GetFullPath($Out).Replace([string][char]92, '/')
$env:MCM_CAPTURE = "$Spec out=$outAbs"
$p = Start-Process -FilePath $Exe -WorkingDirectory $root -PassThru
if (-not $p.WaitForExit(60000)) { Stop-Process -Id $p.Id -Force; "TIMEOUT" }
Remove-Item Env:MCM_CAPTURE
"exit=$($p.ExitCode) -> $outAbs.png"
