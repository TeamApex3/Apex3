# Apex3 kurulum paketi uretir (PowerShell 5.1 uyumlu).
# Kullanim:  powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
#            [-Arch All|win32|win64] [-BuildDir build] [-Build64Dir build64]
# Ciktilar (dist/ altina):
#            Apex3-<surum>-win32.zip / Apex3-<surum>-win64.zip
#            Apex3-Setup-<surum>-<arch>.exe   (Inno Setup kurulu ise)
param(
    [ValidateSet("All", "win32", "win64")]
    [string]$Arch = "All",
    [string]$BuildDir = "build",
    [string]$Build64Dir = "build64"
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$OutAbs = Join-Path $Root "dist"

$IsccCandidates = @(
    (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
    (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
    (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 5\ISCC.exe")
)
$Iscc = $null
foreach ($candidate in $IsccCandidates) {
    if ($candidate -and (Test-Path $candidate)) {
        $Iscc = $candidate
        break
    }
}
if (-not $Iscc) {
    $cmd = Get-Command "ISCC.exe" -ErrorAction SilentlyContinue
    if ($cmd) { $Iscc = $cmd.Source }
}

$Targets = @()
if ($Arch -eq "All" -or $Arch -eq "win32") {
    $Targets += @{ Name = "win32"; BuildDir = $BuildDir }
}
if ($Arch -eq "All" -or $Arch -eq "win64") {
    $Targets += @{ Name = "win64"; BuildDir = $Build64Dir }
}

$Produced = 0
foreach ($Target in $Targets) {
    $ArchName = $Target.Name
    $BuildPath = Join-Path $Root $Target.BuildDir
    $Exe = Join-Path $BuildPath "bin\apex3.exe"

    if (-not (Test-Path $Exe)) {
        Write-Host "build-installer: $Exe yok; $Arch atlandi." -ForegroundColor Yellow
        continue
    }

    $VersionLine = & $Exe version
    if ($VersionLine -match 'Apex3\s+(\S+)') {
        $Version = $Matches[1]
    } else {
        $Version = "0.1.0"
    }

    $PackageName = "Apex3-$Version-$ArchName"
    $Stage = Join-Path $OutAbs $PackageName

    Write-Host "Apex3 $Version ($ArchName) paketleniyor..."
    if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
    New-Item -ItemType Directory -Force -Path (Join-Path $Stage "bin") | Out-Null

    Copy-Item -Force -Path $Exe -Destination (Join-Path $Stage "bin")
    Get-ChildItem (Join-Path $BuildPath "bin") -Filter "*.dll" | ForEach-Object {
        Copy-Item -Force -Path $_.FullName -Destination (Join-Path $Stage "bin")
    }

    $BinDlls = Get-ChildItem (Join-Path $Stage "bin") -Filter "*.dll"
    if ($BinDlls.Count -gt 0) {
        Write-Host "  Runtime DLL: $($BinDlls.Count) adet (APEX3_STATIC_EXE=OFF)"
    } else {
        Write-Host "  Runtime DLL: yok - tek dosyali apex3.exe"
    }

    foreach ($item in @("include", "docs", "examples")) {
        $src = Join-Path $Root $item
        if (Test-Path $src) {
            Copy-Item -Recurse -Force -Path $src -Destination $Stage
        }
    }
    Copy-Item -Force -Path (Join-Path $Root "README.md") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\install.ps1") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\uninstall.ps1") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\Install.cmd") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\Uninstall.cmd") -Destination $Stage
    Set-Content -Path (Join-Path $Stage "VERSION") -Value $Version -Encoding ASCII
    Set-Content -Path (Join-Path $Stage "ARCH") -Value $ArchName -Encoding ASCII

    $StagedExe = Join-Path $Stage "bin\apex3.exe"
    $Verify = & $StagedExe version
    if ($LASTEXITCODE -ne 0 -or "$Verify" -notmatch "Apex3") {
        Write-Host "build-installer: yerlesik ikili calisamadi ($ArchName)" -ForegroundColor Red
        exit 1
    }
    Write-Host "Yerlesik ikili dogrulaniyor: $Verify"

    $Zip = Join-Path $OutAbs "$PackageName.zip"
    if (Test-Path $Zip) { Remove-Item -Force $Zip }
    Compress-Archive -Path $Stage -DestinationPath $Zip
    Write-Host "ZIP: $Zip"

    if ($Iscc) {
        $Iss = Join-Path $Root "installer\apex3.iss"
        & $Iscc "/DMyAppVersion=$Version" "/DStageDir=$Stage" "/DAppArch=$ArchName" `
            "/O$OutAbs" "/FName=Apex3-Setup-$Version-$ArchName" $Iss
        if ($LASTEXITCODE -ne 0) {
            Write-Host "build-installer: ISCC hata verdi (kod $LASTEXITCODE)" -ForegroundColor Red
            exit 1
        }
        Write-Host "Setup: $(Join-Path $OutAbs "Apex3-Setup-$Version-$ArchName.exe")"
    }

    $Produced++
}

if ($Iscc -eq $null -and $Produced -gt 0) {
    Write-Host "Inno Setup bulunamadi; GUI kurulumu icin Inno Setup 6 kurup yeniden calistirin."
    Write-Host "PowerShell kurulumu zip icerigindeki install.ps1 ile calisir."
}

if ($Produced -eq 0) {
    Write-Host "build-installer: hic paket uretilmedi; derleme dizinlerini kontrol edin." -ForegroundColor Red
    exit 1
}
Write-Host "OK: $Produced paket hazir."
exit 0
