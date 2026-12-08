# Apex3 installer package builder (PowerShell 5.1 compatible).
# Usage:  powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1
#         [-Arch All|win32|win64] [-BuildDir build] [-Build64Dir build64]
# Outputs (under dist/):
#   Apex3-<version>-win32.zip / Apex3-<version>-win64.zip
#   Apex3-Setup-<version>-<arch>.exe   (self-extracting installer; Inno Setup optional)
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
    $PkgExe = Join-Path $BuildPath "bin\apackage.exe"

    if (-not (Test-Path $Exe)) {
        Write-Host "build-installer: $Exe missing; $Arch skipped." -ForegroundColor Yellow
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

    Write-Host "Packaging Apex3 $Version ($ArchName)..."
    if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
    New-Item -ItemType Directory -Force -Path (Join-Path $Stage "bin") | Out-Null

    # Copy both executables
    Copy-Item -Force -Path $Exe -Destination (Join-Path $Stage "bin")
    Copy-Item -Force -Path $PkgExe -Destination (Join-Path $Stage "bin")
    Get-ChildItem (Join-Path $BuildPath "bin") -Filter "*.dll" | ForEach-Object {
        Copy-Item -Force -Path $_.FullName -Destination (Join-Path $Stage "bin")
    }

    # OpenSSL is linked dynamically when find_package(OpenSSL) succeeds. The
    # DLLs live in the toolchain's bin directory, not build/bin, so copy them
    # explicitly; otherwise a clean machine cannot start the packaged exe.
    $TlsDllsCopied = 0
    $CacheFile = Join-Path $BuildPath "CMakeCache.txt"
    if (Test-Path $CacheFile) {
        $CompilerLine = Get-Content $CacheFile |
            Where-Object { $_ -like 'CMAKE_CXX_COMPILER:*' } | Select-Object -First 1
        if ($CompilerLine -match 'CMAKE_CXX_COMPILER:\S+=(.*)$') {
            $CompilerDir = Split-Path -Parent ($Matches[1] -replace '/', '\')
            foreach ($Pattern in @('libssl-3*.dll', 'libcrypto-3*.dll',
                                   'libssl-1_1*.dll', 'libcrypto-1_1*.dll')) {
                Get-ChildItem $CompilerDir -Filter $Pattern -ErrorAction SilentlyContinue |
                    ForEach-Object {
                        Copy-Item -Force -Path $_.FullName -Destination (Join-Path $Stage "bin")
                        ++$TlsDllsCopied
                    }
            }
        }
    }

    $BinDlls = Get-ChildItem (Join-Path $Stage "bin") -Filter "*.dll"
    if ($TlsDllsCopied -gt 0) {
        Write-Host "  Runtime DLL: $($BinDlls.Count) (OpenSSL $TlsDllsCopied included)"
    } elseif ($BinDlls.Count -gt 0) {
        Write-Host "  Runtime DLL: $($BinDlls.Count) (APEX3_STATIC_EXE=OFF)"
    } else {
        Write-Host "  Runtime DLL: none - single-file apex3.exe + apackage.exe"
    }

    foreach ($item in @("include", "docs", "examples")) {
        $src = Join-Path $Root $item
        if (Test-Path $src) {
            Copy-Item -Recurse -Force -Path $src -Destination $Stage
        }
    }
    Copy-Item -Force -Path (Join-Path $Root "README.md") -Destination $Stage
    if (Test-Path (Join-Path $Root "LICENSE")) { Copy-Item -Force -Path (Join-Path $Root "LICENSE") -Destination $Stage }
    if (Test-Path (Join-Path $Root "THIRD_PARTY_NOTICES.md")) { Copy-Item -Force -Path (Join-Path $Root "THIRD_PARTY_NOTICES.md") -Destination $Stage }
    Copy-Item -Force -Path (Join-Path $Root "installer\install.ps1") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\uninstall.ps1") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\Install.cmd") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "installer\Uninstall.cmd") -Destination $Stage
    Copy-Item -Force -Path (Join-Path $Root "Apex3_logo.ico") -Destination $Stage
    Set-Content -Path (Join-Path $Stage "VERSION") -Value $Version -Encoding ASCII
    Set-Content -Path (Join-Path $Stage "ARCH") -Value $ArchName -Encoding ASCII

    # Verify both embedded binaries run
    $StagedExe = Join-Path $Stage "bin\apex3.exe"
    $StagedPkgExe = Join-Path $Stage "bin\apackage.exe"
    $Verify = & $StagedExe version
    if ($LASTEXITCODE -ne 0 -or "$Verify" -notmatch "Apex3") {
        Write-Host "build-installer: embedded binary failed ($ArchName)" -ForegroundColor Red
        exit 1
    }
    Write-Host "Embedded apex3 verified: $Verify"
    $VerifyPkg = & $StagedPkgExe 2>&1 | Select-Object -First 1
    if (-not $VerifyPkg) {
        Write-Host "build-installer: embedded apackage produced no output ($ArchName)" -ForegroundColor Red
        exit 1
    }
    Write-Host "Embedded apackage verified: $VerifyPkg"

    $Zip = Join-Path $OutAbs "$PackageName.zip"
    if (Test-Path $Zip) { Remove-Item -Force $Zip }
    Compress-Archive -Path $Stage -DestinationPath $Zip
    Write-Host "ZIP: $Zip"

    # --- Single-file installer: exe + package ZIP + tail -----------------------
    # `Apex3-Setup-<version>-<arch>.exe` self-extracts: exe region runs,
    # ZIP region unpacks the whole package (bin included) alongside.
    # `bin\apex3.exe` is also in the ZIP: extracted with 7-Zip/Rar and
    # Install.cmd gives a complete install; when self-extracted, SelfExtract
    # already wrote the same exe so re-running is harmless.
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
        # Entry names use forward slashes: the reader side is not Windows paths.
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

    # Installer must self-verify: package extracts, binaries run.
    $VerifyDir = Join-Path $OutAbs ".verify-$ArchName"
    if (Test-Path $VerifyDir) { Remove-Item -Recurse -Force $VerifyDir }
    & $SetupExe --extract-to $VerifyDir | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "build-installer: installer package could not extract ($ArchName)" -ForegroundColor Red
        exit 1
    }
    foreach ($required in @("bin\apex3.exe", "bin\apackage.exe", "install.ps1", "uninstall.ps1",
                            "Install.cmd", "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md", "VERSION", "ARCH",
                            "Apex3_logo.ico", "docs\database.md",
                            "examples\db-config.apex3",
                            "include\apex3\apex3.h")) {
        if (-not (Test-Path (Join-Path $VerifyDir $required))) {
            Write-Host "build-installer: installer missing entry '$required' ($ArchName)" -ForegroundColor Red
            exit 1
        }
    }
    $SetupProbe = & (Join-Path $VerifyDir "bin\apex3.exe") version
    if ($LASTEXITCODE -ne 0 -or "$SetupProbe" -notmatch "Apex3") {
        Write-Host "build-installer: installer binary did not run ($ArchName)" -ForegroundColor Red
        exit 1
    }
    $SetupProbePkg = & (Join-Path $VerifyDir "bin\apackage.exe") 2>&1 | Select-Object -First 1
    if (-not $SetupProbePkg) {
        Write-Host "build-installer: installer apackage produced no output ($ArchName)" -ForegroundColor Red
        exit 1
    }
    Remove-Item -Recurse -Force -Path $VerifyDir, $PayloadDir -ErrorAction SilentlyContinue
    Remove-Item -Force -Path $PayloadZip -ErrorAction SilentlyContinue
    Write-Host ("Setup (single-file): $SetupExe ($([math]::Round((Get-Item $SetupExe).Length/1MB,2)) MB)")

    if ($Iscc) {
        $Iss = Join-Path $Root "installer\apex3.iss"
        & $Iscc "/DMyAppVersion=$Version" "/DStageDir=$Stage" "/DAppArch=$ArchName" `
            "/O$OutAbs" "/FName=Apex3-Setup-$Version-$ArchName-InnoSetup" $Iss
        if ($LASTEXITCODE -ne 0) {
            Write-Host "build-installer: ISCC error (code $LASTEXITCODE)" -ForegroundColor Red
            exit 1
        }
        Write-Host "Setup (Inno Setup GUI): $(Join-Path $OutAbs "Apex3-Setup-$Version-$ArchName-InnoSetup.exe")"
    }

    $Produced++
}

if ($Iscc -eq $null -and $Produced -gt 0) {
    Write-Host "Inno Setup not found; install Inno Setup 6 for GUI installer."
    Write-Host "Self-extracting installer (Apex3-Setup-*.exe) and ZIP are still produced."
}

if ($Produced -eq 0) {
    Write-Host "build-installer: no packages produced; check build directories." -ForegroundColor Red
    exit 1
}
Write-Host "OK: $Produced package(s) ready."
exit 0
