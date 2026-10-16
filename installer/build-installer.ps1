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
    # Kisayollarin ve kurulum dosyasinin simgesi de pakete gider.
    Copy-Item -Force -Path (Join-Path $Root "Apex3_logo.ico") -Destination $Stage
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

    # --- Tek dosya kurulum: exe + paket ZIP'i + kuyruk -----------------------
    # `Apex3-Setup-<surum>-<arch>.exe` kendi kendine acilir: exe bolgesi
    # calisirken, ZIP bolgesi tum paketi (bin dahil) olarak yanina yayilir.
    # `bin\apex3.exe` ZIP'te de bulunur: dosya 7-Zip/Rar ile elle acilip
    # Install.cmd calistirildiginda da kurulum eksiksizdir; kendiliinden
    # acildiginda SelfExtract ayni exe'yi zaten yazdigindan tekrar zararsizdir.
    $SetupExe = Join-Path $OutAbs "Apex3-Setup-$Version-$ArchName.exe"
    $PayloadDir = Join-Path $OutAbs ".payload-$ArchName"
    $PayloadZip = Join-Path $OutAbs ".payload-$ArchName.zip"
    if (Test-Path $PayloadDir) { Remove-Item -Recurse -Force $PayloadDir }
    if (Test-Path $PayloadZip) { Remove-Item -Force $PayloadZip }

    Copy-Item -Recurse -Force -Path $Stage -Destination $PayloadDir

    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $zipStream = [System.IO.File]::Create($PayloadZip)
    $archive = New-Object System.IO.Compression.ZipArchive(`
        $zipStream, [System.IO.Compression.ZipArchiveMode]::Create)
    Get-ChildItem -Recurse -File $PayloadDir | ForEach-Object {
        # Girdi adlari ileri egik olmali: arsivi okuyan taraf Windows yolu degil.
        $rel = $_.FullName.Substring($PayloadDir.Length).TrimStart('\') -replace '\\','/'
        $entry = $archive.CreateEntry($rel, [System.IO.Compression.CompressionLevel]::Optimal)
        $in = [System.IO.File]::OpenRead($_.FullName)
        $out = $entry.Open()
        $in.CopyTo($out)
        $out.Dispose()
        $in.Dispose()
    }
    $archive.Dispose()
    $zipStream.Dispose()

    $exeBytes = [System.IO.File]::ReadAllBytes($StagedExe)
    $zipBytes = [System.IO.File]::ReadAllBytes($PayloadZip)
    $outStream = New-Object System.IO.MemoryStream
    $outStream.Write($exeBytes, 0, $exeBytes.Length)
    $outStream.Write($zipBytes, 0, $zipBytes.Length)
    $outStream.Write([System.Text.Encoding]::ASCII.GetBytes("APX3PKG"), 0, 7)
    $outStream.WriteByte(0)
    $zipSize = [BitConverter]::GetBytes([uint32]$zipBytes.Length)
    $zipCheck = [BitConverter]::GetBytes([uint32]::MaxValue - [uint32]$zipBytes.Length)
    if (-not [BitConverter]::IsLittleEndian) {
        [Array]::Reverse($zipSize)
        [Array]::Reverse($zipCheck)
    }
    $outStream.Write($zipSize, 0, 4)
    $outStream.Write($zipCheck, 0, 4)
    [System.IO.File]::WriteAllBytes($SetupExe, $outStream.ToArray())
    $outStream.Dispose()

    # Kurulum dosyasi kendini dogrulamali: paket aciliyor mu, exe calisiyor mu?
    $VerifyDir = Join-Path $OutAbs ".verify-$ArchName"
    if (Test-Path $VerifyDir) { Remove-Item -Recurse -Force $VerifyDir }
    & $SetupExe --extract-to $VerifyDir | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "build-installer: kurulum dosyasi paketi cikaramadi ($ArchName)" -ForegroundColor Red
        exit 1
    }
    foreach ($required in @("bin\apex3.exe", "install.ps1", "uninstall.ps1",
                            "Install.cmd", "README.md", "VERSION", "ARCH",
                            "Apex3_logo.ico", "docs\database.md",
                            "examples\db-config.apex3",
                            "include\apex3\apex3.h")) {
        if (-not (Test-Path (Join-Path $VerifyDir $required))) {
            Write-Host "build-installer: kurulum dosyasinda eksik girdi '$required' ($ArchName)" -ForegroundColor Red
            exit 1
        }
    }
    $SetupProbe = & (Join-Path $VerifyDir "bin\apex3.exe") version
    if ($LASTEXITCODE -ne 0 -or "$SetupProbe" -notmatch "Apex3") {
        Write-Host "build-installer: kurulum dosyasindaki ikili calismadi ($ArchName)" -ForegroundColor Red
        exit 1
    }
    Remove-Item -Recurse -Force -Path $VerifyDir, $PayloadDir -ErrorAction SilentlyContinue
    Remove-Item -Force -Path $PayloadZip -ErrorAction SilentlyContinue
    Write-Host ("Setup (tek dosya): $SetupExe ($([math]::Round((Get-Item $SetupExe).Length/1MB,2)) MB)")

    if ($Iscc) {
        $Iss = Join-Path $Root "installer\apex3.iss"
        & $Iscc "/DMyAppVersion=$Version" "/DStageDir=$Stage" "/DAppArch=$ArchName" `
            "/O$OutAbs" "/FName=Apex3-Setup-$Version-$ArchName-InnoSetup" $Iss
        if ($LASTEXITCODE -ne 0) {
            Write-Host "build-installer: ISCC hata verdi (kod $LASTEXITCODE)" -ForegroundColor Red
            exit 1
        }
        Write-Host "Setup (Inno Setup GUI): $(Join-Path $OutAbs "Apex3-Setup-$Version-$ArchName-InnoSetup.exe")"
    }

    $Produced++
}

if ($Iscc -eq $null -and $Produced -gt 0) {
    Write-Host "Inno Setup bulunamadi; GUI kurulumu icin Inno Setup 6 kurup yeniden calistirin."
    Write-Host "Kendini acan kurulum dosyasi (Apex3-Setup-*.exe) yine de uretilir; ZIP de alternatiftir."
}

if ($Produced -eq 0) {
    Write-Host "build-installer: hic paket uretilmedi; derleme dizinlerini kontrol edin." -ForegroundColor Red
    exit 1
}
Write-Host "OK: $Produced paket hazir."
exit 0
