$ErrorActionPreference = 'Stop'

$src = 'I:\kratos-skill+UI\output\Release\Kratos.dll'
$pdb = 'I:\kratos-skill+UI\output\Release\Kratos.pdb'
$gameDir = 'E:\C&C2SC\YurisDeath'
$dst = Join-Path $gameDir 'kratos.dll'
$dstPdb = Join-Path $gameDir 'kratos.pdb'

Write-Host '[deploy] kill gamemd'
try {
    Get-Process gamemd -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction Stop
} catch {
    Write-Host '[deploy] normal kill denied, retry elevated taskkill'
    Start-Process -FilePath 'taskkill.exe' -ArgumentList '/F','/IM','gamemd.exe' -Verb RunAs -Wait
}
Start-Sleep -Seconds 3
if (Get-Process gamemd -ErrorAction SilentlyContinue) {
    throw 'gamemd.exe still running'
}

if (-not (Test-Path $src)) { throw "missing $src" }

# Syringe loads every kratos*.dll in the game directory. Delete all but kratos.dll.
Write-Host '[deploy] delete extra kratos DLLs'
Get-ChildItem $gameDir -Filter 'kratos*.dll' |
    Where-Object { $_.Name -ne 'kratos.dll' } |
    Remove-Item -Force
$stillExtra = Get-ChildItem $gameDir -Filter 'kratos*.dll' |
    Where-Object { $_.Name -ne 'kratos.dll' }
if ($stillExtra) { throw "extra kratos DLL still present: $($stillExtra.Name -join ', ')" }

Write-Host '[deploy] delete old dll'
Remove-Item $dst -Force -ErrorAction SilentlyContinue
if (Test-Path $dst) { throw "cannot delete $dst" }

Write-Host '[deploy] copy new dll'
Copy-Item $src $dst -Force
if (Test-Path $pdb) {
    Remove-Item $dstPdb -Force -ErrorAction SilentlyContinue
    Copy-Item $pdb $dstPdb -Force
}

Write-Host '[deploy] verify'
$srcHash = (Get-FileHash $src -Algorithm SHA256).Hash
$dstHash = (Get-FileHash $dst -Algorithm SHA256).Hash
Write-Host "SRC=$srcHash"
Write-Host "DST=$dstHash"
if ($srcHash -ne $dstHash) { throw 'hash mismatch' }
$extra = Get-ChildItem $gameDir -Filter 'kratos*.dll' | Where-Object { $_.Name -ne 'kratos.dll' }
if ($extra) { throw "extra kratos DLL still present: $($extra.Name -join ', ')" }
Write-Host '[deploy] OK'
