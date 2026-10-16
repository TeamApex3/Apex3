# Apex3 kurulum betigi (PowerShell 5.1 uyumlu).
# Kullanim:  powershell -ExecutionPolicy Bypass -File install.ps1
#            [-InstallDir yol] [-Scope User|Machine] [-NoPath] [-Quiet]
param(
    [string]$InstallDir = "",
    [ValidateSet("User", "Machine")]
    [string]$Scope = "User",
    [switch]$NoPath,
    [switch]$Quiet
)

$ErrorActionPreference = "Stop"

function Write-Info([string]$Message) {
    if (-not $Quiet) { Write-Host $Message }
}

$SourceRoot = Split-Path -Parent $MyInvocation.MyCommand.Path

if ($Scope -eq "Machine") {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        Write-Host "apex3-setup: Machine kapsami yonetici yetkisi ister; PowerShell'i yonetici olarak acin veya -Scope User kullanin." -ForegroundColor Red
        exit 1
    }
}

if (-not $InstallDir) {
    if ($Scope -eq "Machine") {
        $InstallDir = Join-Path $env:ProgramFiles "Apex3"
    } else {
        $InstallDir = Join-Path $env:LOCALAPPDATA "Programs\Apex3"
    }
}

$Version = "0.1.0"
$VersionFile = Join-Path $SourceRoot "VERSION"
if (Test-Path $VersionFile) {
    $Version = (Get-Content $VersionFile -Raw).Trim()
}

foreach ($required in @("bin\apex3.exe", "uninstall.ps1")) {
    if (-not (Test-Path (Join-Path $SourceRoot $required))) {
        Write-Host "apex3-setup: eksik dosya '$required'; ariv bozuk gorunuyor." -ForegroundColor Red
        if ($required -eq "bin\apex3.exe") {
            # Elle acilmis tek dosyalik kurulumda bin\apex3.exe yoksa, ayni
            # klasordeki kurulum dosyasi gosterilir: o dosya paketin tamamini
            # tasir ve kendini kendisi kurar.
            $sibling = Get-ChildItem -Path (Split-Path -Parent $SourceRoot) `
                -Filter "Apex3-Setup-*.exe" -File -ErrorAction SilentlyContinue
            if ($sibling) {
                Write-Host "apex3-setup: '$($sibling[0].Name)' dosyasini calistirin; kendini kendisi kurar." -ForegroundColor Yellow
            } else {
                Write-Host "apex3-setup: Apex3-Setup-*.exe dosyasini calistirin ya da ZIP paketini kullanin." -ForegroundColor Yellow
            }
        }
        exit 1
    }
}
# The binary has to run straight out of the package. This catches a truncated
# archive and a missing MinGW runtime DLL in one shot (with APEX3_STATIC_EXE=ON
# the exe is self-contained and no runtime DLLs ship at all).
$ProbeOk = $false
try {
    $Probe = (& (Join-Path $SourceRoot "bin\apex3.exe") version | Out-String)
    $ProbeOk = ($LASTEXITCODE -eq 0 -and $Probe -match "Apex3")
} catch {
    $ProbeOk = $false
}
if (-not $ProbeOk) {
    Write-Host "apex3-setup: 'bin\apex3.exe version' calisamadi; ariv bozuk gorunuyor." -ForegroundColor Red
    exit 1
}

Write-Info "Apex3 $Version kuruluyor"
Write-Info "  Hedef : $InstallDir"
Write-Info "  Kapsam: $Scope"

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

foreach ($item in @("bin", "include", "docs", "examples")) {
    $src = Join-Path $SourceRoot $item
    if (Test-Path $src) {
        Copy-Item -Recurse -Force -Path $src -Destination $InstallDir
    }
}
$readme = Join-Path $SourceRoot "README.md"
if (Test-Path $readme) {
    Copy-Item -Force -Path $readme -Destination $InstallDir
}
$icon = Join-Path $SourceRoot "Apex3_logo.ico"
if (Test-Path $icon) {
    # Kisayollarin simgesi; paketin bir parcasi olarak gelir.
    Copy-Item -Force -Path $icon -Destination $InstallDir
}
Copy-Item -Force -Path (Join-Path $SourceRoot "uninstall.ps1") -Destination $InstallDir
foreach ($wrapper in @("Install.cmd", "Uninstall.cmd")) {
    $wrapperSrc = Join-Path $SourceRoot $wrapper
    if (Test-Path $wrapperSrc) {
        Copy-Item -Force -Path $wrapperSrc -Destination $InstallDir
    }
}
Set-Content -Path (Join-Path $InstallDir "VERSION") -Value $Version -Encoding ASCII

$BinDir = (Join-Path $InstallDir "bin").TrimEnd('\')

$OldPath = [Environment]::GetEnvironmentVariable("Path", $Scope)
$NeedsPath = $true
if ($OldPath) {
    foreach ($part in ($OldPath -split ';')) {
        if ($part.TrimEnd('\') -eq $BinDir) {
            $NeedsPath = $false
            break
        }
    }
}
if ($NeedsPath -and -not $NoPath) {
    if ($OldPath) {
        $NewPath = $OldPath.TrimEnd(';') + ";" + $BinDir
    } else {
        $NewPath = $BinDir
    }
    [Environment]::SetEnvironmentVariable("Path", $NewPath, $Scope)
    Write-Info "  PATH : $BinDir eklendi ($Scope)"
}

$StartMenuRoot = if ($Scope -eq "Machine") {
    Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs"
} else {
    Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
}
$ShortcutDir = Join-Path $StartMenuRoot "Apex3"
New-Item -ItemType Directory -Force -Path $ShortcutDir | Out-Null

$shell = New-Object -ComObject WScript.Shell
$AppIcon = Join-Path $InstallDir "Apex3_logo.ico"

# Komut satiri kisayolu. `cmd /k` ile acilir: bir konsol uygulamasi cift
# tiklaninca cikisinda Windows pencereyi kapattigindan, kisayolun acacagi
# pencere kabuk kapatmadigi icin acik kalir ve kullanici gomulu dokuman
# listesini okuyabilir. Simge acikca verilir ki klasor ve kaldirma
# kisayollari da ayni logoda birlesin.
$binExe = Join-Path $BinDir "apex3.exe"
$consoleShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Apex3.lnk"))
$consoleShortcut.TargetPath = $env:ComSpec
$consoleShortcut.Arguments = "/k ""$binExe help"""
$consoleShortcut.WorkingDirectory = $BinDir
if (Test-Path $AppIcon) { $consoleShortcut.IconLocation = $AppIcon }
$consoleShortcut.Save()

$docsShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Apex3 Docs.lnk"))
$docsShortcut.TargetPath = Join-Path $InstallDir "docs"
if (Test-Path $AppIcon) { $docsShortcut.IconLocation = $AppIcon }
$docsShortcut.Save()
$uninstallShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Uninstall Apex3.lnk"))
$uninstallShortcut.TargetPath = "powershell.exe"
$uninstallShortcut.Arguments = "-NoProfile -ExecutionPolicy Bypass -File ""$(Join-Path $InstallDir 'uninstall.ps1')"""
if (Test-Path $AppIcon) { $uninstallShortcut.IconLocation = $AppIcon }
$uninstallShortcut.Save()

$UninstallKey = if ($Scope -eq "Machine") {
    "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
} else {
    "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
}
New-Item -Path $UninstallKey -Force | Out-Null
$SizeKB = [int]((Get-ChildItem $InstallDir -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
Set-ItemProperty -Path $UninstallKey -Name "DisplayName" -Value "Apex3 $Version"
Set-ItemProperty -Path $UninstallKey -Name "DisplayVersion" -Value $Version
Set-ItemProperty -Path $UninstallKey -Name "Publisher" -Value "Apex3 Project"
Set-ItemProperty -Path $UninstallKey -Name "InstallLocation" -Value $InstallDir
Set-ItemProperty -Path $UninstallKey -Name "UninstallString" -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File ""$(Join-Path $InstallDir 'uninstall.ps1')"""
Set-ItemProperty -Path $UninstallKey -Name "EstimatedSize" -Value $SizeKB -Type DWord
Set-ItemProperty -Path $UninstallKey -Name "NoModify" -Value 1 -Type DWord
Set-ItemProperty -Path $UninstallKey -Name "NoRepair" -Value 1 -Type DWord

$Meta = @{
    InstallDir = $InstallDir
    Scope      = $Scope
    Version    = $Version
    BinDir     = $BinDir
}
$Meta | ConvertTo-Json | Set-Content -Path (Join-Path $InstallDir "install-meta.json") -Encoding UTF8

Write-Info ""
Write-Info "Kurulum tamamlandi."
Write-Info "Yeni acilan terminalde:  apex3 version"
Write-Info "Mevcut pencere icin:     `$env:Path += ';$BinDir'"
exit 0
