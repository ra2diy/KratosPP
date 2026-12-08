param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug'
)

$ErrorActionPreference = 'Stop'

$src = "I:\kratos-skill+UI\output\$Configuration\Kratos.dll"
$pdb = "I:\kratos-skill+UI\output\$Configuration\Kratos.pdb"
$gameDirs = @('E:\C&C2SC\YurisDeath', 'E:\KratosTest')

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
$srcHash = (Get-FileHash $src -Algorithm SHA256).Hash
Write-Host "SRC=$srcHash"

foreach ($gameDir in $gameDirs) {
    if (-not (Test-Path $gameDir)) {
        Write-Host "[deploy] skip missing dir $gameDir"
        continue
    }
    $dst = Join-Path $gameDir 'kratos.dll'
    $dstPdb = Join-Path $gameDir 'kratos.pdb'
    Write-Host "[deploy] target $gameDir"

    # Syringe loads every kratos*.dll in the game directory. Only kratos.dll may remain.
    Get-ChildItem $gameDir -Filter 'kratos*.dll' |
        Where-Object { $_.Name -ne 'kratos.dll' } |
        Remove-Item -Force
    $stillExtra = Get-ChildItem $gameDir -Filter 'kratos*.dll' |
        Where-Object { $_.Name -ne 'kratos.dll' }
    if ($stillExtra) { throw "extra kratos DLL still present in ${gameDir}: $($stillExtra.Name -join ', ')" }

    Remove-Item $dst -Force -ErrorAction SilentlyContinue
    if (Test-Path $dst) { throw "cannot delete $dst" }

    Copy-Item $src $dst -Force
    if (Test-Path $pdb) {
        Remove-Item $dstPdb -Force -ErrorAction SilentlyContinue
        Copy-Item $pdb $dstPdb -Force
    }

    $dstHash = (Get-FileHash $dst -Algorithm SHA256).Hash
    Write-Host "DST=$dstHash"
    if ($srcHash -ne $dstHash) { throw "hash mismatch in $gameDir" }
    $extra = Get-ChildItem $gameDir -Filter 'kratos*.dll' | Where-Object { $_.Name -ne 'kratos.dll' }
    if ($extra) { throw "extra kratos DLL still present in ${gameDir}: $($extra.Name -join ', ')" }
}
Write-Host '[deploy] OK'
